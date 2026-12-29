#!/usr/bin/env python3
"""Disposable HTTP load tests; live graphs and retained time series in Grafana."""
import argparse
import base64
from datetime import datetime, timezone
import gzip
import hashlib
import html
import json
import os
from pathlib import Path
import re
import shutil
import socket
import subprocess
import sys
import time
from urllib.request import Request, urlopen
import uuid

ROOT = Path(__file__).resolve().parents[2]
SERVICES = ('app', 'postgres', 'redis', 'load')
SCENARIOS = ('ramp', 'stress', 'soak', 'soak10', 'soak20')
IMAGES = {'k6': 'grafana/k6:2.3.0', 'prometheus': 'prom/prometheus:v3.17.0',
          'grafana': 'grafana/grafana:13.3.0', 'postgres': 'postgres:15.15-bookworm',
          'redis': 'redis:7.4.7-alpine'}


def iso():
    return datetime.now(timezone.utc).isoformat()


def write_json(path, data):
    temporary = path.with_suffix('.tmp')
    temporary.write_text(json.dumps(data, indent=2), encoding='utf-8')
    temporary.replace(path)


def run(command, log, env=None, timeout=180, data=None, check=True):
    with log.open('w', encoding='utf-8') as output:
        result = subprocess.run(command, input=data, text=True, stdout=output,
                                stderr=subprocess.STDOUT, env=env, timeout=timeout)
    if check and result.returncode:
        tail = '\n'.join(log.read_text(errors='replace').splitlines()[-18:])
        raise RuntimeError(f'Command failed ({result.returncode}): {log}\n{tail}')
    return result.returncode


def docker_json(arguments):
    result = subprocess.run(['docker', *arguments], check=True, capture_output=True,
                            text=True, timeout=30)
    return json.loads(result.stdout)


def image_id(reference):
    return docker_json(['image', 'inspect', reference])[0]['Id']


def http(url, method='GET', data=None, admin=False):
    headers = {'Content-Type': 'application/json'}
    if admin:
        headers['Authorization'] = 'Basic ' + base64.b64encode(b'admin:lab4-only').decode()
    request = Request(url, data=json.dumps(data).encode() if data is not None else None,
                      headers=headers, method=method)
    with urlopen(request, timeout=20) as response:
        body = response.read()
        try:
            return json.loads(body) if body else {}
        except json.JSONDecodeError:
            return {'text': body.decode('utf-8', errors='replace')}


def ready(url, timeout=90):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        try:
            return http(url)
        except Exception:
            time.sleep(1)
    raise RuntimeError('Service not ready: ' + url)


def port(preferred):
    with socket.socket() as listener:
        try:
            listener.bind(('127.0.0.1', preferred))
        except OSError:
            listener.bind(('127.0.0.1', 0))
        return listener.getsockname()[1]


def cpu_layout():
    allowed = sorted(os.sched_getaffinity(0))
    groups = {}
    for cpu in allowed:
        topology = Path(f'/sys/devices/system/cpu/cpu{cpu}/topology')
        key = ((topology / 'physical_package_id').read_text().strip(),
               (topology / 'core_id').read_text().strip())
        groups.setdefault(key, []).append(cpu)
    physical = list(groups.values())
    if len(physical) < 3:
        raise RuntimeError('At least three physical CPU cores are required to separate SUT/load/monitoring')
    target, load, monitoring = physical[:3]
    driver = physical[3] if len(physical) > 3 else monitoring
    os.sched_setaffinity(0, driver)
    return dict(target=target, load=load, monitoring=monitoring, driver=driver,
                topology=[{'socket_core': list(key), 'logical_cpus': value} for key, value in groups.items()])


def compress_raw(path):
    if not path.exists():
        return
    zipped = path.with_suffix(path.suffix + '.gz')
    original_hash = hashlib.sha256()
    with path.open('rb') as source, gzip.open(zipped, 'wb', compresslevel=6) as output:
        while block := source.read(1024 * 1024):
            original_hash.update(block)
            output.write(block)
    verified = hashlib.sha256()
    with gzip.open(zipped, 'rb') as source:
        while block := source.read(1024 * 1024):
            verified.update(block)
    if original_hash.digest() != verified.digest():
        raise RuntimeError('Compressed measurements failed integrity check')
    path.unlink()


