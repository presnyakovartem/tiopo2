#!/usr/bin/env python3
"""Read-only Docker statistics and k6 JSON output exported to Prometheus."""
from collections import defaultdict
from concurrent.futures import ThreadPoolExecutor
import http.client
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import json
import math
import os
from pathlib import Path
import re
import signal
import socket
import threading
import time
from urllib.parse import urlencode


COMPONENTS = {'app', 'postgres', 'redis', 'load', 'prometheus', 'grafana', 'monitor'}
OUTCOMES = {'success', 'expected_rejection', 'unexpected_failure'}
BUCKETS = (.001, .002, .005, .01, .02, .05, .1, .2, .5, 1, 2, 5, 10, 30)
OPERATIONS = set('open_clinic select_doctor select_technician select_equipment select_image_type '
    'register_patient read_patient create_record read_record upload_image read_image '
    'create_diagnosis read_diagnosis review_patient review_record review_image confirm_diagnosis '
    'revisit_clinic revisit_doctor finish_patient error_missing_patient error_malformed_json '
    'error_invalid_patient error_duplicate_diagnosis setup_health setup_clinic setup_doctor '
    'setup_technician setup_equipment setup_image_type'.split())
POINT_METRICS = {'lab4_round_trip_duration', 'lab4_journeys', 'lab4_journeys_started',
                 'lab4_journey_duration', 'lab4_load_start_time', 'lab4_http_attempts', 'vus'}
POINT_MARKERS = tuple(('"' + metric + '"').encode() for metric in POINT_METRICS)


class DockerHTTP(http.client.HTTPConnection):
    def __init__(self):
        super().__init__('localhost', timeout=2)

    def connect(self):
        self.sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        self.sock.settimeout(self.timeout)
        self.sock.connect('/var/run/docker.sock')


def docker_get(path):
    """There is deliberately no Docker mutation operation in this collector."""
    connection = DockerHTTP()
    try:
        connection.request('GET', '/v1.45' + path)
        response = connection.getresponse()
        body = response.read()
        if response.status == 404:
            return None  # A completed load container may disappear between polls.
        if response.status != 200:
            raise RuntimeError('Docker statistics HTTP ' + str(response.status))
        return json.loads(body)
    finally:
        connection.close()


def label_string(pairs):
    def escape(value):
        return str(value).replace('\\', '\\\\').replace('\n', '\\n').replace('"', '\\"')
    return '{' + ','.join(key + '="' + escape(value) + '"' for key, value in pairs) + '}'


