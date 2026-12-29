"""BDD fixtures: create a user before each scenario and always dispose it."""
import logging
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from clients import AuthRuntime


def before_all(context):
    logging.getLogger('urllib3').setLevel(logging.WARNING)
    context.auth_runtime = AuthRuntime()
    context.auth_runtime.start()


def before_scenario(context, scenario):
    context.account = None
    context.session_token = None
    context.additional_tokens = []
    context.original_password = None
    context.new_password = None
    context.challenge = None
    context.recovery_challenge = None
    context.last_response = None
    context.responses = []
    age = 91 if 'password_expired' in scenario.effective_tags else 0
    context.account = context.auth_runtime.create_account(age)
    context.original_password = context.account.password


def after_scenario(context, scenario):
    account = getattr(context, 'account', None)
    if account is not None:
        context.auth_runtime.dispose(account)
    # The scenario context is discarded by behave. No password/token attachment is made.


def after_all(context):
    runtime = getattr(context, 'auth_runtime', None)
    if runtime is not None:
        runtime.finish()
