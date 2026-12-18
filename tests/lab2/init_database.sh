#!/usr/bin/env bash
set -euo pipefail
[[ "${POSTGRES_DB:-}" == dentobase_lab2 ]] || { echo 'Refusing non-Lab2 DB' >&2; exit 1; }
: "${DENTOBASE_RUN_ID:?Run identity is required}"
psql --username "$POSTGRES_USER" --dbname "$POSTGRES_DB" \
    -v ON_ERROR_STOP=1 -v run_id="$DENTOBASE_RUN_ID" -f /lab2/seed.sql
