#!/usr/bin/env bash
set -euo pipefail

PROJECT_ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../.." && pwd)"
cd "$PROJECT_ROOT"

configure_tests() {
    local build_dir="$1"
    local coverage="${2:-OFF}"
    local cmake_args=(
        -S "$PROJECT_ROOT" -B "$build_dir"
        -DBUILD_TESTING=ON -DDENTOBASE_BUILD_GUI=OFF
        -DDENTOBASE_BUILD_INTEGRATION_TESTS=OFF
        -DDENTOBASE_ENABLE_COVERAGE="$coverage"
        -DDENTOBASE_OFFLINE="${DENTOBASE_OFFLINE:-ON}"
        -DCMAKE_BUILD_TYPE=Debug
    )
    if [[ -n "${DENTOBASE_GTEST_SOURCE_DIR:-}" ]]; then
        cmake_args+=(-DDENTOBASE_GTEST_SOURCE_DIR="$DENTOBASE_GTEST_SOURCE_DIR")
    fi
    cmake "${cmake_args[@]}"
    cmake --build "$build_dir" --target dentobase_tests --parallel "${DENTOBASE_BUILD_JOBS:-2}"
}

run_unit_tests() {
    local build_dir="$1"
    local results_dir="$2"
    mkdir -p "$results_dir"
    # A crash before XML is written must not leave a previous green run behind.
    if [[ -f "$results_dir/gtest.xml" ]]; then
        rm -- "$results_dir/gtest.xml"
    fi
    "$build_dir/dist/dentobase_tests" \
        --gtest_shuffle \
        --gtest_random_seed="${DENTOBASE_TEST_SEED:-0}" \
        --gtest_output="xml:$results_dir/gtest.xml"
}
