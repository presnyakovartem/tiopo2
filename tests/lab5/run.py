#!/usr/bin/env python3
"""Run BDD authentication E2E tests in an isolated Docker stand."""
import argparse
from datetime import datetime, timezone
import hashlib
import html
import json
import os
from pathlib import Path
import re
import secrets
import shutil
import signal
import socket
import subprocess
import sys
import tempfile
import time
import uuid
import xml.etree.ElementTree as ET


ROOT = Path(__file__).resolve().parent.parent.parent
SECRET_FILES = ('postgres_password', 'admin_password', 'otp_secret')


def iso():
    return datetime.now(timezone.utc).isoformat()


def write_json(path, data):
    temporary = path.with_suffix('.tmp')
    temporary.write_text(json.dumps(data, ensure_ascii=False, indent=2), encoding='utf-8')
    temporary.replace(path)


def broken_result(output, message, always=False):
    """Report infrastructure failure without inventing executed BDD scenarios."""
    results = output / 'allure-results'
    results.mkdir(parents=True, exist_ok=True)
    if always or not list(results.glob('*-result.json')):
        identifier = str(uuid.uuid4())
        now = int(time.time() * 1000)
        write_json(results / (identifier + '-result.json'), {
            'uuid': identifier, 'historyId': hashlib.sha256(b'lab5-infrastructure').hexdigest(),
            'name': 'BDD environment preparation', 'fullName': 'lab5.infrastructure',
            'status': 'broken', 'stage': 'finished', 'start': now, 'stop': now,
            'statusDetails': {'message': message},
            'labels': [{'name': 'suite', 'value': 'Lab 5 infrastructure'}]})
    junit = output / 'junit'
    junit.mkdir(parents=True, exist_ok=True)
    if always or not list(junit.glob('*.xml')):
        suite = ET.Element('testsuite', name='lab5.infrastructure', tests='1', errors='1')
        case = ET.SubElement(suite, 'testcase', name='BDD environment preparation')
        ET.SubElement(case, 'error', message=message)
        ET.ElementTree(suite).write(junit / 'infrastructure.xml', encoding='utf-8', xml_declaration=True)


def fallback_html(output, message):
    destination = output / 'report.html'
    if destination.exists():
        return
    destination.write_text('<!doctype html><html lang="ru"><meta charset="utf-8">'
        '<title>ЛР5 — отчёт</title><h1>ЛР5: запуск не завершён</h1><p>'
        + html.escape(message) + '</p><p>BDD-сценарии не объявляются успешными. '
        'Журналы инфраструктуры и JUnit находятся рядом с отчётом.</p></html>', encoding='utf-8')


def container_main(report_only):
    output = Path(os.environ.get('LAB5_ARTIFACTS', '/artifacts'))
    output.mkdir(parents=True, exist_ok=True)
    for name in ('allure-results', 'junit'):
        (output / name).mkdir(exist_ok=True)
    code = 1
    if not report_only:
        try:
            code = subprocess.run([sys.executable, '-m', 'behave', 'features',
                '--format', 'allure_behave.formatter:AllureFormatter',
                '--outfile', str(output / 'allure-results'), '--format', 'progress',
                '--junit', '--junit-directory', str(output / 'junit')],
                cwd='/client', timeout=600, check=False).returncode
        except (OSError, subprocess.TimeoutExpired):
            broken_result(output, 'BDD client was interrupted before completion', always=True)
    else:
        broken_result(output, 'The test environment could not start; BDD scenarios were not executed', always=True)
    if code and not list((output / 'allure-results').glob('*-result.json')):
        broken_result(output, 'BDD did not produce complete results')
    if not report_only:
        cleanup = output / 'cleanup-evidence.json'
        try:
            cleanup_ok = json.loads(cleanup.read_text(encoding='utf-8')).get('status') == 'passed'
        except (OSError, ValueError):
            cleanup_ok = False
        if not cleanup_ok:
            code = 1
            broken_result(output, 'Technical-user or session cleanup was not confirmed', always=True)
    report_codes = []
    for folder, arguments in (('allure-report', []), ('allure-single', ['--single-file'])):
        try:
            report_codes.append(subprocess.run(['allure', 'generate',
                str(output / 'allure-results'), '--output', str(output / folder), '--clean', *arguments],
                timeout=180, check=False).returncode)
        except (OSError, subprocess.TimeoutExpired):
            report_codes.append(1)
    single = output / 'allure-single/index.html'
    if single.exists():
        shutil.copyfile(single, output / 'report.html')
    fallback_html(output, 'The Allure renderer could not complete')
    write_json(output / 'client-summary.json', {'bdd_exit_code': code,
        'allure_exit_codes': report_codes, 'finished_at': iso(),
        'passwords_in_command_arguments': False})
    return 0 if code == 0 and not any(report_codes) else 1


