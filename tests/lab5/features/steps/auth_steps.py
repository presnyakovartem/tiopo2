"""Gherkin bindings exercise only the public HTTP contract and a separate inbox."""
from behave import given, when, then

from clients import expect_error, expect_status, object_body, strong_password


def api(context):
    return context.auth_runtime.api


def wrong_code(challenge):
    return f'{(int(challenge.code) + 1) % 1000000:06d}'


def start_password_factor(context, password):
    inbox = context.auth_runtime.mailbox
    before = inbox.message_ids(context.account.email)
    context.last_response = api(context).request('POST', '/auth/login',
        {'email': context.account.email, 'password': password})
    if context.last_response.status_code == 200:
        value = object_body(context.last_response)
        identifier = value.get('challengeId')
        if not isinstance(identifier, str) or len(identifier) != 36 or 'accessToken' in value:
            raise AssertionError('The first factor did not return an isolated email challenge')
        context.challenge_expires_in = value.get('expiresIn')
        context.challenge = inbox.challenge(context.account.email, 'login', before,
                                             identifier)


def verify_challenge(context, challenge, code=None):
    context.last_response = api(context).request('POST', '/auth/verify',
        {'challengeId': challenge.identifier, 'code': challenge.code if code is None else code})
    if context.last_response.status_code == 200:
        value = object_body(context.last_response)
        if not isinstance(value.get('accessToken'), str):
            raise AssertionError('Successful email verification did not return a session')
        context.session_token = value['accessToken']


def complete_login(context, password):
    start_password_factor(context, password)
    expect_status(context.last_response, 200)
    verify_challenge(context, context.challenge)
    expect_status(context.last_response, 200)


def protected_probe(context, token):
    return api(context).request('GET', '/api/patients/00000000-0000-4000-8000-000000000001', token=token)


@given('технический пользователь создан для этого сценария')
def fixture_user_exists(context):
    if context.account is None or not context.account.identifier:
        raise AssertionError('The technical-user fixture is missing')


@then('анонимный запрос профиля отклонён')
def anonymous_denied(context):
    expect_error(api(context).request('GET', '/auth/me'), 401, 'authentication_required')
    expect_error(protected_probe(context, None), 401, 'authentication_required')


@when('пользователь вводит правильный пароль')
def correct_password(context):
    start_password_factor(context, context.original_password)
    expect_status(context.last_response, 200)


@then('сервер предлагает email-подтверждение без сессии')
def no_session_before_second_factor(context):
    value = object_body(context.last_response)
    if value.get('delivery') != 'email' or 'accessToken' in value:
        raise AssertionError('Email confirmation was not required')
    if value.get('challengeId') != context.challenge.identifier:
        raise AssertionError('The email challenge is not correlated with the login request')


@then('идентификатор подтверждения не даёт доступ к профилю')
def challenge_not_session(context):
    expect_error(api(context).request('GET', '/auth/me', token=context.challenge.identifier),
                 401, 'authentication_required')


@when('пользователь подтверждает код из письма')
@when('пользователь подтверждает первоначальный почтовый код')
def confirm_email(context):
    verify_challenge(context, context.challenge)


@when('пользователь ожидает истечения срока почтового кода')
def wait_for_real_expiry(context):
    import time
    ttl = context.challenge_expires_in
    if not isinstance(ttl, int) or not 1 <= ttl <= 30:
        raise AssertionError('The isolated BDD stand must use an OTP lifetime of at most 30 seconds')
    time.sleep(ttl + 1)


@when('пользователь проходит оба фактора входа')
def both_factors(context):
    complete_login(context, context.original_password)


@then('профиль пользователя доступен')
@then('ранее выданная сессия остаётся действующей')
def profile_available(context):
    response = api(context).request('GET', '/auth/me', token=context.session_token)
    expect_status(response, 200)
    value = object_body(response)
    if value.get('id') != context.account.identifier or value.get('role') != 'user':
        raise AssertionError('The session is not bound to the expected user')


@then('защищённый API доступен пользователю')
def business_accessible(context):
    # A missing application object returns 404 only after passing authentication.
    expect_error(protected_probe(context, context.session_token), 404, 'not_found')


@when('пользователь вводит один неправильный почтовый код')
def single_bad_code(context):
    verify_challenge(context, context.challenge, wrong_code(context.challenge))


@then('код отклонён без выдачи сессии')
def bad_code_denied(context):
    expect_error(context.last_response, 401, 'invalid_otp')


