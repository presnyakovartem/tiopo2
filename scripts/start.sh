#!/usr/bin/env bash
source "$(dirname -- "${BASH_SOURCE[0]}")/common.sh"

demo_data=false
for argument in "$@"; do
    case "$argument" in
        --demo-data) demo_data=true ;;
        --help|-h)
            echo "Usage: bash scripts/start.sh [--demo-data]"
            echo "Start PostgreSQL and Redis, preserving existing data."
            echo "--demo-data loads 1000 generated rows per table only when all tables are empty."
            exit 0
            ;;
        *) echo "Unknown option: $argument. Use --help." >&2; exit 2 ;;
    esac
done

init_compose
compose up -d postgres redis
wait_for_services
verify_database_schema
if "$demo_data"; then
    load_demo_data_if_empty
fi
echo "PostgreSQL and Redis are ready. Existing database data has been preserved."