class State:
    def __init__(self, artifacts, project):
        self.artifacts = artifacts
        self.project = project
        self.lock = threading.RLock()
        self.active = None
        self.completed = False
        self.completed_at = None
        self.offset = 0
        self.buffer = b''
        self.first_load = {}
        self.phase = {}
        self.vus = {}
        self.request_histograms = {}
        self.journey_histograms = {}
        self.journeys = defaultdict(float)
        self.journeys_started = defaultdict(float)
        self.attempts = defaultdict(float)
        self.resources = {}
        self.errors = {'docker': 0, 'k6': 0, 'active': 0}
        self.processed_points = 0

    def path(self, value):
        result = Path(value)
        if not result.is_absolute():
            result = self.artifacts / result
        result = result.resolve()
        if not result.is_relative_to(self.artifacts):
            raise ValueError('Active paths must stay inside the artifacts mount')
        return result

    def refresh_active(self, control):
        if not control.is_file():
            return
        data = json.loads(control.read_text())
        if data.get('project', self.project) != self.project:
            raise ValueError('Active project does not match LAB4_PROJECT')
        if data.get('complete') is True:
            with self.lock:
                self.completed = True
                self.completed_at = self.completed_at or time.time()
                self.resources.clear()
                for scenario in self.vus:
                    self.vus[scenario] = 0
            return
        config_path = self.path(data['scenario_file'])
        directory = self.path(data['artifacts_dir'])
        config = json.loads(config_path.read_text())
        scenario = config['name']
        if not re.fullmatch(r'[a-zA-Z0-9_-]{1,64}', scenario):
            raise ValueError('Invalid scenario label')
        phases = {stage['phase'] for stage in config['stages']} | {'setup', 'finished', 'cooldown', 'unknown'}
        if any(not re.fullmatch(r'[a-zA-Z0-9_-]{1,64}', phase) for phase in phases):
            raise ValueError('Invalid phase label')
        with self.lock:
            self.completed, self.completed_at = False, None
            if self.active is None or self.active['directory'] != directory:
                self.active = dict(scenario=scenario, config=config, directory=directory,
                                   phases=phases, file=directory / 'k6.jsonl')
                self.offset, self.buffer = 0, b''
                self.resources.clear()  # Old gauge series become stale; counters retain history.
                self.phase[scenario] = 'setup'
                self.vus[scenario] = 0
            if data.get('load_started_at') is not None:
                self.first_load.setdefault(scenario, float(data['load_started_at']))

    @staticmethod
    def observe(collection, key, value):
        histogram = collection.setdefault(key, {'count': 0, 'sum': 0.0, 'buckets': [0] * len(BUCKETS)})
        histogram['count'] += 1
        histogram['sum'] += value
        for index, bound in enumerate(BUCKETS):
            if value <= bound:
                histogram['buckets'][index] += 1

    def point(self, point):
        if point.get('type') != 'Point' or point.get('metric') not in POINT_METRICS:
            return
        metric = point['metric']
        data = point['data']
        value = data['value']
        if not isinstance(value, (int, float)) or not math.isfinite(value) or value < 0:
            return
        tags = data.get('tags') or {}
        with self.lock:
            if self.active is None:
                return
            scenario = self.active['scenario']
            if tags.get('scenario', scenario) != scenario:
                return
            phase = tags.get('phase', 'unknown')
            if phase not in self.active['phases']:
                phase = 'unknown'
            if metric == 'lab4_round_trip_duration':
                operation = tags.get('operation', 'other')
                if operation not in OPERATIONS:
                    operation = 'other'
                outcome = tags.get('outcome', 'unexpected_failure')
                if outcome not in OUTCOMES:
                    outcome = 'unexpected_failure'
                self.observe(self.request_histograms, (scenario, phase, operation, outcome), value / 1000)
                self.phase[scenario] = phase
            elif metric == 'lab4_journey_duration':
                outcome = tags.get('outcome', 'failure')
                outcome = outcome if outcome in {'success', 'failure'} else 'failure'
                self.observe(self.journey_histograms, (scenario, outcome), value / 1000)
            elif metric == 'lab4_journeys':
                outcome = tags.get('outcome', 'failure')
                self.journeys[(scenario, outcome if outcome in {'success', 'failure'} else 'failure')] += value
            elif metric == 'lab4_journeys_started':
                self.journeys_started[scenario] += value
            elif metric == 'lab4_http_attempts':
                operation = tags.get('operation', 'other')
                if operation not in OPERATIONS:
                    operation = 'other'
                error_kind = tags.get('error_kind', 'unknown')
                if error_kind not in {'normal', 'expected'}:
                    error_kind = 'unknown'
                self.attempts[(scenario, phase, operation, error_kind)] += value
            elif metric == 'lab4_load_start_time':
                self.first_load[scenario] = value
            elif metric == 'vus':
                self.vus[scenario] = 0 if self.completed else value
            self.processed_points += 1

    def tail(self):
        with self.lock:
            active = self.active
        if active is None or not active['file'].is_file():
            return
        path = active['file']
        if path.stat().st_size < self.offset:
            raise RuntimeError('k6 output was truncated; a fresh scenario directory is required')
        with path.open('rb') as stream:
            stream.seek(self.offset)
            # Bound each pass so Prometheus and resource collection remain responsive.
            chunk = stream.read(4 * 1024 * 1024)
        self.offset += len(chunk)
        lines = (self.buffer + chunk).split(b'\n')
        self.buffer = lines.pop()
        for line in lines:
            # Most k6 builtin metrics are irrelevant here; do not parse their JSON.
            if not any(marker in line for marker in POINT_MARKERS):
                continue
            try:
                self.point(json.loads(line))
            except (ValueError, KeyError, TypeError):
                self.errors['k6'] += 1

    def current_phase(self, scenario, stamp):
        if self.completed:
            return 'finished'
        start = self.first_load.get(scenario)
        if start is None:
            return self.phase.get(scenario, 'setup')
        elapsed = max(0.0, stamp - start)
        for stage in self.active['config']['stages']:
            if elapsed < stage['duration_seconds']:
                return stage['phase']
            elapsed -= stage['duration_seconds']
        return 'cooldown'

    def status(self):
        with self.lock:
            active = self.active
            return dict(status='ok', scenario=active['scenario'] if active else None,
                        completed=self.completed,
                        file=str(active['file']) if active else None,
                        offset=self.offset, file_size=active['file'].stat().st_size
                        if active and active['file'].is_file() else 0,
                        buffered_bytes=len(self.buffer), processed_points=self.processed_points,
                        requests=sum(hist['count'] for hist in self.request_histograms.values()),
                        attempts=sum(self.attempts.values()),
                        collection_errors=dict(self.errors))

    def render(self):
        with self.lock:
            lines = ['# HELP lab4_monitor_up Collector process is running.', '# TYPE lab4_monitor_up gauge',
                     'lab4_monitor_up 1']
            for metric, collection, labels in (
                ('lab4_http_request_duration_seconds', self.request_histograms,
                 ('scenario', 'phase', 'operation', 'outcome')),
                ('lab4_journey_duration_seconds', self.journey_histograms, ('scenario', 'outcome')),
            ):
                lines += ['# TYPE ' + metric + ' histogram']
                for key, histogram in collection.items():
                    pairs = list(zip(labels, key))
                    for bound, count in zip(BUCKETS, histogram['buckets']):
                        lines.append(metric + '_bucket' + label_string(pairs + [('le', str(bound))]) + ' ' + str(count))
                    lines.append(metric + '_bucket' + label_string(pairs + [('le', '+Inf')]) + ' ' + str(histogram['count']))
                    lines.append(metric + '_count' + label_string(pairs) + ' ' + str(histogram['count']))
                    lines.append(metric + '_sum' + label_string(pairs) + ' ' + str(histogram['sum']))
            lines.append('# TYPE lab4_http_requests_total counter')
            for key, histogram in self.request_histograms.items():
                lines.append('lab4_http_requests_total' + label_string(zip(
                    ('scenario', 'phase', 'operation', 'outcome'), key)) + ' ' + str(histogram['count']))
            lines.append('# TYPE lab4_http_attempts_total counter')
            for key, count in self.attempts.items():
                lines.append('lab4_http_attempts_total' + label_string(zip(
                    ('scenario', 'phase', 'operation', 'error_kind'), key)) + ' ' + str(count))
            lines.append('# TYPE lab4_journeys_total counter')
            for key, count in self.journeys.items():
                lines.append('lab4_journeys_total' + label_string(zip(('scenario', 'outcome'), key)) + ' ' + str(count))
            lines.append('# TYPE lab4_journeys_started_total counter')
            for scenario, count in self.journeys_started.items():
                lines.append('lab4_journeys_started_total' + label_string([('scenario', scenario)]) + ' ' + str(count))
            lines.append('# TYPE lab4_vus gauge')
            for scenario, count in self.vus.items():
                lines.append('lab4_vus' + label_string([('scenario', scenario)]) + ' ' + str(count))
            if self.active:
                scenario = self.active['scenario']
                phase = self.current_phase(scenario, time.time())
                lines += ['# TYPE lab4_phase_info gauge', 'lab4_phase_info' +
                          label_string([('scenario', scenario), ('phase', phase)]) + ' 1']
                if scenario in self.first_load:
                    lines += ['# TYPE lab4_scenario_elapsed_seconds gauge',
                              'lab4_scenario_elapsed_seconds' + label_string([('scenario', scenario)]) +
                              ' ' + str(max(0, (self.completed_at or time.time()) - self.first_load[scenario]))]
            fields = {'cpu_percent': 'cpu_percent', 'memory_bytes': 'memory_bytes',
                'memory_usage_bytes': 'memory_usage_bytes', 'memory_limit_bytes': 'memory_limit_bytes',
                'block_read_bytes_total': 'block_read_bytes_total', 'block_write_bytes_total': 'block_write_bytes_total',
                'network_receive_bytes_total': 'network_receive_bytes_total',
                'network_transmit_bytes_total': 'network_transmit_bytes_total'}
            for field, suffix in fields.items():
                name = 'lab4_component_' + suffix
                lines.append('# TYPE ' + name + (' counter' if suffix.endswith('_total') else ' gauge'))
                for (scenario, component), sample in self.resources.items():
                    if sample[field] is not None:
                        lines.append(name + label_string([('scenario', scenario), ('component', component)]) + ' ' + str(sample[field]))
            lines.append('# TYPE lab4_collection_errors_total counter')
            for source, count in self.errors.items():
                lines.append('lab4_collection_errors_total' + label_string([('source', source)]) + ' ' + str(count))
            return ('\n'.join(lines) + '\n').encode()


