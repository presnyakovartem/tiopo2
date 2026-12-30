#!/usr/bin/env python3
"""Demonstrate authentication over HTTP; passwords and bearer tokens stay in memory."""
import argparse
from http.client import HTTPException
import json
import os
from pathlib import Path
import re
import secrets
import time
from urllib.error import HTTPError
from urllib.parse import urlencode, urlsplit
from urllib.request import ProxyHandler, Request, build_opener
import uuid


ROOT = Path(__file__).resolve().parents[2]
HTTP = build_opener(ProxyHandler({}))


class StandUnavailable(RuntimeError):
    """An operational preflight failure whose message contains no credentials."""


def preflight(output, run_id):
    try:
        state = json.loads((output / 'stand.json').read_text(encoding='utf-8'))
    except (OSError, UnicodeError, json.JSONDecodeError):
        raise StandUnavailable('Файл stand.json отсутствует, недоступен или повреждён.') from None
    required = ('project', 'status', 'app_url', 'mail_url', 'secrets_directory', 'admin_email')
    if not isinstance(state, dict) or any(not isinstance(state.get(name), str) for name in required):
        raise StandUnavailable('Файл stand.json не содержит корректных параметров стенда.')
    project = 'dentobase-lab5-' + run_id
    if state['project'] != project or state['status'] != 'retained':
        raise StandUnavailable('Этот запуск не содержит сохранённого демонстрационного стенда.')
    try:
        for name in ('app_url', 'mail_url'):
            url = urlsplit(state[name])
            if (url.scheme != 'http' or url.hostname != '127.0.0.1'
                    or url.username is not None or url.password is not None):
                raise ValueError
            url.port
        directory = Path(state['secrets_directory'])
        if (directory.is_symlink() or directory.resolve().parent != Path('/tmp')
                or not directory.name.startswith(project + '-')):
            raise ValueError
    except (OSError, ValueError):
        raise StandUnavailable('В stand.json указаны недопустимые локальные адреса или каталог секретов.') from None
    try:
        password = None
        for name in ('postgres_password', 'admin_password', 'otp_secret'):
            secret_file = directory / name
            if secret_file.is_symlink():
                raise ValueError
            value = secret_file.read_text(encoding='utf-8').rstrip('\r\n')
            if not value.strip():
                raise ValueError
            if name == 'admin_password':
                password = value
        if not 12 <= len(password) <= 128:
            raise ValueError
    except (OSError, UnicodeError, ValueError):
        raise StandUnavailable('Временные файлы секретов отсутствуют, недоступны или повреждены.') from None
    unavailable = []
    for name, path, label in (('app_url', '/health', 'приложение'),
                              ('mail_url', '/readyz', 'Mailpit')):
        try:
            with HTTP.open(Request(state[name] + path, method='GET'), timeout=3) as response:
                if response.status != 200:
                    unavailable.append(label)
        except (OSError, HTTPException):
            unavailable.append(label)
    if unavailable:
        raise StandUnavailable('Проверка готовности не пройдена: ' + ', '.join(unavailable) + '.')
    return state, password


def request(base, method, path, payload=None, token=None):
    headers = {'Accept': 'application/json'}
    if token:
        headers['Authorization'] = 'Bearer ' + token
    data = None
    if payload is not None:
        data = json.dumps(payload).encode()
        headers['Content-Type'] = 'application/json'
    try:
        response = HTTP.open(Request(base + path, data=data, method=method, headers=headers), timeout=20)
    except HTTPError as error:
        response = error
    with response:
        content = response.read()
        return response.status, json.loads(content) if content else {}


def expect(result, status):
    if result[0] != status:
        raise RuntimeError(f'HTTP status: expected {status}, received {result[0]}')
    return result[1]


def mailbox_ids(base, recipient):
    messages = expect(request(base, 'GET', '/api/v1/search?' +
        urlencode({'query': 'to:' + recipient, 'limit': 100})), 200)
    return {message['ID'] for message in messages.get('messages', [])}