def execute(command, log, env, timeout=180, check=True):
    # Arguments contain file paths and public identifiers, never credential values.
    with log.open('w', encoding='utf-8') as stream:
        result = subprocess.run(command, cwd=ROOT, env=env, stdout=stream,
            stderr=subprocess.STDOUT, timeout=timeout, check=False)
    if check and result.returncode:
        raise RuntimeError('Command failed; see ' + log.name)
    return result.returncode


def free_port(preferred):
    with socket.socket() as listener:
        try:
            listener.bind(('127.0.0.1', preferred))
        except OSError:
            listener.bind(('127.0.0.1', 0))
        return listener.getsockname()[1]


def image_id(tag):
    result = subprocess.run(['docker', 'image', 'inspect', '--format', '{{.Id}}', tag],
        check=True, capture_output=True, text=True, timeout=30)
    value = result.stdout.strip()
    if not re.fullmatch(r'sha256:[a-f0-9]{64}', value):
        raise RuntimeError('Invalid Docker image identity')
    return value


def remove_credentials(directory, run_id):
    directory = Path(directory)
    expected_prefix = 'dentobase-lab5-' + run_id + '-'
    if (directory.is_symlink() or directory.resolve().parent != Path('/tmp')
            or not directory.name.startswith(expected_prefix) or not directory.name.endswith('-secrets')):
        raise RuntimeError('Refusing to remove an unrelated credential directory')
    if directory.exists():
        for name in SECRET_FILES:
            item = directory / name
            if item.is_symlink():
                raise RuntimeError('Unexpected credential symlink')
            if item.exists():
                item.unlink()
        directory.rmdir()