def resource_sample(container, previous):
    stats = docker_get('/containers/' + container['Id'] + '/stats?stream=false&one-shot=true')
    if stats is None:
        return None
    cpu = stats.get('cpu_stats', {})
    total = cpu.get('cpu_usage', {}).get('total_usage', 0)
    system = cpu.get('system_cpu_usage', 0)
    online = cpu.get('online_cpus') or len(cpu.get('cpu_usage', {}).get('percpu_usage', [])) or 1
    percent = None
    before = previous.get(container['Id'])
    if before and system > before[1] and total >= before[0]:
        percent = (total - before[0]) / (system - before[1]) * online * 100
    previous[container['Id']] = (total, system)
    memory = stats.get('memory_stats', {})
    usage = memory.get('usage', 0)
    file_cache = memory.get('stats', {}).get('inactive_file', memory.get('stats', {}).get('total_inactive_file', 0))
    io = stats.get('blkio_stats', {}).get('io_service_bytes_recursive') or []
    networks = list((stats.get('networks') or {}).values())
    return dict(timestamp=time.time(), component=container['Labels']['com.docker.compose.service'],
        container_id=container['Id'], cpu_percent=percent,
        cpu_total_usage_ns=total, system_cpu_usage_ns=system, online_cpus=online,
        memory_bytes=max(0, usage - file_cache), memory_usage_bytes=usage,
        memory_limit_bytes=memory.get('limit', 0),
        block_read_bytes_total=sum(item['value'] for item in io if item['op'].lower() == 'read'),
        block_write_bytes_total=sum(item['value'] for item in io if item['op'].lower() == 'write'),
        network_receive_bytes_total=sum(item.get('rx_bytes', 0) for item in networks),
        network_transmit_bytes_total=sum(item.get('tx_bytes', 0) for item in networks))


