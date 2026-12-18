#!/usr/bin/env bash
source "$(dirname -- "${BASH_SOURCE[0]}")/common.sh"
# The Lab 2 runner creates and validates its own database and Redis instance.
# It also executes prerequisite unit tests and the subsequent E2E scenario.
exec python3 "$PROJECT_ROOT/tests/lab2/run.py" "$@"