def leak_audit(output, values):
    needles = [value.encode() for value in values if value]
    found = False
    for path in output.rglob('*'):
        if not path.is_file() or path.is_symlink():
            continue
        tail = b''
        with path.open('rb') as stream:
            while block := stream.read(1024 * 1024):
                data = tail + block
                if any(needle in data for needle in needles):
                    found = True
                    break
                tail = data[-max(map(len, needles), default=1):]
        if found:
            content = path.read_bytes()
            for needle in needles:
                content = content.replace(needle, b'[REDACTED]')
            path.write_bytes(content)
    if found:
        # Allure's single-page bundle can encode JSON; discard all rendered
        # copies after a leak rather than publish encoded credential content.
        for name in ('allure-report', 'allure-single'):
            directory = output / name
            if directory.exists() and directory.resolve().parent == output.resolve():
                shutil.rmtree(directory)
        (output / 'report.html').unlink(missing_ok=True)
        fallback_html(output, 'Credential audit failed; generated HTML was withheld and diagnostics were redacted')
        raise RuntimeError('A credential value was removed from generated artifacts')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--run-id')
    parser.add_argument('--no-build', action='store_true')
    parser.add_argument('--keep', action='store_true', help='Retain the stand and its private credential files')
    parser.add_argument('--serve', action='store_true', help='Start a demonstration stand without running BDD')
    parser.add_argument('--keep-alive', action='store_true', help='Keep the retained WSL demonstration session alive')
    parser.add_argument('--stop', metavar='RUN_ID')
    parser.add_argument('--require-ci-secret', action='store_true')
    parser.add_argument('--admin-email', default='presnyakov@bmstu.ru')
    parser.add_argument('--http-port', type=int, default=8085)
    parser.add_argument('--mail-port', type=int, default=8025)
    parser.add_argument('--container', action='store_true', help=argparse.SUPPRESS)
    parser.add_argument('--report-only', action='store_true', help=argparse.SUPPRESS)
    args = parser.parse_args()
    if args.container:
        return container_main(args.report_only)
    if args.keep_alive and not (args.serve or args.keep):
        parser.error('--keep-alive requires --serve or --keep')
    if os.name != 'posix':
        parser.error('Run in Linux/WSL with Docker Linux engine')
    if not shutil.which('docker'):
        parser.error('Docker was not found')
    run_id = args.stop or args.run_id or datetime.now(timezone.utc).strftime('%Y%m%d-%H%M%S-') + uuid.uuid4().hex[:6]
    if not re.fullmatch(r'[a-z0-9][a-z0-9-]{0,47}', run_id):
        parser.error('Use 1..48 lowercase letters, digits or hyphens for run-id')
    project = 'dentobase-lab5-' + run_id
    output = ROOT / 'test-results/lab5' / run_id
    compose = ['docker', 'compose', '-f', str(ROOT / 'compose.lab5.yml'), '-p', project]
    inherited = dict(os.environ)
    admin_password = inherited.pop('DENTOBASE_LAB5_ADMIN_PASSWORD', '')
    if args.stop:
        state = json.loads((output / 'stand.json').read_text(encoding='utf-8'))
        if state['project'] != project:
            raise RuntimeError('Stand identity mismatch')
        env = dict(inherited, **state['compose_environment'])
        execute(compose + ['down', '--volumes', '--remove-orphans', '--timeout', '20'],
            output / 'stand-stop.log', env, timeout=90)
        remove_credentials(state['secrets_directory'], run_id)
        state.update(status='stopped', stopped_at=iso(), credentials_removed=True)
        write_json(output / 'stand.json', state)
        print('Stopped; private credentials and disposable storage removed: ' + run_id)
        return 0
    if output.exists():
        parser.error('This run-id already has results; choose a new ID')
    if args.require_ci_secret and not admin_password:
        parser.error('Configure the DENTOBASE_LAB5_ADMIN_PASSWORD GitHub Actions secret')
    if admin_password and not (12 <= len(admin_password) <= 128):
        parser.error('The configured application admin secret must contain 12..128 characters')
    if any(character in args.admin_email for character in ('\n', '\r', '\0')) or '@' not in args.admin_email:
        parser.error('Invalid administrator email')
    output.mkdir(parents=True)
    (output / 'application').mkdir()
    credentials = Path(tempfile.mkdtemp(prefix=project + '-', suffix='-secrets', dir='/tmp'))
    credentials.chmod(0o700)
    secret_values = {'postgres_password': secrets.token_urlsafe(36),
        'admin_password': admin_password or ('Lab5!' + secrets.token_urlsafe(32) + '9'),
        'otp_secret': secrets.token_hex(32)}
    for name, value in secret_values.items():
        descriptor = os.open(credentials / name, os.O_CREAT | os.O_EXCL | os.O_WRONLY, 0o600)
        with os.fdopen(descriptor, 'w', encoding='utf-8') as stream:
            stream.write(value + '\n')
    app_tag = 'dentobase-lab5-app:local' if args.no_build else 'dentobase-lab5-app:' + run_id
    test_tag = 'dentobase-lab5-tests:local' if args.no_build else 'dentobase-lab5-tests:' + run_id
    env = dict(inherited, LAB5_RUN_ID=run_id, LAB5_ARTIFACTS_HOST=output.as_posix(),
        LAB5_SECRETS_HOST=credentials.as_posix(), LAB5_ADMIN_EMAIL=args.admin_email,
        LAB5_UID=str(os.getuid()), LAB5_GID=str(os.getgid()),
        LAB5_OTP_TTL_SECONDS='300' if args.serve else '10',
        LAB5_HTTP_PORT=str(free_port(args.http_port)), LAB5_MAIL_PORT=str(free_port(args.mail_port)),
        LAB5_APP_IMAGE=app_tag, LAB5_TEST_IMAGE=test_tag)
    # This allowlist contains paths, ports and public identities only.
    safe_env = {key: env[key] for key in ('LAB5_RUN_ID', 'LAB5_ARTIFACTS_HOST', 'LAB5_SECRETS_HOST',
        'LAB5_ADMIN_EMAIL', 'LAB5_UID', 'LAB5_GID', 'LAB5_HTTP_PORT', 'LAB5_MAIL_PORT',
        'LAB5_APP_IMAGE', 'LAB5_TEST_IMAGE', 'LAB5_OTP_TTL_SECONDS')}
    state = {'run_id': run_id, 'project': project, 'status': 'preparing', 'started_at': iso(),
        'secrets_directory': credentials.as_posix(), 'compose_environment': safe_env,
        'credential_source': 'GitHub Actions secret' if admin_password else 'runtime random generator',
        'admin_email': args.admin_email, 'credentials_removed': False,
        'app_url': 'http://127.0.0.1:' + env['LAB5_HTTP_PORT'],
        'mail_url': 'http://127.0.0.1:' + env['LAB5_MAIL_PORT'],
        'report': 'report.html'}
    write_json(output / 'stand.json', state)
    code, tests_started, keep = 1, False, args.keep or args.serve

    def interrupted(_signum, _frame):
        raise KeyboardInterrupt()

    signal.signal(signal.SIGTERM, interrupted)
    try:
        if not args.no_build:
            print('Building the HTTP application and independent BDD client...', flush=True)
            for tag, dockerfile, log in ((test_tag, 'tests/lab5/Dockerfile.tests', 'build-tests.log'),
                    (app_tag, 'tests/lab5/Dockerfile', 'build-app.log')):
                execute(['docker', 'build', '-t', tag, '-f', dockerfile, str(ROOT)],
                    output / log, env, timeout=1800)
            execute(['docker', 'tag', app_tag, 'dentobase-lab5-app:local'], output / 'cache-app.log', env)
            execute(['docker', 'tag', test_tag, 'dentobase-lab5-tests:local'], output / 'cache-tests.log', env)
        env.update(LAB5_APP_IMAGE=image_id(app_tag), LAB5_TEST_IMAGE=image_id(test_tag))
        state['compose_environment'].update(LAB5_APP_IMAGE=env['LAB5_APP_IMAGE'], LAB5_TEST_IMAGE=env['LAB5_TEST_IMAGE'])
        state['image_ids'] = {'application': env['LAB5_APP_IMAGE'], 'bdd_client': env['LAB5_TEST_IMAGE']}
        write_json(output / 'stand.json', state)
        print('Starting the authentication/SMTP test stand...', flush=True)
        execute(compose + ['up', '-d', '--wait', 'postgres', 'redis', 'mailpit', 'app'],
            output / 'stand-start.log', env, timeout=240)
        state.update(status='running', started_tests_at=iso())
        write_json(output / 'stand.json', state)
        if args.serve:
            code = 0
        else:
            tests_started = True
            code = execute(compose + ['run', '--rm', '--no-deps', '--name', project + '-bdd', 'tests'],
                output / 'bdd.log', env, timeout=1000, check=False)
            state['bdd_exit_code'] = code
    except (OSError, RuntimeError, subprocess.SubprocessError, KeyboardInterrupt) as error:
        state.update(error=type(error).__name__, error_message='Environment or BDD execution could not complete')
        print('The stand could not complete; see its generated report and infrastructure logs.', file=sys.stderr)
        keep = False
    finally:
        signal.signal(signal.SIGTERM, signal.SIG_IGN)
        signal.signal(signal.SIGINT, signal.SIG_IGN)
        if not args.serve and not (output / 'report.html').exists():
            broken_result(output, 'The BDD stage did not produce a complete report', always=True)
            try:
                execute(compose + ['run', '--rm', '--no-deps', 'tests', '--report-only'],
                    output / 'report-fallback.log', env, timeout=420, check=False)
            except (OSError, subprocess.SubprocessError):
                pass
            fallback_html(output, 'Infrastructure failure prevented a complete BDD report')
        try:
            leak_audit(output, secret_values.values())
            state['credential_artifact_audit'] = 'passed'
        except (OSError, RuntimeError):
            state['credential_artifact_audit'] = 'failed'
            code, keep = 1, False
        if not keep:
            try:
                # A killed client must release all HTTP sessions before storage removal.
                execute(['docker', 'rm', '-f', project + '-bdd'], output / 'client-remove.log', env,
                    timeout=45, check=False)
                cleanup = execute(compose + ['down', '--volumes', '--remove-orphans', '--timeout', '20'],
                    output / 'stand-down.log', env, timeout=90, check=False)
                state['teardown_exit_code'] = cleanup
                if cleanup:
                    code = 1
            except (OSError, subprocess.SubprocessError):
                state['teardown_error'] = 'Docker cleanup could not finish'
                code = 1
            try:
                remove_credentials(credentials, run_id)
                state['credentials_removed'] = True
            except (OSError, RuntimeError):
                state['credential_cleanup_error'] = 'Private credential cleanup could not finish'
                code = 1
        state.update(status='retained' if keep else ('completed' if code == 0 else 'failed'),
            finished_at=iso(), exit_code=code, tests_started=tests_started)
        write_json(output / 'stand.json', state)
        print('Results: ' + str(output), flush=True)
        if (output / 'report.html').exists():
            print('Allure: ' + str(output / 'report.html'), flush=True)
        if keep:
            print('Application: ' + state['app_url'], flush=True)
            print('Mailpit: ' + state['mail_url'], flush=True)
            print('Stop: python3 tests/lab5/run.py --stop ' + run_id, flush=True)
    if keep and args.keep_alive:
        signal.signal(signal.SIGINT, signal.default_int_handler)
        signal.signal(signal.SIGTERM, interrupted)
        try:
            while True:
                running = subprocess.run(compose + ['ps', '--status', 'running', '--services'],
                    cwd=ROOT, env=env, capture_output=True, text=True, timeout=30, check=True)
                if not {'app', 'mailpit'} <= set(running.stdout.split()):
                    break
                time.sleep(10)
        except KeyboardInterrupt:
            pass
    return code


if __name__ == '__main__':
    sys.exit(main())
