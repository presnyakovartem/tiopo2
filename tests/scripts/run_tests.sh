#!/usr/bin/env bash
source "$(dirname -- "${BASH_SOURCE[0]}")/common.sh"
BUILD_DIR="${1:-build-test}"
configure_tests "$BUILD_DIR" "${DENTOBASE_COVERAGE:-OFF}"
run_unit_tests "$BUILD_DIR" "${DENTOBASE_RESULTS_DIR:-test-results/unit}"