def email_code(mail, recipient, before, purpose, challenge=None, interactive=False):
    deadline = time.monotonic() + 20
    while time.monotonic() < deadline:
        for identifier in mailbox_ids(mail, recipient) - before:
            message = expect(request(mail, 'GET', '/api/v1/message/' + identifier), 200)
            body = message.get('Text', '')
            found_id = re.search(r'^Challenge-ID:\s*([a-fA-F0-9-]{36})\s*$', body, re.M)
            found_code = re.search(r'^Code:[ \t]*([0-9]{6})[ \t]*\r?$', body, re.M)
            if (found_id and found_code and ('Purpose: ' + purpose) in body
                    and (challenge is None or challenge == found_id[1])):
                code = input(f'Код из Mailpit для {recipient}: ').strip() if interactive else found_code[1]
                return found_id[1], code
        time.sleep(.2)
    raise RuntimeError('Expected email was not received')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--run-id', required=True)
    parser.add_argument('--interactive', action='store_true', help='Enter codes read manually in Mailpit')
    args = parser.parse_args()
    if os.name != 'posix' or not re.fullmatch(r'[a-z0-9][a-z0-9-]{0,47}', args.run_id):
        parser.error('Use Linux/WSL and a valid run-id')
    output = ROOT / 'test-results/lab5' / args.run_id
    try:
        state, password = preflight(output, args.run_id)
    except StandUnavailable as error:
        parser.exit(2, f'Демонстрационный стенд недоступен. {error}\n'
            'После завершения WSL временные секреты могли исчезнуть; без исходных секретов старый стенд восстановить нельзя.\n'
            'В Windows запустите: py tests/lab5/view.py\n'
            'Дождитесь готовности нового стенда и скопируйте команду Demo, которую он напечатает.\n'
            'Отчёты предыдущих запусков сохранены.\n')
    app, mail = state['app_url'], state['mail_url']
    admin_email = state['admin_email']
    admin = None
    accounts = []
    evidence = []
    completed = False

    def shown(label, status):
        print(f'{label}: HTTP {status}', flush=True)
        evidence.append({'action': label, 'status': status})

    def signin(email, supplied_password):
        before = mailbox_ids(mail, email)
        challenge = expect(request(app, 'POST', '/auth/login',
            {'email': email, 'password': supplied_password}), 200)
        if 'accessToken' in challenge:
            raise RuntimeError('Password alone returned a session')
        shown('Пароль принят; требуется email-код', 200)
        denied = request(app, 'GET', '/api/patients', token=challenge['challengeId'])
        expect(denied, 401)
        shown('Доступ по одному challenge запрещён', 401)
        identifier, code = email_code(mail, email, before, 'login', challenge['challengeId'], args.interactive)
        verified = expect(request(app, 'POST', '/auth/verify', {'challengeId': identifier, 'code': code}), 200)
        shown('Второй фактор подтверждён', 200)
        return verified['accessToken']

    def create(age=0):
        email = 'defense-' + uuid.uuid4().hex + '@example.test'
        supplied = secrets.token_urlsafe(24)
        account = expect(request(app, 'POST', '/auth/users',
            {'email': email, 'password': supplied, 'passwordAgeDays': age}, admin), 201)
        accounts.append(account['id'])
        shown('Технический пользователь создан', 201)
        return email, supplied

    try:
        expect(request(app, 'GET', '/api/patients'), 401)
        shown('Анонимный доступ к данным запрещён', 401)
        admin = signin(admin_email, password)
        del password
        expect(request(app, 'GET', '/auth/me', token=admin), 200)
        shown('Сессия администратора действует', 200)

        email, old = create(91)
        expired = signin(email, old)
        expect(request(app, 'GET', '/api/patients', token=expired), 403)
        shown('Просроченный пароль ограничивает доступ', 403)
        new = secrets.token_urlsafe(24)
        expect(request(app, 'POST', '/auth/change-password',
            {'currentPassword': old, 'newPassword': new}, expired), 200)
        shown('Плановая смена пароля выполнена', 200)
        expect(request(app, 'GET', '/auth/me', token=expired), 401)
        shown('Прежняя сессия отозвана', 401)
        token = signin(email, new)
        expect(request(app, 'GET', '/api/patients', token=token), 200)
        shown('Новый пароль и второй фактор открывают данные', 200)
        expect(request(app, 'POST', '/auth/logout', token=token), 200)

        email, old = create()
        wrong = secrets.token_urlsafe(24)
        for attempt in range(1, 6):
            status = 423 if attempt == 5 else 401
            expect(request(app, 'POST', '/auth/login', {'email': email, 'password': wrong}), status)
            shown(f'Ошибочный пароль, попытка {attempt}', status)
        expect(request(app, 'POST', '/auth/login', {'email': email, 'password': old}), 423)
        shown('Верный пароль заблокированной учётной записи отклонён', 423)
        before = mailbox_ids(mail, email)
        expect(request(app, 'POST', '/auth/recovery', {'email': email}), 202)
        shown('Восстановление по email запрошено', 202)
        identifier, code = email_code(mail, email, before, 'recovery', interactive=args.interactive)
        new = secrets.token_urlsafe(24)
        expect(request(app, 'POST', '/auth/reset',
            {'challengeId': identifier, 'code': code, 'newPassword': new}), 200)
        shown('Пароль восстановлен; блокировка снята', 200)
        token = signin(email, new)
        expect(request(app, 'GET', '/api/patients', token=token), 200)
        expect(request(app, 'POST', '/auth/logout', token=token), 200)
        expect(request(app, 'GET', '/auth/me', token=token), 401)
        shown('Выход отзывает сессию', 401)
        completed = True
    finally:
        cleanup_errors = []
        for identifier in accounts:
            try:
                expect(request(app, 'DELETE', '/auth/users/' + identifier, token=admin), 204)
                shown('Технический пользователь удалён', 204)
            except Exception:
                cleanup_errors.append('Technical user cleanup failed')
        if admin:
            try:
                expect(request(app, 'POST', '/auth/logout', token=admin), 200)
                expect(request(app, 'GET', '/auth/me', token=admin), 401)
            except Exception:
                cleanup_errors.append('Administrator logout failed')
        (output / 'demo-evidence.json').write_text(json.dumps({
            'status': 'passed' if completed and not cleanup_errors else 'failed', 'steps': evidence,
            'cleanup': 'passed' if not cleanup_errors else 'failed',
            'errors': cleanup_errors, 'credentials_in_artifact': False}, ensure_ascii=False, indent=2), encoding='utf-8')
        if cleanup_errors:
            raise RuntimeError('Demonstration cleanup failed')
    print('Демонстрация завершена. Учётные записи и сессии очищены.', flush=True)


if __name__ == '__main__':
    main()
