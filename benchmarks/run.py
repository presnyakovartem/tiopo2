#!/usr/bin/env python3
"""Run independent single-CPU C++ microbenchmarks in disposable Docker images."""
import argparse
from datetime import datetime, timezone
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import time
import uuid

ROOT = Path(__file__).resolve().parents[1]
SIZES = (1024, 16384, 50000, 100000)
SCENARIOS = ('read', 'update', 'mixed')
IMPLEMENTATIONS = ('map', 'unordered_map')
EXPECTED_CASES = {(implementation, scenario, size) for implementation in IMPLEMENTATIONS
                  for scenario in SCENARIOS for size in SIZES}


def now():
    return datetime.now(timezone.utc).isoformat()


def execute(command, log, *, data=None, timeout=300):
    started = time.perf_counter()
    with log.open('w', encoding='utf-8') as stream:
        result = subprocess.run(command, input=data, text=True, stdout=stream,
                                stderr=subprocess.STDOUT, timeout=timeout)
    if result.returncode:
        tail = '\n'.join(log.read_text(encoding='utf-8', errors='replace').splitlines()[-20:])
        raise RuntimeError(f'Command failed ({result.returncode}); see {log}\n{tail}')
    return time.perf_counter() - started


def inspect_image(reference):
    result = subprocess.run(['docker', 'image', 'inspect', '--format', '{{.Id}}', reference],
                            check=True, capture_output=True, text=True, timeout=30)
    image_id = result.stdout.strip()
    if not re.fullmatch(r'sha256:[0-9a-f]{64}', image_id):
        raise RuntimeError('Invalid Docker image ID')
    return image_id


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--trials', type=int, default=100)
    parser.add_argument('--seed', type=int, default=2026)
    parser.add_argument('--cpu', type=int)
    parser.add_argument('--run-id')
    parser.add_argument('--no-build', action='store_true')
    parser.add_argument('--smoke', action='store_true', help='Allow <100 trials; not a completed lab')
    args = parser.parse_args()
    if args.trials < 1 or args.trials > 10000 or (args.trials < 100 and not args.smoke):
        parser.error('Use at least 100 trials; --smoke permits a short diagnostic run')
    if not 0 <= args.seed <= 2147483647:
        parser.error('seed must be 0..2147483647')
    if not shutil.which('docker'):
        parser.error('Docker is required; on this PC run from WSL Ubuntu')
    run_id = args.run_id or datetime.now(timezone.utc).strftime('%Y%m%d-%H%M%S-') + uuid.uuid4().hex[:8]
    if not re.fullmatch(r'[a-z0-9][a-z0-9-]{0,47}', run_id):
        parser.error('run-id must contain 1..48 lowercase letters, digits or hyphens')
    output = ROOT / 'test-results/lab3' / run_id
    if output.exists():
        parser.error('run-id already exists; use a new ID to preserve results')
    output.mkdir(parents=True)
    logs = output / 'logs'
    logs.mkdir()
    manifest = dict(schema_version=1, run_id=run_id, seed=args.seed, trials=args.trials,
                    smoke=args.smoke, status='running', started_at=now(), runs=[])
    manifest_path = output / 'manifest.json'

    def save():
        manifest_path.write_text(json.dumps(manifest, indent=2), encoding='utf-8')

    def cleanup(command):
        nonlocal code
        try:
            subprocess.run(command, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
                           timeout=30, check=True)
        except (OSError, subprocess.SubprocessError) as error:
            manifest.setdefault('cleanup_errors', []).append(str(error))
            manifest['status'] = 'failed'
            code = 1

    started = time.perf_counter()
    # Dropped root capabilities do not grant access to a host user's 0755 bind mount.
    # Match the owner on Linux/WSL, and keep Docker's default on Windows hosts.
    user_args = ['--user', f'{os.getuid()}:{os.getgid()}'] if hasattr(os, 'getuid') else []
    base_ref = 'dentobase-lab3-base:' + run_id
    active_ref = None
    active_container = None
    base_created = False
    code = 0
    save()
    try:
        execute(['docker', 'info'], logs / 'docker-info.log', timeout=30)
        if args.no_build:
            base_id = inspect_image('dentobase-lab3:local')
            execute(['docker', 'tag', base_id, base_ref], logs / 'base-tag.log')
        else:
            print('Building the standalone Release benchmark and report tools...', flush=True)
            execute(['docker', 'build', '-t', base_ref, '-f', str(ROOT / 'benchmarks/Dockerfile'),
                     str(ROOT / 'benchmarks')], logs / 'build.log', timeout=900)
            base_id = inspect_image(base_ref)
            execute(['docker', 'tag', base_id, 'dentobase-lab3:local'], logs / 'cache-tag.log')
        base_created = True
        manifest['image_id'] = base_id
        probe = ['docker', 'run', '--rm', '--network', 'none', '--entrypoint', 'python3', base_id,
                 '-c', "import json,os,platform; from pathlib import Path; print(json.dumps(dict(allowed_cpus=sorted(os.sched_getaffinity(0)),platform=platform.platform(),cpuinfo=next((x.split(':',1)[1].strip() for x in Path('/proc/cpuinfo').read_text().splitlines() if x.startswith('model name')),'unknown'))))"]
        execute(probe, logs / 'environment.json')
        environment = json.loads((logs / 'environment.json').read_text())
        cpu = args.cpu if args.cpu is not None else environment['allowed_cpus'][0]
        if cpu not in environment['allowed_cpus']:
            raise RuntimeError(f'CPU {cpu} is unavailable; allowed: {environment["allowed_cpus"]}')
        manifest.update(cpu=cpu, environment=environment, configuration=dict(
            cpu_count=1, memory_bytes=536870912, network='none', read_only=True,
            container_user=user_args[-1] if user_args else 'image-default',
            sizes=SIZES, scenarios=SCENARIOS,
            implementations=IMPLEMENTATIONS, logical_width=8,
            warmup_operations=2048, measurement_operations=8192, teardown_operations=256,
            sampling_stride=64,
            image_policy='A distinct image per trial; only identity labels differ from the pinned base'))
        save()
        for trial in range(args.trials):
            active_ref = f'dentobase-lab3-trial:{run_id}-{trial:04d}'
            active_container = f'dentobase-lab3-{run_id}-{trial:04d}'
            filename = f'trial-{trial:04d}.json'
            record = dict(trial=trial, started_at=now(), image_ref=active_ref, result=filename)
            # Each trial really has a different image ID, not merely a different tag.
            dockerfile = (f'FROM {base_ref}\nLABEL org.dentobase.lab3.run="{run_id}" '
                          f'org.dentobase.lab3.trial="{trial}"\n')
            record['build_seconds'] = execute(['docker', 'build', '-q', '-t', active_ref, '-'],
                logs / f'image-{trial:04d}.log', data=dockerfile)
            record['image_id'] = inspect_image(active_ref)
            record['container_seconds'] = execute([
                'docker', 'run', '--rm', '--name', active_container,
                '--network', 'none', '--cpuset-cpus', str(cpu), '--cpus', '1',
                '--memory', '512m', '--memory-swap', '512m', '--read-only',
                *user_args,
                '--cap-drop', 'ALL', '--security-opt', 'no-new-privileges',
                '--tmpfs', '/tmp:rw,nosuid,size=32m',
                '-v', output.as_posix() + ':/results', record['image_id'],
                '--trial', str(trial), '--seed', str(args.seed), '--output', '/results/' + filename,
            ], logs / f'trial-{trial:04d}.log', timeout=120)
            active_container = None
            result = json.loads((output / filename).read_text())
            observations = result.get('observations', [])
            case_keys = {(x.get('implementation'), x.get('scenario'), x.get('size')) for x in observations}
            if (result.get('trial') != trial or len(observations) != len(EXPECTED_CASES)
                    or case_keys != EXPECTED_CASES or not all(x.get('correct') for x in observations)):
                raise RuntimeError(f'Incorrect or incomplete trial {trial}: expected {len(EXPECTED_CASES)} cases '
                                   f'for sizes {SIZES}; rebuild without --no-build if the image is outdated')
            manifest['runs'].append(record)
            save()
            execute(['docker', 'image', 'rm', active_ref], logs / f'image-cleanup-{trial:04d}.log')
            active_ref = None
            if (trial + 1) % 10 == 0 or trial + 1 == args.trials:
                print(f'Trials: {trial + 1}/{args.trials}', flush=True)
        if len({record['image_id'] for record in manifest['runs']}) != args.trials:
            raise RuntimeError('Trials did not use distinct image IDs')
        manifest['status'] = 'smoke' if args.smoke else 'passed'
    except (RuntimeError, OSError, subprocess.SubprocessError, KeyboardInterrupt) as error:
        manifest.update(status='failed', error=str(error) or 'Interrupted')
        print(manifest['error'], file=sys.stderr)
        code = 1
    finally:
        manifest['finished_at'] = now()
        manifest['wall_time_seconds'] = time.perf_counter() - started
        # Only exact names generated by this invocation are removed.
        for command in ([['docker', 'rm', '-f', active_container]] if active_container else []):
            cleanup(command)
        if active_ref:
            cleanup(['docker', 'image', 'rm', active_ref])
        save()
        if base_created and manifest['runs']:
            try:
                manifest['report_generation_seconds'] = execute(['docker', 'run', '--rm', '--network', 'none', '--cpuset-cpus', str(manifest['cpu']),
                    '--memory', '512m', '--entrypoint', 'python3',
                    *user_args,
                    '-v', output.as_posix() + ':/results', manifest['image_id'],
                    '/bench/report.py', '--input', '/results',
                    *(['--allow-partial'] if manifest['status'] != 'passed' else [])],
                    logs / 'report.log', timeout=180)
            except (RuntimeError, OSError, subprocess.SubprocessError) as error:
                manifest['report_error'] = str(error)
                manifest['status'] = 'failed'
                save()
                code = 1
        if base_created:
            cleanup(['docker', 'image', 'rm', base_ref])
        manifest['completed_at'] = now()
        manifest['total_wall_time_seconds'] = time.perf_counter() - started
        save()
        print('Results: ' + str(output), flush=True)
        if (output / 'report.html').exists():
            print('Report: ' + str(output / 'report.html'), flush=True)
    return code


if __name__ == '__main__':
    sys.exit(main())