@when('пользователь повторяет подтверждение использованного кода')
def replay_code(context):
    verify_challenge(context, context.challenge)


@then('подтверждение недействительно')
def challenge_invalid(context):
    expect_error(context.last_response, 401, 'invalid_challenge')


@when('пользователь выходит из системы')
def logout(context):
    context.last_response = api(context).request('POST', '/auth/logout', token=context.session_token)
    expect_status(context.last_response, 200)


@then('прежняя сессия не даёт доступ к профилю')
def old_session_denied(context):
    expect_error(api(context).request('GET', '/auth/me', token=context.session_token),
                 401, 'authentication_required')


@when('клиент передаёт неизвестный токен')
def unknown_token(context):
    context.last_response = api(context).request('GET', '/auth/me', token=strong_password())


@then('доступ к профилю отклонён')
def access_denied(context):
    expect_error(context.last_response, 401, 'authentication_required')


@when('пользователь пытается создать другую учётную запись')
def unprivileged_create(context):
    context.last_response = api(context).request('POST', '/auth/users',
        {'email': 'forbidden-' + context.account.email, 'password': strong_password()},
        context.session_token)


@then('административная операция запрещена')
def forbidden_admin(context):
    expect_error(context.last_response, 403, 'forbidden')


@when('пользователь четыре раза вводит неправильный пароль')
def four_bad_passwords(context):
    password = strong_password()
    context.responses = [api(context).request('POST', '/auth/login',
        {'email': context.account.email, 'password': password}) for _ in range(4)]


@then('каждая попытка отклонена без сессии')
def password_attempts_denied(context):
    for response in context.responses:
        expect_error(response, 401, 'invalid_credentials')


@when('пользователь вводит неправильный пароль в пятый раз')
def fifth_bad_password(context):
    context.last_response = api(context).request('POST', '/auth/login',
        {'email': context.account.email, 'password': strong_password()})


@when('пользователь исчерпывает лимит ошибок пароля')
def exhaust_password_attempts(context):
    for _ in range(4):
        response = api(context).request('POST', '/auth/login',
            {'email': context.account.email, 'password': strong_password()})
        expect_error(response, 401, 'invalid_credentials')
    fifth_bad_password(context)


@then('учётная запись заблокирована')
@then('учётная запись остаётся заблокированной')
def account_locked(context):
    expect_error(context.last_response, 423, 'account_locked')


@when('пользователь вводит правильный пароль после блокировки')
def valid_password_after_lock(context):
    context.last_response = api(context).request('POST', '/auth/login',
        {'email': context.account.email, 'password': context.original_password})


@when('пользователь четыре раза вводит неправильный почтовый код')
def four_bad_codes(context):
    context.responses = [api(context).request('POST', '/auth/verify',
        {'challengeId': context.challenge.identifier, 'code': wrong_code(context.challenge)}) for _ in range(4)]


@then('каждый неправильный код отклонён')
def wrong_code_responses(context):
    for response in context.responses:
        expect_error(response, 401, 'invalid_otp')


@when('пользователь вводит неправильный почтовый код в пятый раз')
def fifth_bad_code(context):
    verify_challenge(context, context.challenge, wrong_code(context.challenge))


@then('лимит почтовых попыток исчерпан')
def otp_limit(context):
    expect_error(context.last_response, 429, 'otp_attempts_exceeded')


@when('пользователь запрашивает восстановление доступа')
def request_recovery(context):
    inbox = context.auth_runtime.mailbox
    before = inbox.message_ids(context.account.email)
    context.last_response = api(context).request('POST', '/auth/recovery', {'email': context.account.email})
    expect_status(context.last_response, 202)
    context.recovery_challenge = inbox.challenge(context.account.email, 'recovery', before)


@then('ответ восстановления не содержит секретов')
def generic_recovery(context):
    expect_status(context.last_response, 202)
    value = object_body(context.last_response)
    if set(value) != {'message'} or not isinstance(value['message'], str):
        raise AssertionError('Recovery disclosed account or challenge information')


def reset_request(context, code):
    return api(context).request('POST', '/auth/reset', {
        'challengeId': context.recovery_challenge.identifier,
        'code': code, 'newPassword': context.new_password,
    })


@when('пользователь задаёт новый пароль с кодом из письма восстановления')
def reset_password(context):
    context.new_password = strong_password()
    context.last_response = reset_request(context, context.recovery_challenge.code)


@then('восстановление завершено')
def recovery_completed(context):
    expect_status(context.last_response, 200)


