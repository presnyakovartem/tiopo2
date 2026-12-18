#!/usr/bin/env bash
set -euo pipefail
if [[ "${1:-}" == --offline-unit ]]; then
    mkdir -p /artifacts/results
    exec build-lab2/dist/dentobase_tests --gtest_shuffle \
        --gtest_random_seed="${DENTOBASE_TEST_SEED:-2026}" \
        --gtest_output=xml:/artifacts/results/offline-unit.xml
fi
# Only preparation initializes the marker. Later stages must reach the Python
# coordinator even after a store fails, so it can record the error and report.
if [[ "${1:-}" == --prepare ]]; then
    [[ "${PGDATABASE:-}" == dentobase_lab2 ]] || { echo 'Refusing non-Lab2 DB' >&2; exit 1; }
    : "${DENTOBASE_RUN_ID:?Run identity is required}"
    [[ "${REDIS_HOST:-}" == redis ]] || { echo 'Unexpected Redis host' >&2; exit 1; }
    redis-cli -h "$REDIS_HOST" -p "${REDIS_PORT:-6379}" SET lab2:safety:run_id "$DENTOBASE_RUN_ID" NX >/dev/null
    [[ "$(redis-cli --raw -h "$REDIS_HOST" -p "${REDIS_PORT:-6379}" GET lab2:safety:run_id)" == "$DENTOBASE_RUN_ID" ]] || {
        echo 'Redis safety marker belongs to another run' >&2; exit 1;
    }
fi
exec python3 tests/lab2/run_pipeline.py "$@"
