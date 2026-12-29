"""Independent HTTP clients for the application and the SMTP test mailbox.

This module deliberately has no application, SQL or authentication-library imports.
Credentials live in memory; failures report only operation/status/error code.
"""
from dataclasses import dataclass
import html
import json
import os
from pathlib import Path
import re
import secrets
import time
import uuid

import requests


def strong_password():
    return secrets.token_urlsafe(24) + 'Aa9!'


def expect_status(response, expected):
    if response.status_code != expected:
        raise AssertionError(f'HTTP status: expected {expected}, received {response.status_code}')


def object_body(response):
    try:
        value = response.json()
    except ValueError:
        raise AssertionError('Expected a JSON response') from None
    if not isinstance(value, dict):
        raise AssertionError('Expected a JSON object')
    return value


def expect_error(response, status, code):
    expect_status(response, status)
    value = object_body(response)
    if value.get('error', {}).get('code') != code:
        raise AssertionError('Unexpected public error code')
    if 'accessToken' in value:
        raise AssertionError('An unsuccessful operation returned a session')


class ApiClient:
    def __init__(self, base_url):
        self.base_url = base_url.rstrip('/')
        self.session = requests.Session()
        self.session.trust_env = False
        self.sensitive_values = set()

    def request(self, method, path, payload=None, token=None):
        if isinstance(payload, dict):
            for key in ('password', 'currentPassword', 'newPassword'):
                value = payload.get(key)
                if isinstance(value, str) and len(value) >= 12:
                    self.sensitive_values.add(value)
        headers = {'Accept': 'application/json'}
        if token is not None:
            headers['Authorization'] = 'Bearer ' + token
        try:
            response = self.session.request(method, self.base_url + path, json=payload,
                headers=headers, timeout=(3, 15), allow_redirects=False)
        except requests.RequestException:
            raise AssertionError('Application HTTP operation failed') from None
        try:
            value = response.json()
            access_token = value.get('accessToken') if isinstance(value, dict) else None
            if isinstance(access_token, str) and len(access_token) >= 12:
                self.sensitive_values.add(access_token)
        except ValueError:
            pass
        return response

    def wait_ready(self):
        deadline = time.monotonic() + 45
        while time.monotonic() < deadline:
            try:
                response = self.request('GET', '/health')
                if response.status_code == 200:
                    return
            except AssertionError:
                pass
            time.sleep(.25)
        raise AssertionError('Application did not become ready')

    def close(self):
        self.session.close()


def audit_artifacts(output, sensitive_values):
    """Audit known in-memory credentials; redact findings before a CI upload.

    Allure closes scenario results and behave writes feature JUnit files before
    after_all. Its final global fixture container may be written afterwards;
    the host runner performs a separate final bootstrap-secret audit as well.
    """
    patterns = set()
    for value in sensitive_values:
        if len(value) < 12:
            continue
        variants = {value, html.escape(value, quote=True),
                    json.dumps(value, ensure_ascii=True)[1:-1],
                    json.dumps(value, ensure_ascii=False)[1:-1]}
        patterns.update(variant.encode('utf-8') for variant in variants if variant)
    scanned = 0
    redacted_files = []
    for directory in ('allure-results', 'junit'):
        parent = output / directory
        if not parent.exists():
            continue
        for path in sorted(parent.rglob('*')):
            if not path.is_file():
                continue
            scanned += 1
            data = path.read_bytes()
            found = False
            for pattern in patterns:
                if pattern in data:
                    data = data.replace(pattern, b'[REDACTED]')
                    found = True
            if found:
                path.write_bytes(data)
                redacted_files.append(path.relative_to(output).as_posix())
    return {'passed': not redacted_files, 'files_scanned': scanned,
            'credentials_tracked_in_memory': len(sensitive_values),
            'redacted_files': redacted_files,
            'scope': 'Allure scenario results, attachments and feature JUnit present at after_all',
            'limitation': 'The final Allure global fixture container is written after this hook'}


@dataclass(repr=False)
class EmailChallenge:
    identifier: str
    code: str
    purpose: str


