#!/usr/bin/env bash
source "$(dirname -- "${BASH_SOURCE[0]}")/common.sh"
BUILD_DIR="${1:-build-coverage}"
OUT_DIR="${2:-coverage-unit}"
configure_tests "$BUILD_DIR" ON
# Remove only gcov counters in this build tree: every report describes this run.
python3 - "$BUILD_DIR" <<'PY'
from pathlib import Path
import sys
root = Path.cwd().resolve()
build = Path(sys.argv[1]).resolve()
if build == root or root not in build.parents:
    raise SystemExit("Coverage build directory must be inside the project")
for counter in build.rglob("*.gcda"):
    counter.unlink()
PY
test_status=0
run_unit_tests "$BUILD_DIR" test-results/coverage || test_status=$?
mkdir -p "$OUT_DIR"
gcovr --root "$PROJECT_ROOT" \
    --filter 'src/.*' \
    --exclude 'src/gui/.*' \
    --print-summary \
    --html-details "$OUT_DIR/report.html" \
    --xml "$OUT_DIR/coverage.xml" \
    --json-summary "$OUT_DIR/summary.json" \
    "$BUILD_DIR"
echo "Line and branch coverage: $OUT_DIR/report.html"
exit "$test_status"
