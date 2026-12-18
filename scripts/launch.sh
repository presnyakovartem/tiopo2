#!/usr/bin/env bash
set -euo pipefail
PROJECT_ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$PROJECT_ROOT"
role="${1:-admin}"
if [[ "$role" == --help || "$role" == -h ]]; then
    echo "Usage: bash scripts/launch.sh [admin|doctor|technician]"
    exit 0
fi
if (( $# > 1 )); then echo "Expected one role argument" >&2; exit 2; fi
case "$role" in
    admin|doctor|technician) ;;
    *) echo "Unknown role: $role" >&2; exit 2 ;;
esac
if [[ ! -x "$PROJECT_ROOT/build/dist/dentobase_gui_app" ]]; then
    echo "Build the application first: bash scripts/first_run.sh" >&2
    exit 1
fi
if [[ -z "${DISPLAY:-}" && -z "${WAYLAND_DISPLAY:-}" ]]; then
    echo "No graphical display found. Enable WSLg/X11." >&2
    exit 1
fi
bash "$PROJECT_ROOT/scripts/start.sh"
exec "$PROJECT_ROOT/build/dist/dentobase_gui_app" "$PROJECT_ROOT/config/$role.conf"
