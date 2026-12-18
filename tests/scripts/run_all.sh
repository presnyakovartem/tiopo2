#!/usr/bin/env bash
source "$(dirname -- "${BASH_SOURCE[0]}")/common.sh"
BUILD_DIR="${1:-build-test}"
RESULTS_DIR="${DENTOBASE_RESULTS_DIR:-test-results/unit}"
if ! command -v java >/dev/null 2>&1 || ! command -v allure >/dev/null 2>&1; then
    echo "Install Allure 2 and Java first (tests/README.md), or run tests/scripts/run_tests.sh for unit tests with XML only." >&2
    exit 1
fi
configure_tests "$BUILD_DIR" "${DENTOBASE_COVERAGE:-OFF}"
test_status=0
run_unit_tests "$BUILD_DIR" "$RESULTS_DIR" || test_status=$?
report_status=0
bash "$PROJECT_ROOT/tests/scripts/run_allure.sh" "$RESULTS_DIR" || report_status=$?
if (( test_status != 0 )); then exit "$test_status"; fi
exit "$report_status"
