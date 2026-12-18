#!/usr/bin/env bash
source "$(dirname -- "${BASH_SOURCE[0]}")/common.sh"
RESULTS_DIR="${1:-test-results/unit}"
REPORT_DIR="${2:-test-reports/unit}"
if [[ ! -f "$RESULTS_DIR/gtest.xml" ]]; then
    echo "No unit results at $RESULTS_DIR/gtest.xml. Run run_tests.sh first." >&2
    exit 1
fi
export ALLURE_NO_ANALYTICS=1
if ! command -v java >/dev/null 2>&1 || ! command -v allure >/dev/null 2>&1; then
    echo "Install Allure 2 and Java in Linux/WSL, then configure PATH/JAVA_HOME (see tests/README.md)." >&2
    exit 1
fi
allure_command="$(command -v allure)"
# The npm package includes a native shell launcher. Prefer it over the Node.js
# wrapper so generating a Java-based report does not depend on Node's version.
allure_resolved="$(readlink -f -- "$allure_command")"
allure_dist_launcher="$(dirname -- "$allure_resolved")/../dist/bin/allure"
if [[ -x "$allure_dist_launcher" ]]; then
    allure_command="$allure_dist_launcher"
fi
"$allure_command" generate "$RESULTS_DIR" --output "$REPORT_DIR" --clean --single-file
echo "Allure report: $REPORT_DIR/index.html"
# Preserve existing entry points used before reports moved to test-reports/.
# The generated HTML is standalone, so it can be copied without its assets.
if [[ "$REPORT_DIR" == "test-reports/unit" && -d "$PROJECT_ROOT/allure-report" ]]; then
    cp -- "$REPORT_DIR/index.html" "$PROJECT_ROOT/allure-report/index.html"
    echo "Existing report entry point updated: allure-report/index.html"
fi
if [[ "$RESULTS_DIR" == "test-results/unit" && -d "$PROJECT_ROOT/allure-results" ]]; then
    cp -- "$RESULTS_DIR/gtest.xml" "$PROJECT_ROOT/allure-results/gtest.xml"
fi
