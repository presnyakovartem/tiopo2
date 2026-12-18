#!/usr/bin/env bash
source "$(dirname -- "${BASH_SOURCE[0]}")/common.sh"

confirmed=false
demo_data=true
for argument in "$@"; do
    case "$argument" in
        --yes) confirmed=true ;;
        --no-demo-data) demo_data=false ;;
        --help|-h)
            echo "Usage: bash scripts/reset.sh --yes [--no-demo-data]"
            echo "Recreate dentobase_test and replace all application data."
            echo "By default, load 1000 demo rows per table after recreation."
            exit 0
            ;;
        *) echo "Unknown option: $argument. Use --help." >&2; exit 2 ;;
    esac
done
if ! "$confirmed"; then
    echo "Reset deletes all data in $DATABASE_NAME. Pass --yes explicitly to recreate it." >&2
    echo "For a normal first or repeated launch, use: bash scripts/start.sh" >&2
    exit 2
fi

init_compose
compose up -d postgres redis
wait_for_services
psql_database postgres --command="SELECT pg_terminate_backend(pid) FROM pg_stat_activity WHERE datname = '$DATABASE_NAME';"
psql_database postgres --command="DROP DATABASE IF EXISTS $DATABASE_NAME;"
psql_database postgres --command="CREATE DATABASE $DATABASE_NAME;"
for sql_file in schema functions triggers roles; do
    psql_database "$DATABASE_NAME" --file=- < "$PROJECT_ROOT/database/$sql_file.sql"
done
verify_database_schema
if "$demo_data"; then
    load_demo_data_if_empty
fi
echo "Database $DATABASE_NAME recreated successfully."