def campaign_report(output, campaign):
    escape = html.escape
    rows = []
    for case in campaign['scenarios']:
        summary = json.loads((output / case['folder'] / 'summary.json').read_text())
        requests = summary['requests']
        rows.append('<tr><td><a href="' + escape(case['folder']) + '/report.html">' + escape(case['name'])
            + '</a></td><td>' + str(requests['requests']) + '</td><td>'
            + str(requests['expected_rejections']) + '</td><td>' + str(requests['unexpected_failures'])
            + '</td><td>' + str(requests['latency_ms']['p95']) + '</td><td><a href="'
            + escape(summary['grafana_url'], quote=True) + '">Графики Grafana</a></td></tr>')
    (output / 'report.html').write_text('<!doctype html><html lang="ru"><meta charset="utf-8">'
        '<title>ЛР4 — DentoBase</title><style>body{font:16px/1.6 system-ui;max-width:1100px;margin:40px auto;'
        'padding:20px}table{border-collapse:collapse;width:100%}td,th{padding:10px;border:1px solid #ccc}'
        'a{color:#2454ad}</style><h1>ЛР4 — нагрузочное тестирование DentoBase</h1><p>Профиль: '
        + escape(campaign['profile']) + '; состояние: ' + escape(campaign['status'])
        + '. Статус кампании означает завершение измерений, а не отсутствие отказов под перегрузкой.</p>'
        '<p><a href="' + escape(campaign.get('grafana_url', ''), quote=True) + '">Открыть Grafana</a></p>'
        '<table><tr><th>Сценарий</th><th>Запросов</th><th>Ожидаемых отказов</th><th>Неожиданных ошибок</th>'
        '<th>p95, ms</th><th>Все графики</th></tr>' + ''.join(rows)
        + '</table><p>Подробные перцентили, RPS, статистика CPU/RAM и дискового I/O — в каждом отчёте. '
        'Графики строятся Grafana из метрик Prometheus.</p></html>', encoding='utf-8')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--profile', choices=('smoke', 'defense', 'full'), default='full')
    parser.add_argument('--scenario', choices=(*SCENARIOS, 'all'), default='all')
    parser.add_argument('--run-id')
    parser.add_argument('--no-build', action='store_true')
    parser.add_argument('--grafana-port', type=int, default=3000)
    parser.add_argument('--prometheus-port', type=int, default=9090)
    parser.add_argument('--stop', metavar='RUN_ID', help='Stop this campaign, retaining monitoring volumes')
    parser.add_argument('--view', metavar='RUN_ID', help='Restart Grafana/Prometheus for an existing campaign')
    parser.add_argument('--keep-alive', action='store_true', help='Keep the WSL viewer session alive until --stop')
    args = parser.parse_args()
    if args.keep_alive and not args.view:
        parser.error('--keep-alive requires --view')
    if os.name != 'posix' or not hasattr(os, 'sched_getaffinity'):
        parser.error('Run in Linux/WSL Ubuntu with Docker')
    run_id = args.stop or args.view or args.run_id or datetime.now(timezone.utc).strftime('%Y%m%d-%H%M%S-') + uuid.uuid4().hex[:6]
    if not re.fullmatch(r'[a-z0-9][a-z0-9-]{0,47}', run_id):
        parser.error('run-id must be 1..48 lowercase letters, digits or hyphens')
    public_output = ROOT / 'test-results/lab4' / run_id
    output = Path('/tmp') / ('dentobase-lab4-' + run_id)
    project = 'dentobase-lab4-' + run_id
    compose = ['docker', 'compose', '-f', str(ROOT / 'compose.lab4.yml'), '-p', project]
    if args.stop or args.view:
        metadata = json.loads((public_output / 'campaign.json').read_text())
        if metadata['project'] != project:
            raise RuntimeError('Campaign identity mismatch')
        env = dict(os.environ, **json.loads((public_output / 'environment.json').read_text()))
        if args.view and not output.exists():
            shutil.copytree(public_output, output)
        if args.stop:
            run(compose + ['down', '--remove-orphans'], public_output / 'stop.log', env=env)
            print('Stopped; monitoring data retained. Restart with --view ' + run_id)
        else:
            run(compose + ['up', '-d', 'prometheus', 'grafana'], public_output / 'view.log', env=env)
            if metadata['status'] == 'completed':
                viewer_resources = {}
                for service, group in (('prometheus', 'monitoring'), ('grafana', 'load')):
                    identifier = subprocess.run(compose + ['ps', '-q', service], env=env,
                        check=True, capture_output=True, text=True, timeout=30).stdout.strip()
                    cpus = ','.join(map(str, metadata['cpu_layout'][group]))
                    update = ['docker', 'update', '--cpus', '2', '--cpuset-cpus', cpus]
                    if service == 'prometheus':
                        update += ['--memory', '1g', '--memory-swap', '2g']
                    run(update + [identifier], public_output / ('view-resources-' + service + '.log'))
                    viewer_resources[service] = dict(cpuset=cpus, cpu_limit=2,
                        memory_limit_mib=1024 if service == 'prometheus' else 768)
                write_json(public_output / 'view-resources.json', dict(
                    mode='historical viewer after completed measurements',
                    measured_limits='Original per-scenario containers.json files',
                    services=viewer_resources, updated_at=iso()))
            ready(metadata['grafana_url'].split('/d/', 1)[0] + '/api/health')
            print(metadata['grafana_url'], flush=True)
            if args.keep_alive:
                driver = set(metadata['cpu_layout']['driver']) & os.sched_getaffinity(0)
                if driver:
                    os.sched_setaffinity(0, driver)
                print('Viewer session active; end with --stop ' + run_id, flush=True)
                try:
                    while True:
                        services = subprocess.run(compose + ['ps', '--status', 'running', '--services'],
                            env=env, capture_output=True, text=True, timeout=30, check=True)
                        if not {'prometheus', 'grafana'} <= set(services.stdout.split()):
                            break
                        time.sleep(10)
                except KeyboardInterrupt:
                    pass
        return 0
    if output.exists() or public_output.exists():
        parser.error('run-id exists; use a new ID to preserve reports')
    output.mkdir(parents=True)
    public_output.mkdir(parents=True)
    logs = output / 'logs'
    logs.mkdir()
    pending = output / 'pending'
    pending.mkdir()
    write_json(pending / 'scenario.json', {})
    layout = cpu_layout()
    campaign = dict(run_id=run_id, project=project, profile=args.profile, started_at=iso(),
                    cpu_layout=layout, status='running', scenarios=[],
                    runtime_directory=output.as_posix(), results_directory=public_output.as_posix(),
                    metrics_storage='Linux-native ext4; compressed results copied to workspace after each scenario')
    base_tag = 'dentobase-lab4-base:' + run_id
    env = dict(os.environ, LAB4_PROJECT=project, LAB4_ATTEMPT=run_id,
               LAB4_ARTIFACTS_HOST=output.as_posix(), LAB4_CASE_HOST=pending.as_posix(),
               LAB4_APP_CPU=str(layout['target'][0]), LAB4_DB_CPU=str(layout['target'][-1]),
               LAB4_LOAD_CPUS=','.join(map(str, layout['load'])),
               LAB4_MONITOR_CPU=str(layout['monitoring'][0]),
               LAB4_DASHBOARD_CPU=str(layout['monitoring'][-1]),
               LAB4_UID=str(os.getuid()), LAB4_GID=str(os.getgid()),
               LAB4_GRAFANA_PORT=str(port(args.grafana_port)),
               LAB4_PROMETHEUS_PORT=str(port(args.prometheus_port)))
    active_image = None
    status = 0

    def persist():
        write_json(output / 'campaign.json', campaign)
        write_json(output / 'environment.json', {key: value for key, value in env.items() if key.startswith('LAB4_')})
        write_json(public_output / 'campaign.json', campaign)
        write_json(public_output / 'environment.json', {key: value for key, value in env.items() if key.startswith('LAB4_')})

    def cleanup_targets():
        orphan = subprocess.run(['docker', 'inspect', project + '-load'], capture_output=True, text=True)
        if orphan.returncode == 0:
            if json.loads(orphan.stdout)[0]['Config']['Labels'].get('com.docker.compose.project') != project:
                raise RuntimeError('Refusing to remove unrelated load container')
            run(['docker', 'rm', '-f', project + '-load'], logs / 'load-remove.log')
        run(compose + ['stop', '--timeout', '10', *SERVICES], logs / 'target-stop.log', env=env, check=False)
        run(compose + ['rm', '-f', *SERVICES], logs / 'target-remove.log', env=env, check=False)
        volume = project + '_pgdata'
        found = subprocess.run(['docker', 'volume', 'inspect', volume], capture_output=True, text=True)
        if found.returncode == 0:
            labels = json.loads(found.stdout)[0].get('Labels', {}) or {}
            if labels.get('com.docker.compose.project') != project:
                raise RuntimeError('Refusing to remove unrelated storage')
            run(['docker', 'volume', 'rm', volume], logs / 'store-remove.log')

    try:
        if args.no_build:
            run(['docker', 'tag', image_id('dentobase-lab4:local'), base_tag], logs / 'base-tag.log')
        else:
            print('Building Release HTTP application...', flush=True)
            run(['docker', 'build', '-t', base_tag, '-f', str(ROOT / 'tests/lab4/Dockerfile'), str(ROOT)],
                logs / 'build.log', timeout=900)
            run(['docker', 'tag', base_tag, 'dentobase-lab4:local'], logs / 'cache-tag.log')
        base = image_id(base_tag)
        env.update(LAB4_BASE_IMAGE=base, LAB4_APP_IMAGE=base)
        campaign['base_image_id'] = base
        campaign['image_ids'] = {}
        for name, reference in IMAGES.items():
            try:
                pinned = image_id(reference)
            except subprocess.SubprocessError:
                run(['docker', 'pull', reference], logs / ('pull-' + name + '.log'), timeout=600)
                pinned = image_id(reference)
            env['LAB4_' + name.upper() + '_IMAGE'] = pinned
            campaign['image_ids'][name] = dict(reference=reference, id=pinned)
        grafana = 'http://127.0.0.1:' + env['LAB4_GRAFANA_PORT']
        prometheus = 'http://127.0.0.1:' + env['LAB4_PROMETHEUS_PORT']
        campaign.update(grafana_url=grafana + '/d/dentobase-lab4', prometheus_url=prometheus)
        persist()
        run(compose + ['config'], logs / 'compose-config.yml', env=env)
        run(compose + ['up', '-d', 'monitor', 'prometheus', 'grafana'], logs / 'monitor-start.log', env=env)
        ready(grafana + '/api/health')
        ready(prometheus + '/-/ready')
        print('Grafana: ' + campaign['grafana_url'], flush=True)
        profiles = json.loads((ROOT / 'tests/lab4/profiles.json').read_text())
        names = SCENARIOS if args.scenario == 'all' else (args.scenario,)
        for name in names:
            folder = output / name
            folder.mkdir()
            attempt = run_id + '-' + name
            config = {**profiles['defaults'], **profiles['profiles'][args.profile][name],
                      'name': name, 'profile': args.profile, 'run_id': attempt, 'base_url': 'http://app:8080'}
            write_json(folder / 'scenario.json', config)
            env.update(LAB4_CASE_HOST=folder.as_posix(), LAB4_ATTEMPT=attempt)
            cleanup_targets()
            active_image = 'dentobase-lab4-attempt:' + attempt
            run(['docker', 'build', '-q', '-t', active_image, '-'], folder / 'image.log',
                data=f'FROM {base_tag}\nLABEL org.dentobase.lab4.run="{attempt}"\n')
            env['LAB4_APP_IMAGE'] = image_id(active_image)
            manifest = dict(run_id=attempt, campaign_id=run_id, scenario=name, profile=args.profile,
                            project=project, config=config, image_id=env['LAB4_APP_IMAGE'],
                            grafana_url=campaign['grafana_url'], cpu_layout=layout,
                            started_at=iso(), completed=False)
            write_json(folder / 'manifest.json', manifest)
            write_json(output / 'active.json', dict(scenario_file='/artifacts/' + name + '/scenario.json',
                       artifacts_dir='/artifacts/' + name, project=project))
            persist()
            run(compose + ['up', '-d', '--wait', 'postgres', 'redis', 'app'], folder / 'stand-start.log', env=env)
            ids = subprocess.run(['docker', 'ps', '-q', '--filter',
                'label=com.docker.compose.project=' + project], check=True, text=True,
                capture_output=True, timeout=30).stdout.split()
            inspected = docker_json(['inspect', *ids])
            write_json(folder / 'containers.json', [{'name': item['Name'],
                'service': item['Config']['Labels'].get('com.docker.compose.service'),
                'image': item['Image'], 'cpuset': item['HostConfig']['CpusetCpus'],
                'memory_limit': item['HostConfig']['Memory'],
                'nano_cpus': item['HostConfig']['NanoCpus']} for item in inspected])
            duration = sum(stage['duration_seconds'] for stage in config['stages'])
            print(f'{name}: {duration}s, {config["error_percent"]}% erroneous operations', flush=True)
            manifest['load_started_at'] = iso()
            write_json(folder / 'manifest.json', manifest)
            k6_code = run(compose + ['run', '--rm', '--no-deps', '--name', project + '-load', 'load'],
                          folder / 'k6.log', env=env, timeout=duration + 120, check=False)
            manifest.update(load_finished_at=iso(), k6_exit_code=k6_code, completed=k6_code in (0, 99))
            write_json(folder / 'manifest.json', manifest)
            # Preserve the last request in Prometheus even when k6 exits quickly.
            drain_deadline = time.monotonic() + 45
            while True:
                run(compose + ['exec', '-T', 'monitor', 'python3', '-c',
                    "import urllib.request; print(urllib.request.urlopen('http://127.0.0.1:9108/status').read().decode())"],
                    folder / 'monitor-drain.json', env=env, timeout=15)
                drained = json.loads((folder / 'monitor-drain.json').read_text())
                if (drained.get('scenario') == name and drained['offset'] == drained['file_size']
                        and drained['buffered_bytes'] == 0):
                    break
                if time.monotonic() >= drain_deadline:
                    raise RuntimeError('Live monitor did not consume the complete k6 output')
                time.sleep(1)
            time.sleep(2)  # One final Prometheus scrape.
            write_json(output / 'active.json', {'complete': True})
            time.sleep(1.2)  # Freeze resource JSONL before report/copy; next case resumes collection.
            run(['docker', 'run', '--rm', '--network', 'none', '--cpuset-cpus', env['LAB4_DASHBOARD_CPU'],
                 '--user', env['LAB4_UID'] + ':' + env['LAB4_GID'], '--entrypoint', 'python3',
                 '-v', folder.as_posix() + ':/results', base, '/lab4/report.py', '--input', '/results'],
                folder / 'report.log', timeout=180)
            summary = json.loads((folder / 'summary.json').read_text())
            campaign['scenarios'].append(dict(name=name, folder=name, completed=manifest['completed'],
                image_id=env['LAB4_APP_IMAGE'], requests=summary.get('requests', {}),
                capacity=summary.get('capacity'), recovery=summary.get('recovery')))
            persist()
            campaign_report(output, campaign)
            print(name + ': report ready', flush=True)
            cleanup_targets()
            run(['docker', 'image', 'rm', active_image], folder / 'image-remove.log')
            active_image = None
            compress_raw(folder / 'k6.jsonl')
            compress_raw(folder / 'http.log')
            shutil.copytree(folder, public_output / name, dirs_exist_ok=True)
            shutil.copyfile(output / 'report.html', public_output / 'report.html')
            if k6_code not in (0, 99):
                raise RuntimeError(f'k6 infrastructure/script failure in {name}: exit {k6_code}')
        campaign['status'] = 'completed'
        write_json(output / 'active.json', {'complete': True})
        snapshot = http(prometheus + '/api/v1/admin/tsdb/snapshot', 'POST')
        write_json(output / 'prometheus-snapshot.json', snapshot)
        prom_id = subprocess.run(compose + ['ps', '-q', 'prometheus'], env=env, check=True,
                                 capture_output=True, text=True).stdout.strip()
        run(['docker', 'cp', prom_id + ':/prometheus/snapshots/' + snapshot['data']['name'],
             str(output / 'prometheus-snapshot')], logs / 'snapshot-export.log')
        dashboard = http(grafana + '/api/dashboards/uid/dentobase-lab4', admin=True)
        write_json(output / 'grafana-dashboard.json', dashboard)
    except (Exception, KeyboardInterrupt) as error:
        campaign.update(status='failed', error=str(error) or 'Interrupted')
        print(campaign['error'], file=sys.stderr)
        status = 1
    finally:
        write_json(output / 'active.json', {'complete': True})
        try:
            if 'LAB4_BASE_IMAGE' in env:
                cleanup_targets()
            if active_image:
                run(['docker', 'image', 'rm', active_image], logs / 'attempt-remove.log', check=False)
            run(['docker', 'image', 'rm', base_tag], logs / 'base-remove.log', check=False)
            # Retain the measured time series without repeatedly scraping frozen counters.
            run(compose + ['stop', '--timeout', '10', 'monitor'], logs / 'monitor-stop.log', env=env)
        except Exception as error:
            campaign['cleanup_error'] = str(error)
            status = 1
        campaign['finished_at'] = iso()
        if campaign.get('grafana_url'):
            start_ms = int(datetime.fromisoformat(campaign['started_at']).timestamp() * 1000)
            end_ms = int(time.time() * 1000)
            campaign['grafana_url'] += f'?from={start_ms}&to={end_ms}&var-scenario=%24__all'
            print('Grafana: ' + campaign['grafana_url'], flush=True)
        persist()
        campaign_report(output, campaign)
        shutil.copytree(output, public_output, dirs_exist_ok=True)
        print('Results: ' + str(public_output), flush=True)
        print('Stop monitoring: python3 tests/lab4/run.py --stop ' + run_id, flush=True)
    return status


if __name__ == '__main__':
    sys.exit(main())