class MailboxClient:
    def __init__(self, base_url):
        self.base_url = base_url.rstrip('/')
        self.session = requests.Session()
        self.session.trust_env = False

    def message_ids(self, recipient):
        try:
            response = self.session.get(self.base_url + '/api/v1/search',
                params={'query': 'to:' + recipient, 'limit': 100}, timeout=(3, 10))
            expect_status(response, 200)
            payload = object_body(response)
            messages = payload.get('messages', payload.get('Messages', []))
            return {message['ID'] for message in messages}
        except (requests.RequestException, KeyError, TypeError):
            raise AssertionError('Mailbox message-list operation failed') from None

    def challenge(self, recipient, purpose, before, identifier=None):
        deadline = time.monotonic() + float(os.environ.get('LAB5_MAIL_TIMEOUT_SECONDS', '20'))
        while time.monotonic() < deadline:
            for message_id in self.message_ids(recipient) - before:
                try:
                    response = self.session.get(self.base_url + '/api/v1/message/' + message_id,
                                                timeout=(3, 10))
                    expect_status(response, 200)
                    message = object_body(response)
                    text = message.get('Text', '')
                    matched_purpose = re.search(r'^Purpose:[ \t]*(login|recovery)[ \t]*\r?$', text, re.M)
                    matched_id = re.search(r'^Challenge-ID:[ \t]*([0-9a-fA-F-]{36})[ \t]*\r?$', text, re.M)
                    matched_code = re.search(r'^Code:[ \t]*([0-9]{6})[ \t]*\r?$', text, re.M)
                    if not (matched_purpose and matched_id and matched_code):
                        continue
                    if matched_purpose[1] != purpose:
                        continue
                    if identifier is not None and matched_id[1] != identifier:
                        continue
                    uuid.UUID(matched_id[1])
                    return EmailChallenge(matched_id[1], matched_code[1], purpose)
                except (requests.RequestException, KeyError, TypeError, ValueError):
                    raise AssertionError('Mailbox message-read operation failed') from None
            time.sleep(.15)
        raise AssertionError('Expected authentication email was not delivered')

    def purge_recipient(self, recipient):
        identifiers = sorted(self.message_ids(recipient))
        if not identifiers:
            return
        try:
            response = self.session.delete(self.base_url + '/api/v1/messages',
                json={'IDs': identifiers}, timeout=(3, 10))
            if response.status_code not in (200, 204):
                raise AssertionError('Mailbox cleanup failed')
        except requests.RequestException:
            raise AssertionError('Mailbox cleanup operation failed') from None

    def close(self):
        self.session.close()


@dataclass(repr=False)
class Account:
    identifier: str
    email: str
    password: str