@then('старый пароль отклонён')
def old_password_denied(context):
    response = api(context).request('POST', '/auth/login',
        {'email': context.account.email, 'password': context.original_password})
    expect_error(response, 401, 'invalid_credentials')


@when('пользователь входит с новым паролем и подтверждает email')
def login_new_password(context):
    complete_login(context, context.new_password)


@when('клиент сравнивает восстановление известного и неизвестного адреса')
def compare_recovery(context):
    import uuid
    responses = [api(context).request('POST', '/auth/recovery', {'email': email}) for email in
        (context.account.email, 'unknown-' + uuid.uuid4().hex + '@example.test')]
    for response in responses:
        expect_status(response, 202)
    context.responses = responses


@then('оба ответа одинаковы и не содержат идентификатора подтверждения')
def recovery_does_not_enumerate(context):
    first, second = [object_body(response) for response in context.responses]
    if first != second or set(first) != {'message'}:
        raise AssertionError('Recovery response disclosed account existence')


@when('пользователь четыре раза вводит неправильный код восстановления')
def four_wrong_recovery_codes(context):
    context.new_password = strong_password()
    context.responses = [reset_request(context, wrong_code(context.recovery_challenge)) for _ in range(4)]


@when('пользователь вводит неправильный код восстановления в пятый раз')
def fifth_wrong_recovery_code(context):
    context.last_response = reset_request(context, wrong_code(context.recovery_challenge))


@when('пользователь пробует правильный код использованного восстановления')
def replay_recovery(context):
    context.last_response = reset_request(context, context.recovery_challenge.code)


@then('профиль требует плановой смены пароля')
def password_change_due(context):
    response = api(context).request('GET', '/auth/me', token=context.session_token)
    expect_status(response, 200)
    if object_body(response).get('passwordChangeRequired') is not True:
        raise AssertionError('Expired password did not require scheduled rotation')


@then('защищённый API требует смены пароля')
def expired_api_denied(context):
    expect_error(protected_probe(context, context.session_token), 403, 'password_change_required')


@when('пользователь меняет пароль с правильным текущим паролем')
def change_password(context):
    context.new_password = strong_password()
    context.last_response = api(context).request('POST', '/auth/change-password',
        {'currentPassword': context.original_password, 'newPassword': context.new_password}, context.session_token)


@then('пароль изменён с завершением прежней сессии')
def password_changed(context):
    expect_status(context.last_response, 200)
    old_session_denied(context)


@then('профиль больше не требует смены пароля')
def password_no_longer_due(context):
    response = api(context).request('GET', '/auth/me', token=context.session_token)
    expect_status(response, 200)
    if object_body(response).get('passwordChangeRequired') is not False:
        raise AssertionError('The new password is still marked expired')


@when('пользователь меняет пароль с неправильным текущим паролем')
def change_wrong_current(context):
    context.last_response = api(context).request('POST', '/auth/change-password',
        {'currentPassword': strong_password(), 'newPassword': strong_password()}, context.session_token)


@then('смена отклонена из-за текущего пароля')
def wrong_current_denied(context):
    expect_error(context.last_response, 401, 'invalid_credentials')


@when('пользователь пытается повторно назначить текущий пароль')
def reuse_password(context):
    context.last_response = api(context).request('POST', '/auth/change-password',
        {'currentPassword': context.original_password, 'newPassword': context.original_password}, context.session_token)


@then('повторное использование пароля запрещено')
def reuse_denied(context):
    expect_error(context.last_response, 400, 'password_reuse')


@when('пользователь задаёт слишком короткий новый пароль')
def weak_password(context):
    import secrets
    context.last_response = api(context).request('POST', '/auth/change-password',
        {'currentPassword': context.original_password, 'newPassword': secrets.token_urlsafe(3)}, context.session_token)


@then('политика нового пароля не выполнена')
def weak_password_denied(context):
    expect_error(context.last_response, 400, 'invalid_password')


@when('пользователь получает две независимые сессии после email-подтверждения')
def two_sessions(context):
    complete_login(context, context.original_password)
    first = context.session_token
    complete_login(context, context.original_password)
    context.additional_tokens = [first, context.session_token]


@then('обе сессии действуют')
def both_sessions_valid(context):
    for token in context.additional_tokens:
        expect_status(api(context).request('GET', '/auth/me', token=token), 200)


@then('обе прежние сессии недействительны')
def both_sessions_revoked(context):
    for token in context.additional_tokens:
        expect_error(api(context).request('GET', '/auth/me', token=token), 401, 'authentication_required')