def resource_loop(state, stopped):
    previous = {}
    query = urlencode({'filters': json.dumps({'label': ['com.docker.compose.project=' + state.project]})})
    with ThreadPoolExecutor(max_workers=8) as pool:
        while not stopped.is_set():
            started = time.monotonic()
            try:
                with state.lock:
                    active = state.active
                if active and not state.completed:
                    containers = docker_get('/containers/json?' + query) or []
                    selected = [item for item in containers if
                                item.get('Labels', {}).get('com.docker.compose.service') in COMPONENTS]
                    present = {item['Labels']['com.docker.compose.service'] for item in selected}
                    with state.lock:
                        for key in list(state.resources):
                            if key[0] == active['scenario'] and key[1] not in present:
                                del state.resources[key]
                        if 'load' not in present:
                            state.vus[active['scenario']] = 0
                    futures = [pool.submit(resource_sample, item, previous) for item in selected]
                    for future in futures:
                        try:
                            sample = future.result()
                            if sample is None:
                                continue
                            with state.lock:
                                if state.active is not active or state.completed:
                                    continue
                                scenario = active['scenario']
                                sample.update(scenario=scenario, phase=state.current_phase(scenario, sample['timestamp']))
                                state.resources[(scenario, sample['component'])] = sample
                            with (active['directory'] / 'resources.jsonl').open('a', encoding='utf-8') as stream:
                                stream.write(json.dumps(sample, separators=(',', ':')) + '\n')
                        except (OSError, ValueError, RuntimeError, http.client.HTTPException):
                            state.errors['docker'] += 1
            except (OSError, ValueError, RuntimeError, http.client.HTTPException):
                state.errors['docker'] += 1
            stopped.wait(max(0, 1 - (time.monotonic() - started)))


def main():
    project = os.environ['LAB4_PROJECT']
    if not re.fullmatch(r'dentobase-lab4-[a-z0-9-]{1,64}', project):
        raise ValueError('LAB4_PROJECT must name a disposable Lab 4 project')
    artifacts = Path(os.environ.get('LAB4_ARTIFACTS', '/artifacts')).resolve()
    control = Path(os.environ.get('LAB4_ACTIVE_FILE', str(artifacts / 'active.json')))
    state = State(artifacts, project)
    stopped = threading.Event()
    signal.signal(signal.SIGTERM, lambda *_: stopped.set())
    signal.signal(signal.SIGINT, lambda *_: stopped.set())

    class Handler(BaseHTTPRequestHandler):
        def do_GET(self):
            if self.path == '/metrics':
                body, content_type = state.render(), 'text/plain; version=0.0.4; charset=utf-8'
            elif self.path in ('/health', '/status'):
                body, content_type = json.dumps(state.status()).encode(), 'application/json'
            else:
                self.send_error(404)
                return
            self.send_response(200)
            self.send_header('Content-Type', content_type)
            self.send_header('Content-Length', str(len(body)))
            self.end_headers()
            self.wfile.write(body)

        def log_message(self, *_):
            pass

    server = ThreadingHTTPServer(('0.0.0.0', 9108), Handler)
    server.daemon_threads = True
    threading.Thread(target=server.serve_forever, daemon=True).start()
    resources = threading.Thread(target=resource_loop, args=(state, stopped), daemon=True)
    resources.start()
    print('Lab 4 monitor listening on :9108; Docker access is GET-only', flush=True)
    try:
        while not stopped.is_set():
            try:
                state.refresh_active(control)
                state.tail()
            except (OSError, ValueError, KeyError, TypeError, RuntimeError):
                state.errors['active'] += 1
            stopped.wait(.2)
    finally:
        server.shutdown()
        resources.join(timeout=5)
        server.server_close()


if __name__ == '__main__':
    main()
