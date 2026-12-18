#!/usr/bin/env bash
# Compatibility entry point: recreate an empty database, never confirm implicitly.
exec bash "$(dirname -- "${BASH_SOURCE[0]}")/reset.sh" --no-demo-data "$@"
