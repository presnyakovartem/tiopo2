#!/usr/bin/env bash
export DENTOBASE_OFFLINE=ON
bash "$(dirname -- "${BASH_SOURCE[0]}")/run_tests.sh" "${1:-build-test}"
