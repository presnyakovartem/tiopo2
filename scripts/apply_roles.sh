#!/usr/bin/env bash
source "$(dirname -- "${BASH_SOURCE[0]}")/common.sh"
if [[ "$#" != "0" ]]; then
    if [[ "$#" == "1" && ( "$1" == "--help" || "$1" == "-h" ) ]]; then
        echo "Usage: bash scripts/apply_roles.sh (requires running PostgreSQL)"
        exit 0
    fi
    echo "Unknown arguments. Use --help." >&2
    exit 2
fi
init_compose
psql_database "$DATABASE_NAME" --file=- < "$PROJECT_ROOT/database/roles.sql"
echo "Roles applied successfully."
