#!/usr/bin/env python3
"""Start a hidden WSL demonstration stand from Windows."""
import argparse
from datetime import datetime
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import time
from urllib.parse import urlsplit
from urllib.request import ProxyHandler, build_opener
import uuid


def service_ready(opener, url, application=False):
    try:
        with opener.open(url, timeout=3) as response:
            if response.status != 200:
                return False
            body = json.load(response)
            return isinstance(body, dict) and (not application or body.get('status') == 'ok')
    except (OSError, ValueError):
        return False


def local_url(value):
    if not isinstance(value, str):
        return None
    try:
        parsed = urlsplit(value)
        valid = (parsed.scheme == 'http' and parsed.hostname == '127.0.0.1'
                 and parsed.username is None and parsed.password is None
                 and parsed.port is not None and 1 <= parsed.port <= 65535
                 and parsed.path in ('', '/') and not parsed.query and not parsed.fragment)
    except ValueError:
        return None
    return value.rstrip('/') if valid else None


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--run-id', default='demo-' + datetime.now().strftime('%Y%m%d-%H%M%S-') + uuid.uuid4().hex[:6])
    parser.add_argument('--distro', default='Ubuntu')
    args = parser.parse_args()
    if os.name != 'nt':
        parser.error('В Linux/WSL используйте: python3 tests/lab5/run.py --serve --keep-alive')
    if not re.fullmatch(r'[a-z0-9][a-z0-9-]{0,47}', args.run_id) or not re.fullmatch(r'[A-Za-z0-9_.-]+', args.distro):
        parser.error('Недопустимый идентификатор стенда или дистрибутива WSL')
    root = Path(__file__).resolve().parents[2]
    output = root / 'test-results/lab5' / args.run_id
    if output.exists():
        parser.error('Этот run-id уже существует. Запустите без --run-id для нового стенда и свежих секретов')
    output.parent.mkdir(parents=True, exist_ok=True)
    log = output.parent / (args.run_id + '-viewer.log')
    error_log = output.parent / (args.run_id + '-viewer-error.log')
    stop_command = f'wsl -d {args.distro} --exec python3 tests/lab5/run.py --stop {args.run_id}'
    new_command = f'py tests/lab5/view.py --distro {args.distro}'

    def startup_error(reason):
        return RuntimeError(reason + '\nЖурнал запуска: ' + str(log)
            + '\nЖурнал ошибок: ' + str(error_log)
            + '\nЖурнал контейнеров: ' + str(output / 'stand-start.log')
            + '\nОстановить частично запущенный стенд: ' + stop_command
            + '\nСоздать новый стенд со свежими секретами: ' + new_command
            + '\nЕсли образы ещё не собраны: wsl -d ' + args.distro
            + ' --exec python3 tests/lab5/run.py --serve --keep-alive')
    startup = subprocess.STARTUPINFO()
    startup.dwFlags |= subprocess.STARTF_USESHOWWINDOW
    startup.wShowWindow = subprocess.SW_HIDE
    try:
        with log.open('w', encoding='utf-8') as stdout, error_log.open('w', encoding='utf-8') as stderr:
            process = subprocess.Popen(['wsl.exe', '-d', args.distro, '--exec', 'python3',
                'tests/lab5/run.py', '--no-build', '--serve', '--keep-alive', '--run-id', args.run_id],
                cwd=root, stdin=subprocess.DEVNULL, stdout=stdout, stderr=stderr, startupinfo=startup,
                creationflags=subprocess.CREATE_NO_WINDOW | subprocess.CREATE_NEW_PROCESS_GROUP)
    except OSError:
        raise startup_error('Не удалось запустить WSL. Проверьте установку и имя дистрибутива.') from None
    opener = build_opener(ProxyHandler({}))
    deadline = time.monotonic() + 120
    app_ready, mail_ready = False, False
    while time.monotonic() < deadline:
        if process.poll() is not None:
            raise startup_error('Запуск демонстрационного стенда завершился с ошибкой.')
        metadata = output / 'stand.json'
        try:
            state = json.loads(metadata.read_text(encoding='utf-8'))
        except (OSError, ValueError):
            # Startup metadata can be absent or briefly unavailable during replacement.
            state = {}
        if isinstance(state, dict):
            if state.get('project') not in (None, 'dentobase-lab5-' + args.run_id):
                raise startup_error('Файл состояния относится к другому стенду.')
            if state.get('status') in ('failed', 'stopped'):
                raise startup_error('Демонстрационный стенд не работает.')
            if state.get('status') == 'retained':
                app_url, mail_url = local_url(state.get('app_url')), local_url(state.get('mail_url'))
                app_ready = bool(app_url and service_ready(opener, app_url + '/health', application=True))
                mail_ready = bool(mail_url and service_ready(opener, mail_url + '/api/v1/messages'))
                if app_ready and mail_ready:
                    print('Application: ' + app_url)
                    print('Mailpit: ' + mail_url)
                    print('Run ID: ' + args.run_id)
                    print(f'Demo: wsl -d {args.distro} --exec python3 tests/lab5/demo.py --run-id {args.run_id} --interactive')
                    print('Stop: ' + stop_command)
                    return
        time.sleep(1)
    raise startup_error('Стенд не готов за 120 секунд: приложение '
        + ('доступно' if app_ready else 'недоступно') + ', Mailpit '
        + ('доступен' if mail_ready else 'недоступен') + '.')


if __name__ == '__main__':
    try:
        main()
    except (RuntimeError, OSError) as error:
        print(str(error), file=sys.stderr)
        sys.exit(1)
