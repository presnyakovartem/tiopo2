# DentoBase

[![Lab 2 tests](https://github.com/presnyakovartem/tiopo2/actions/workflows/lab2.yml/badge.svg)](https://github.com/presnyakovartem/tiopo2/actions/workflows/lab2.yml)

[Allure Report в GitHub Pages](https://presnyakovartem.github.io/tiopo2/) ·
[Показ ЛР2 и живой захват в Wireshark](docs/LAB2_DEMO.md)

DentoBase — приложение для хранения и обработки стоматологических снимков челюсти человека.

## Лабораторные работы

Команды выполняются из корня репозитория в Linux / WSL Ubuntu.

| Работа | Запуск | Документация |
|---|---|---|
| ЛР1: unit, покрытие, Allure | `bash tests/scripts/run_all.sh` | [tests/README.md](tests/README.md) |
| ЛР2: Docker-стенд, integration, HTTP E2E | `python3 tests/lab2/run.py` | [tests/LAB2.md](tests/LAB2.md) |
| ЛР3: микробенчмарки двух индексов | `python3 benchmarks/run.py` | [docs/LAB3.md](docs/LAB3.md) |
| ЛР4: HTTP-нагрузка, ресурсы, Grafana | `python3 tests/lab4/run.py --profile full` | [docs/LAB4.md](docs/LAB4.md) |
| ЛР5: BDD, email 2FA, блокировка и смена пароля | `python3 tests/lab5/run.py` | [docs/LAB5.md](docs/LAB5.md) |

[Полный сценарий защиты ЛР4 и ЛР5](docs/LAB4_LAB5_DEFENSE.md).

ЛР3 собирается отдельно от приложения: для запуска нужны Python 3 и Docker,
PostgreSQL, Redis и Qt не требуются. Результаты всех работ сохраняются в
`test-results/`, готовый unit Allure — в `test-reports/unit/`.

ЛР4 использует настоящий HTTP-стенд с PostgreSQL/Redis и генератор k6.
Все графики находятся в Grafana, временные ряды — в Prometheus; ссылка на
дашборд выводится при запуске. Профиль `full` включает три стабильные серии
по 10 минут, для короткой демонстрации есть `--profile defense`.
Живые измерения пишутся в native-файловую систему WSL, а готовые отчёты
после сценария копируются в `test-results/lab4/`.

## Первый запуск на другом ПК

Проект собирается в Linux или WSL Ubuntu. Для Windows используйте WSL 2 с WSLg
и Docker Desktop с включённой интеграцией Ubuntu. Готовые бинарные файлы и локальные
кэши в переносимый архив не входят.

Установите зависимости из [FIRST_RUN.md](FIRST_RUN.md), откройте терминал
Linux/WSL в папке `DentoBase_current` и выполните:

```bash
bash scripts/first_run.sh --demo-data
```

Команда соберёт GUI и unit-тесты, проверит тесты, поднимет PostgreSQL/Redis,
добавит демоданные в пустую БД и откроет приложение. Повторный запуск сохраняет
существующие данные. Для подготовки без открытия окна добавьте `--no-launch`.

Следующий запуск: `bash scripts/launch.sh`.
Подробные инструкции, зависимости, отчёты и перенос данных: [FIRST_RUN.md](FIRST_RUN.md).

Текущая версия проекта содержит:

- PostgreSQL-схему БД;
- роли БД;
- функции и триггеры на стороне БД;
- Redis-кэширование;
- логирование через `spdlog`;
- конфигурирование через `.conf` файлы;
- генерацию 1000 записей в каждой таблице;
- полноценный Qt GUI;
- компонентную сборку через CMake.

Технологический консольный UI удалён. Актуальный пользовательский интерфейс — Qt GUI.

## Структура проекта

```text
DentoBase_current/
├── config/
│   ├── app.conf
│   ├── admin.conf
│   ├── doctor.conf
│   └── technician.conf
├── database/
│   ├── schema.sql
│   ├── functions.sql
│   ├── triggers.sql
│   └── roles.sql
├── scripts/
│   ├── reset.sh
│   ├── first_run.sh
│   ├── launch.sh
│   ├── start.sh
│   ├── generate_seed.py
│   ├── apply_roles.sh
│   └── reset_database.sh
├── src/
│   ├── app/
│   ├── cache/
│   ├── config/
│   ├── domain/
│   ├── gui/
│   ├── logging/
│   ├── repositories/
│   ├── services/
│   └── sql_builders/
├── docker-compose.yml
└── CMakeLists.txt
```

## Зависимости

```bash
sudo apt update
sudo apt install cmake g++ pkg-config \
    libpqxx-dev libpq-dev libsqlite3-dev \
    libspdlog-dev libfmt-dev \
    libhiredis-dev \
    qt6-base-dev
```

## Инфраструктура

PostgreSQL и Redis запускаются через Docker Compose:

```bash
docker-compose up -d postgres redis
```

или, если используется Docker Compose v2:

```bash
docker compose up -d postgres redis
```

## Полная пересборка базы данных

Для полного пересоздания БД, применения схемы, функций, триггеров, генерации тестовых данных и применения ролей используется единый скрипт:

```bash
bash scripts/reset.sh --yes
```

Скрипт выполняет:

1. запуск контейнеров PostgreSQL и Redis;
2. пересоздание базы `dentobase_test`;
3. применение `database/schema.sql`;
4. применение `database/functions.sql`;
5. применение `database/triggers.sql`;
6. генерацию `database/seed.sql` через `scripts/generate_seed.py`;
7. загрузку 1000 записей в каждую таблицу;
8. применение `database/roles.sql`;
9. проверку готовности схемы БД.

## Сборка

```bash
cmake -S . -B build -DDENTOBASE_BUILD_GUI=ON
cmake --build build
```

После сборки появятся компоненты:

```text
build/dist/components/libdentobase_config.a
build/dist/components/libdentobase_logging.a
build/dist/components/libdentobase_cache.a
build/dist/components/libdentobase_data_access.a
build/dist/components/libdentobase_business.a
build/dist/components/libdentobase_gui.a
```

Исполняемый файл GUI:

```text
build/dist/dentobase_gui_app
```

## Запуск GUI

Перед запуском убедись, что контейнеры подняты и БД инициализирована:

```bash
bash scripts/start.sh
```

Запуск под ролью администратора:

```bash
bash scripts/launch.sh admin
```

Запуск под ролью врача:

```bash
bash scripts/launch.sh doctor
```

Запуск под ролью лаборанта:

```bash
bash scripts/launch.sh technician
```

## Конфигурирование

Пример `config/admin.conf`:

```ini
db.connection_string=host=127.0.0.1 port=5432 dbname=dentobase_test user=dentobase_admin_user password=admin_password
log.file=logs/admin.log
log.level=debug
redis.enabled=true
redis.host=127.0.0.1
redis.port=6379
redis.ttl_seconds=300
business.max_diagnosis_text_length=2048
```

Параметры:

- `db.connection_string` — строка подключения к PostgreSQL;
- `log.file` — путь к файлу логов;
- `log.level` — `debug` или `release`;
- `redis.enabled` — включение Redis-кэширования;
- `redis.host` — адрес Redis;
- `redis.port` — порт Redis;
- `redis.ttl_seconds` — время жизни записи кэша;
- `business.max_diagnosis_text_length` — максимальная длина текста заключения.

## Логирование

Логирование реализовано через библиотеку `spdlog`.

Поддерживаются режимы:

- `debug` — пишутся все сообщения, включая `DEBUG`;
- `release` — пишутся сообщения `INFO`, `WARNING`, `ERROR`, но не `DEBUG`.

Файл логов задаётся в конфиге через `log.file`.

## Redis-кэширование

В проекте реализован компонент `dentobase_cache`, использующий Redis через `hiredis`.

Кэшируется поиск пациента:

```text
patient:<uuid>
```

При первом поиске пациента в логах появляется `Redis cache miss`, после загрузки из PostgreSQL пациент записывается в Redis. При повторном поиске появляется `Redis cache hit`.

## Роли БД

Реализованы роли:

| Роль | Пользователь | Назначение |
|---|---|---|
| `dentobase_admin` | `dentobase_admin_user` | полный доступ |
| `dentobase_doctor` | `dentobase_doctor_user` | просмотр медицинских данных и создание заключений |
| `dentobase_technician` | `dentobase_technician_user` | создание пациентов, медкарт и снимков |

Роли применяются скриптом `scripts/reset.sh` или отдельно:

```bash
bash scripts/apply_roles.sh
```

## Генерация данных

Генератор:

```bash
python3 scripts/generate_seed.py
```

Создаёт файл:

```text
database/seed.sql
```

В каждую таблицу загружается не менее 1000 записей:

- `patients`;
- `clinics`;
- `doctors`;
- `doctor_clinics`;
- `technicians`;
- `equipment`;
- `image_types`;
- `medical_records`;
- `images`;
- `diagnoses`.

## GUI

GUI реализован на Qt 6 как отдельный компонент `dentobase_gui`.

GUI работает через тот же прикладной интерфейс `IApplicationService`, что и остальные компоненты приложения. Бизнес-логика и доступ к данным не дублируются в интерфейсе.

Поддерживаемые сценарии в GUI:

- создание и поиск пациента;
- создание и поиск медицинской карты;
- создание клиники;
- создание и поиск врача;
- создание лаборанта;
- создание оборудования;
- создание типа снимка;
- загрузка и поиск снимка;
- создание и поиск заключения;
- просмотр справочников.

## Тестирование

Классические unit-тесты с хранилищами в памяти, лондонские тесты с GoogleMock
и интеграционные проверки PostgreSQL разделены. Сборка, unit-прогон и Allure-отчёт:

```bash
bash tests/scripts/run_all.sh
```

Покрытие строк и ветвлений:

```bash
bash tests/scripts/run_coverage.sh
```

Подготовка зависимостей, offline-режим, seed, число процессов и границы проверок:
[tests/README.md](tests/README.md), [tests/LAB1.md](tests/LAB1.md).

Лабораторная работа № 2 — изолированный Docker-стенд, unit → integration → E2E,
Allure с историей, восстановление БД и захват HTTP-трафика. E2E — отдельный
клиент публичного JSON API самостоятельного `dentobase_http_server`; у клиента
нет доступа к C++-компонентам приложения, PostgreSQL или Redis.
Подробные команды и соответствие требованиям:
[tests/LAB2.md](tests/LAB2.md).

```bash
python3 tests/lab2/run.py
```

CI проекта запускается в GitHub Actions:
[workflow](.github/workflows/lab2.yml), [репозиторий](https://github.com/presnyakovartem/tiopo2),
[инструкция и отчёты](docs/GITHUB_CI.md).

