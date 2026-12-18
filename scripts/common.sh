#!/usr/bin/env bash
set -euo pipefail

PROJECT_ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
DATABASE_NAME="dentobase_test"
POSTGRES_USER="postgres"
cd "$PROJECT_ROOT"

init_compose() {
    if ! command -v docker >/dev/null 2>&1; then
        echo "Docker is required. Install Docker Engine or enable Docker Desktop integration with WSL." >&2
        return 1
    fi
    if docker compose version >/dev/null 2>&1; then
        COMPOSE_CMD=(docker compose)
    elif command -v docker-compose >/dev/null 2>&1; then
        COMPOSE_CMD=(docker-compose)
    else
        echo "Docker Compose is required (docker compose or docker-compose)." >&2
        return 1
    fi
}

compose() {
    "${COMPOSE_CMD[@]}" --project-directory "$PROJECT_ROOT" -f "$PROJECT_ROOT/docker-compose.yml" "$@"
}

psql_database() {
    local database="$1"
    shift
    compose exec -T postgres psql -X --set=ON_ERROR_STOP=on \
        --username "$POSTGRES_USER" --dbname "$database" "$@"
}

wait_for_services() {
    local attempt
    # The image's temporary initialization server has no TCP listener. Waiting
    # on TCP also waits until all /docker-entrypoint-initdb.d files have run.
    for attempt in {1..60}; do
        if compose exec -T postgres pg_isready -h 127.0.0.1 -U "$POSTGRES_USER" \
            -d "$DATABASE_NAME" >/dev/null 2>&1; then
            break
        fi
        if (( attempt == 60 )); then
            echo "PostgreSQL did not become ready. Inspect: docker compose logs postgres" >&2
            return 1
        fi
        sleep 1
    done
    for attempt in {1..60}; do
        if [[ "$(compose exec -T redis redis-cli ping 2>/dev/null || true)" == "PONG" ]]; then
            return 0
        fi
        sleep 1
    done
    echo "Redis did not become ready. Inspect: docker compose logs redis" >&2
    return 1
}

verify_database_schema() {
    local initialized
    initialized="$(psql_database "$DATABASE_NAME" -Atc "
        SELECT
            (SELECT COUNT(*) FROM information_schema.tables
             WHERE table_schema = 'public' AND table_name IN (
                 'patients', 'clinics', 'doctors', 'doctor_clinics', 'technicians',
                 'equipment', 'image_types', 'medical_records', 'images', 'diagnoses'
             )) = 10
            AND to_regprocedure('public.get_patient_images(uuid)') IS NOT NULL
            AND EXISTS (SELECT FROM pg_trigger WHERE tgname = 'trg_update_medical_record_updated_at')
            AND (SELECT COUNT(*) FROM pg_roles WHERE rolname IN (
                'dentobase_admin_user', 'dentobase_doctor_user', 'dentobase_technician_user'
            )) = 3;")"
    if [[ "$initialized" != "t" ]]; then
        echo "The existing database is incomplete. Inspect Docker logs; start.sh will not overwrite it." >&2
        return 1
    fi
}

load_demo_data_if_empty() {
    local row_count
    row_count="$(psql_database "$DATABASE_NAME" -Atc "
        SELECT (SELECT COUNT(*) FROM patients) + (SELECT COUNT(*) FROM clinics)
             + (SELECT COUNT(*) FROM doctors) + (SELECT COUNT(*) FROM doctor_clinics)
             + (SELECT COUNT(*) FROM technicians) + (SELECT COUNT(*) FROM equipment)
             + (SELECT COUNT(*) FROM image_types) + (SELECT COUNT(*) FROM medical_records)
             + (SELECT COUNT(*) FROM images) + (SELECT COUNT(*) FROM diagnoses);")"
    if [[ "$row_count" != "0" ]]; then
        echo "Demo data skipped: the database already contains data."
        return 0
    fi
    if ! command -v python3 >/dev/null 2>&1; then
        echo "Python 3 is required to generate demo data." >&2
        return 1
    fi
    python3 "$PROJECT_ROOT/scripts/generate_seed.py"
    psql_database "$DATABASE_NAME" --file=- < "$PROJECT_ROOT/database/seed.sql"
}
