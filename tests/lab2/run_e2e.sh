#!/usr/bin/env bash
# Independent black-box client. The application is already running elsewhere.
set -euo pipefail
: "${DENTOBASE_API_URL:?Set DENTOBASE_API_URL to the application HTTP endpoint}"
script_dir="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
artifacts="${DENTOBASE_ARTIFACTS:-/artifacts}"
binary="${DENTOBASE_E2E_BINARY:-build-lab2/dist/dentobase_e2e_tests}"
mkdir -p "$artifacts/results"
if [[ -e "$artifacts/results/e2e.xml" ]]; then
    echo "Refusing to mix an earlier E2E XML into a fresh run." >&2
    exit 2
fi

# One process runs the complete GoogleTest scenario. A failed scenario prevents
# replay; the outer orchestration still rolls back storage and generates Allure.
set +e
"$binary" --gtest_shuffle --gtest_random_seed="${DENTOBASE_TEST_SEED:-2026}" \
    --gtest_output="xml:$artifacts/results/e2e.xml"
test_status=$?
set -e
if (( test_status != 0 )); then
    exit "$test_status"
fi

set +e
bash "$script_dir/replay_traffic.sh"
replay_status=$?
set -e
python3 - "$artifacts" "$replay_status" <<'PY'
import json
from pathlib import Path
import sys

output = Path(sys.argv[1])
code = int(sys.argv[2])
(output / "replay-status.json").write_text(json.dumps({
    "status": "passed" if code == 0 else "failed", "exit_code": code,
    "reason": "Independent HTTP request replay and traffic capture",
}, indent=2) + "\n", encoding="utf-8")
PY
exit "$replay_status"