class AuthRuntime:
    def __init__(self):
        self.api = ApiClient(os.environ.get('LAB5_BASE_URL', 'http://app:8080'))
        self.mailbox = MailboxClient(os.environ.get('LAB5_MAIL_URL', 'http://mailpit:8025'))
        self.admin_email = os.environ.get('LAB5_ADMIN_EMAIL', 'presnyakov@bmstu.ru')
        self.admin_token = None
        self.accounts = {}
        self.cleanup = []

    def login(self, email, password):
        before = self.mailbox.message_ids(email)
        response = self.api.request('POST', '/auth/login', {'email': email, 'password': password})
        expect_status(response, 200)
        body = object_body(response)
        if 'accessToken' in body or body.get('delivery') != 'email':
            raise AssertionError('The password factor did not require email confirmation')
        identifier = body.get('challengeId')
        try:
            uuid.UUID(identifier)
        except (ValueError, TypeError, AttributeError):
            raise AssertionError('No valid challenge identifier was returned') from None
        challenge = self.mailbox.challenge(email, 'login', before, identifier)
        response = self.api.request('POST', '/auth/verify',
            {'challengeId': challenge.identifier, 'code': challenge.code})
        expect_status(response, 200)
        verified = object_body(response)
        token = verified.get('accessToken')
        if not isinstance(token, str) or len(token) < 32:
            raise AssertionError('No valid opaque session was returned after both factors')
        return token, verified, challenge

    def start(self):
        self.api.wait_ready()
        secret_file = Path(os.environ.get('LAB5_ADMIN_PASSWORD_FILE', '/run/secrets/admin_password'))
        try:
            password = secret_file.read_text(encoding='utf-8').rstrip('\r\n')
        except OSError:
            raise AssertionError('Bootstrap secret file is unavailable') from None
        if not password:
            raise AssertionError('Bootstrap secret file is empty')
        self.admin_token, verified, _ = self.login(self.admin_email, password)
        if verified.get('user', {}).get('role') != 'admin':
            raise AssertionError('Bootstrap account is not an administrator')
        del password

    def create_account(self, password_age_days=0):
        email = 'bdd-' + uuid.uuid4().hex + '@example.test'
        password = strong_password()
        response = self.api.request('POST', '/auth/users',
            {'email': email, 'password': password, 'passwordAgeDays': password_age_days}, self.admin_token)
        expect_status(response, 201)
        identifier = object_body(response).get('id')
        if not isinstance(identifier, str):
            raise AssertionError('Created technical user has no identifier')
        try:
            uuid.UUID(identifier)
        except (ValueError, TypeError, AttributeError):
            raise AssertionError('Created technical user has an invalid identifier') from None
        account = Account(identifier, email, password)
        self.accounts[identifier] = account
        return account

    def dispose(self, account, retry=False):
        response = self.api.request('DELETE', '/auth/users/' + account.identifier, token=self.admin_token)
        if retry and response.status_code == 404:
            pass
        else:
            expect_status(response, 204)
        # Disposal is verified through the public login API, not by SQL inspection.
        response = self.api.request('POST', '/auth/login',
            {'email': account.email, 'password': account.password})
        expect_error(response, 401, 'invalid_credentials')
        expect_error(self.api.request('DELETE', '/auth/users/' + account.identifier,
                                     token=self.admin_token), 404, 'user_not_found')
        self.mailbox.purge_recipient(account.email)
        self.accounts.pop(account.identifier, None)
        self.cleanup.append({'user_id': account.identifier, 'deleted': True,
                             'login_after_delete_denied': True, 'second_delete_not_found': True,
                             'mailbox_cleaned': True})

    def finish(self):
        errors = []
        for account in list(self.accounts.values()):
            try:
                self.dispose(account, retry=True)
            except AssertionError:
                errors.append('Technical user cleanup failed')
        admin_revoked = False
        if self.admin_token:
            try:
                response = self.api.request('POST', '/auth/logout', token=self.admin_token)
                expect_status(response, 200)
                expect_error(self.api.request('GET', '/auth/me', token=self.admin_token),
                             401, 'authentication_required')
                admin_revoked = True
            except AssertionError:
                errors.append('Administrator session cleanup failed')
        output = Path(os.environ.get('LAB5_ARTIFACTS', '/artifacts'))
        output.mkdir(parents=True, exist_ok=True)
        try:
            credential_audit = audit_artifacts(output, self.api.sensitive_values)
        except OSError:
            credential_audit = {'passed': False, 'error': 'Artifact audit could not read or redact a file'}
        if not credential_audit['passed']:
            errors.append('Credential artifact audit failed; detected values were redacted when possible')
        (output / 'cleanup-evidence.json').write_text(json.dumps({
            'status': 'passed' if not errors and not self.accounts else 'failed',
            'technical_users': self.cleanup,
            'remaining_technical_users': len(self.accounts),
            'administrator_session_revoked': admin_revoked,
            'application_access': 'public HTTP only',
            'email_access': 'independent Mailpit HTTP client',
            'credential_audit_passed': credential_audit['passed'],
            'credential_audit': credential_audit,
            'errors': errors,
        }, indent=2), encoding='utf-8')
        self.api.close()
        self.mailbox.close()
        if errors or self.accounts:
            raise AssertionError('Authentication test cleanup was incomplete')
