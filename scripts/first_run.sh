#!/usr/bin/env bash
set -euo pipefail

PROJECT_ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$PROJECT_ROOT"

demo_args=()
launch_gui=true
role=admin
while (( $# )); do
    case "$1" in
        --demo-data) demo_args=(--demo-data); shift ;;
        --no-launch) launch_gui=false; shift ;;
        --role)
            if (( $# < 2 )); then echo "--role needs admin, doctor or technician" >&2; exit 2; fi
            role="$2"; shift 2 ;;
        -h|--help)
            echo "Usage: bash scripts/first_run.sh [--demo-data] [--no-launch] [--role admin|doctor|technician]"
            echo "Build the GUI and unit tests, run unit tests, start services, then open the GUI."
            echo "Existing database contents are preserved. Demo data is optional."
            exit 0 ;;
        *) echo "Unknown option: $1" >&2; exit 2 ;;
    esac
done
case "$role" in
    admin|doctor|technician) ;;
    *) echo "Unknown role: $role" >&2; exit 2 ;;
esac

for dependency in cmake c++ pkg-config python3; do
    if ! command -v "$dependency" >/dev/null 2>&1; then
        echo "Missing dependency: $dependency. Install the packages listed in README.md." >&2
        exit 1
    fi
done
if "$launch_gui" && [[ -z "${DISPLAY:-}" && -z "${WAYLAND_DISPLAY:-}" ]]; then
    echo "No graphical display found. Enable WSLg/X11 or use --no-launch." >&2
    exit 1
fi
source "$PROJECT_ROOT/scripts/common.sh"
init_compose
if ! docker info >/dev/null 2>&1; then
    echo "Docker is not running or is inaccessible. Start Docker Desktop/Engine and check docker info." >&2
    exit 1
fi

cmake -S "$PROJECT_ROOT" -B "$PROJECT_ROOT/build" \
    -DCMAKE_BUILD_TYPE=Debug -DBUILD_TESTING=ON \
    -DDENTOBASE_BUILD_GUI=ON -DDENTOBASE_BUILD_INTEGRATION_TESTS=OFF \
    -DDENTOBASE_ENABLE_COVERAGE=OFF -DDENTOBASE_OFFLINE=ON
cmake --build "$PROJECT_ROOT/build" --parallel "${DENTOBASE_BUILD_JOBS:-2}"
ctest --test-dir "$PROJECT_ROOT/build" -L unit --output-on-failure
bash "$PROJECT_ROOT/scripts/start.sh" "${demo_args[@]}"

if "$launch_gui"; then
    exec "$PROJECT_ROOT/build/dist/dentobase_gui_app" "$PROJECT_ROOT/config/$role.conf"
fi
echo "Ready. Open the application with: bash scripts/launch.sh $role"
