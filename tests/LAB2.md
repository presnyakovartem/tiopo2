# Лабораторная работа № 2 — DentoBase

ЛР2 проверяет C++17-приложение DentoBase на отдельном PostgreSQL/Redis-стенде.
Unit и integration вызывают компоненты напрямую. **E2E — отдельный HTTP-клиент
работающего приложения**, без доступа к его классам, исходникам и хранилищам.
Результаты фактически выполненных проверок и ограничения:
[протокол ЛР2](../docs/LAB2_VERIFICATION.md). В нём также записан проверенный
удалённый запуск GitHub Actions с результатами и артефактами.

## Запуск

Нужны Python 3.10+, Docker с Linux engine и Docker Compose v2.
На Windows рекомендуемый терминал — WSL Ubuntu. C++, PostgreSQL, Redis,
Java, GoogleTest и Allure устанавливаются в Docker-образ, на хосте не нужны.
Из корня локальной копии репозитория:

```bash
docker info
docker compose version
python3 tests/lab2/run.py
```

В PowerShell с доступным Docker Linux engine: `python tests/lab2/run.py`.
Первый запуск скачивает зависимости и собирает **оба** образа: приложение с
инструментами и независимый E2E-клиент. После изменений исходников снова
запускайте обычную команду. `--no-build` требует уже собранную актуальную пару
образов; старый образ с прямыми вызовами C++ для нового E2E не подходит.

```bash
python3 tests/lab2/run.py --run-id defense-2026 --seed 2026 --integration-repeat 2
python3 tests/lab2/run.py --no-build --run-id defense-next --seed 2027
```

`--run-id` — уникальное имя из строчных латинских букв, цифр и дефисов;
существующий каталог результатов не переиспользуется. Без параметра имя
генерируется автоматически. `--integration-repeat` не меньше 2; порядок
GoogleTest случайный, `--seed` сохраняется в результатах. Повторы integration
используют последовательные seed, начиная с указанного.

## Стенд и граница E2E

[compose.lab2.yml](../compose.lab2.yml) содержит пять сервисов:

| Сервис | Назначение и доступ |
|---|---|
| `postgres` | Отдельный PostgreSQL 15, данные в `tmpfs`, только сеть `stand` |
| `redis` | Отдельный Redis 7 без persistence, только сеть `stand` |
| `tests` | Unit, integration, snapshots, cleanup и отчёты; сеть `stand` |
| `app` | Самостоятельный `dentobase_http_server`; сети `stand` и `http-client` |
| `e2e` | HTTP-тест и replay; только сеть `http-client` |

Обе сети `internal: true`, порты на хост не публикуются. `app` — единственный
сервис, присоединённый к обеим сетям. `e2e` не получает PostgreSQL/Redis-адреса
или пароли и не подключён к их сети. Его единственная настройка соединения —
`DENTOBASE_API_URL=http://app:8080`.

E2E-образ содержит скомпилированный клиент и клиентские скрипты; исходники
приложения, конфигурации, SQL и build volume в него не копируются.
Его единственный mount для записи — `client/` каталога артефактов: снимок БД
и результаты других этапов ему недоступны. Target `dentobase_e2e_tests`
связан только с GoogleTest, cpp-httplib и nlohmann/json; он не линкует
DentoBase, libpqxx/libpq или hiredis и не включает заголовки приложения.

HTTP-сервер — дополнительный транспорт к существующему `ApplicationService`:
используются настоящие репозитории, PostgreSQL, бизнес-сервисы и Redis, как в GUI.
Проверки подготовлены в [DentalVisitE2ETest.cpp](e2e/DentalVisitE2ETest.cpp).
Подготовка данных, вызовы и проверки результата в E2E выполняются **только HTTP**.

## Последовательность и тесты

Хостовый [run.py](lab2/run.py) управляет контейнерами и вызывает
[run_pipeline.py](lab2/run_pipeline.py):

1. Собрать образы, создать отдельный PostgreSQL/Redis, выполнить `--prepare`.
2. Запустить `--stage unit`: все 388 unit-тестов ЛР1.
3. Запустить `--stage integration`: 42 теста минимум дважды, с восстановлением между попытками.
4. Поднять самостоятельный `app`, дождаться `GET /health`, запустить контейнер `e2e`.
5. В клиентском контейнере выполнить GoogleTest-сценарий, затем HTTP replay с tcpdump.
6. Остановить `app`, импортировать результат через `--record-e2e` и восстановить хранилища.
7. Выполнить `--finish`: покрытие, skipped-результаты и Allure; затем `--cleanup-only` и `down`.

Порядок строго `unit → integration → e2e`. При ошибке следующие тестовые этапы
не запускаются, отчёт формируется. Обычный прогон включает **473 выполнения**:
388 unit + 42 integration × 2 + 1 E2E, без учёта вспомогательных проверок pipeline.
Все binaries собираются из текущих исходников, локальные `build/` не используются.

В integration сохранены 28 проверок пяти репозиториев и добавлены 14 сценариев
бизнес-логики/кэша. Они проверяют сохранение данных и FK/UNIQUE, rollback врача
при неизвестной клинике, запрет удаления используемой клиники, BYTEA-снимки,
создание заключения для активной медкарты, ошибки отсутствующих/некорректных
данных, production-триггер `updated_at`, реальные Redis GET/SETEX/DEL и TTL,
восстановление повреждённого/холодного кэша. Прежний прямой сценарий визита
перенесён в [ApplicationDentalVisitIT.cpp](integration/ApplicationDentalVisitIT.cpp):
это integration, а не E2E. Новые `*IT.cpp` содержат по одному сценарию с fixtures
и последовательными секциями Arrange/Act/Assert.

## Публичный HTTP-сценарий

Сценарий создаёт клинику, врача, лаборанта, оборудование и тип снимка;
регистрирует пациента и активную медкарту; загружает и считывает бинарный снимок;
создаёт заключение и проверяет его текст и ссылки на врача, снимок и медкарту.
GET-запросы подтверждают созданные данные. В том же сценарии проверяются
409 для повторного заключения, 404 для отсутствующего пациента и 400 для
невалидного JSON/пустого имени. После ошибок ранее созданные данные читаются снова.

Основные маршруты (POST возвращает 201, GET — 200):

| Маршрут POST | Пример JSON |
|---|---|
| `/api/clinics` | `{"address":"Demo clinic"}` |
| `/api/doctors` | `{"specialty":"THERAPIST","clinicIds":["<clinic-id>"]}` |
| `/api/technicians` | `{"fullName":"Technician","clinicId":"<clinic-id>"}` |
| `/api/equipment` | `{"model":"X-Ray","clinicId":"<clinic-id>"}` |
| `/api/image-types` | `{"name":"Panoramic"}` |
| `/api/patients` | `{"fullName":"Patient","birthDate":"1990-05-17"}` |
| `/api/medical-records` | `{"patientId":"<patient-id>","notes":"Examination"}` |
| `/api/images` | `{"imageHex":"0001ff275cab","patientId":"...","techId":"...","equipId":"...","typeId":"..."}` |
| `/api/diagnoses` | `{"text":"Diagnosis","imageId":"<image-id>","doctorId":"<doctor-id>"}` |

Ответы содержат созданный `id`; `GET /api/<collection>/<id>` возвращает объект.
`GET /health` возвращает `{"status":"ok"}`. Ошибки имеют JSON-формат
`{"error":{"code":"invalid_request|not_found|conflict|internal_error","message":"..."}}`
и HTTP-статусы 400/404/409/500 соответственно. SQL и параметры соединения клиенту
не возвращаются. Полный контракт реализован в [HttpApi.cpp](../src/http/HttpApi.cpp).

## Воспроизведение запросов и захват трафика

[replay_http.py](lab2/replay_http.py) — самостоятельный клиент Python stdlib
`urllib`, который повторяет HTTP-действия E2E, проверяет ответы и сохраняет
каждый request/response. Он не импортирует приложение и не выполняет SQL.
Прежний `replay.sql` удалён. [replay_traffic.sh](lab2/replay_traffic.sh) запускает
tcpdump до клиента и фильтрует **HTTP-порт приложения 8080**. Используются
буфер 32 MiB, ограниченное ожидание старта/завершения и ожидание записи
финального `GET /health?trace=LAB2_HTTP_REPLAY_OK_<token>` и его ответа в PCAP.
Проверка требует корректный PCAP, запрос создания пациента, уникальные маркеры
сценария и ноль пакетов, потерянных ядром. Контейнеру `e2e` добавлен `NET_RAW`.

В `traffic/` каталога запуска: `capture.pcap`, `packets.log`, `capture.log`,
`decode.log`, `replay.log`, **`http-replay.json`** с полными HTTP-запросами/ответами
и `summary.json` с количеством пакетов. Сырые файлы клиента также сохраняются
в `client/`; журнал C++-теста — `client/e2e-http.jsonl`.
В Wireshark откройте `capture.pcap`, фильтр `http` или `tcp.port == 8080`,
затем **Follow → TCP Stream**. Форматы записи/чтения описаны в
[официальном руководстве tcpdump](https://raw.githubusercontent.com/the-tcpdump-group/tcpdump/master/tcpdump.1.in).

Для защиты с **живым захватом в окне Wireshark**, а не открытием готового PCAP,
используйте [LAB2_DEMO.md](../docs/LAB2_DEMO.md). На Windows helper
`py tests/lab2/wireshark_live.py --duration 180` передаёт поток от Wireshark dumpcap
в WSL в Windows Wireshark по именованному каналу. После начала захвата запустите
полный прогон во втором терминале WSL. Автоматический tcpdump-захват replay
сохраняется независимо от этой демонстрации.

## Подготовка, откат и независимость запусков

Новый PostgreSQL последовательно загружает production `schema.sql`,
`functions.sql`, `triggers.sql`, `roles.sql`, затем [init_database.sh](lab2/init_database.sh)
и [seed.sql](lab2/seed.sql). Seed создаёт marker запуска и непустую контрольную
таблицу: восстановление обязано сохранить её строку. Инфраструктура сохраняет
`pg_dump` и SHA-256 содержимого public-таблиц до выполнения тестов.

Fixtures и средства отката проверяют имя БД `dentobase_lab2`, единственную строку
`lab2_safety_marker` с текущим `DENTOBASE_RUN_ID` и Redis-ключ `lab2:safety:run_id`.
Обычный `docker-compose.yml` приложения и его volumes не используются.
После каждой попытки integration и после **остановки HTTP-сервера** инфраструктура
завершает оставшиеся DB-соединения, восстанавливает снимок в транзакции,
очищает отдельный Redis и возвращает marker. Проверяются одинаковый fingerprint,
ноль посторонних DB-соединений и один marker-ключ Redis. Результаты — `cleanup.json`.

Доступ инфраструктуры к БД для подготовки/отката не является частью E2E-клиента:
его assertions проверяют только публичные HTTP-ответы. `tests` и `app` разделяют
отдельный build volume, чтобы счётчики покрытия от процесса приложения сохранились
после завершения; клиент этот volume не видит.

При SIGINT/SIGTERM выполняются остановка процессов, rollback и отчёт.
Дополнительный cleanup вызывается хостом в `finally`; ресурсы стенда удаляются.
При SIGKILL/потере Docker daemon исполнение `finally` невозможно: следующий запуск
получает новый disposable-инстанс, старый подлежит удалению средствами Docker.
Брокера сообщений и пользовательских сессий аутентификации в проекте нет;
Redis — кэш пациентов. DB-соединения закрываются, кэш очищается, контейнеры завершаются.

Для параллельной проверки выполните одновременно в двух терминалах команды с
разными `--run-id`, например `developer-a` и `developer-b`, используя `--no-build`.
У них отдельные Compose projects, сети, хранилища, build volumes и результаты;
фиксированных host-портов нет. Механизм изоляции — штатный
[Compose project name](https://docs.docker.com/compose/how-tos/project-name/),
внешняя сеть отключена через [internal](https://docs.docker.com/reference/compose-file/networks/#internal).

## Отчёты, offline и демонстрация отказа

Результаты: `test-results/lab2/<run-id>/`. Открывайте `report.html`
или `allure-single/index.html` как самостоятельный HTML; `allure-report/`
содержит обычный Allure с трендами. `results/*.xml` — исходные JUnit,
`summary.json` — этапы/seed/процессы, `baseline.*` и `cleanup*.json` — откат,
`coverage/` — HTML, Cobertura XML и JSON с покрытием строк **и ветвлений**.
`logs/` содержит логи, `app/http.log` — журнал HTTP-приложения.

Незапущенные тесты перечисляются через GoogleTest и записываются как `skipped`;
сбой executable/инфраструктуры отражается отдельной ошибкой этапа.
Allure генерируется после успешного или аварийного прогона. Ошибка генерации
отчёта или cleanup даёт ненулевой код, краткая HTML/JSON-сводка сохраняется.

```bash
python3 tests/lab2/run.py --no-build --run-id failed-integration --fail-stage integration
python3 tests/lab2/run.py --no-build --run-id offline-demo --offline-unit
```

Первая команда намеренно вызывает ошибку pipeline: ожидаются ненулевой код,
skipped E2E, отчёт и подтверждение отката. Также доступны `--fail-stage unit|e2e`.
Вторая запускает unit executable с Docker `--network none` и сохраняет XML;
она не заменяет полный прогон ЛР2. Зависимости заранее установлены в образе.

История Allure сохраняется в `test-results/lab2-history/<username>/`.
Для отдельной серии укажите одинаковый `--history-dir test-results/defense-history`
в двух запусках с разными ID. Второй отчёт содержит историю первого;
обновление защищено файловой блокировкой. Используется перенос Allure `history`,
описанный в [History and retries](https://allurereport.org/docs/history-and-retries/).

[GitHub Actions workflow](../.github/workflows/lab2.yml) выполняет checkout,
Docker-сборку и ту же команду, сохраняет историю и артефакты через `always()`.
Исходники должны находиться в GitHub-репозитории с включённым Actions.
Способ скачивания отчётов описан в
[GitHub Actions artifacts](https://docs.github.com/en/actions/tutorials/store-and-share-data).

CI выбранного репозитория выполняется в GitHub Actions:
[presnyakovartem/tiopo2](https://github.com/presnyakovartem/tiopo2).
Порядок запуска и получение артефактов — [GITHUB_CI.md](../docs/GITHUB_CI.md).
Отчёт Allure последнего опубликованного запуска `main` доступен в
[GitHub Pages](https://presnyakovartem.github.io/tiopo2/).

Каждый GoogleTest executable выполняет весь свой набор одним процессом:
при двух integration-повторах их четыре. HTTP-сервер работает отдельным процессом;
Python, компилятор, psql/Redis-клиенты инфраструктуры, tcpdump и Allure — вспомогательные.
Регистрации `add_test` в [CMakeLists.txt](CMakeLists.txt) и `ctest -j` определяют
число параллельных test-процессов; процесса на каждый TEST_F здесь нет.

## Соответствие требованиям ЛР2

| № | Выполнение |
|---|---|
| 1 | Docker test runner, исходники из CI checkout, зависимости в образе, приложение/БД/клиент в контейнерах |
| 2 | Реальные PostgreSQL/Redis в integration и за HTTP-сервером E2E |
| 3 | Отдельные инстансы для каждого Compose project |
| 4 | Последовательные production SQL + seed, исходный snapshot и restore |
| 5 | Строго unit → integration → e2e |
| 6 | Проверки выполняются на развёрнутом `compose.lab2.yml` |
| 7 | Неприменимо: приложение desktop, не мобильное |
| 8 | Fail-fast, skipped XML незапущенных тестов, отчёт при ошибке |
| 9 | История и тренды Allure локально и в CI |
| 10 | Restore после ошибки integration/E2E, проверка fingerprint и состояния хранилищ |
| 11 | Неприменимо: service bus/очередей нет |
| 12 | Пользовательских сессий нет; DB-соединения завершаются, кэш очищается |
| 13 | E2E без GUI: отдельный клиент общается с приложением только через HTTP |
| 14 | Минимум два integration-прогона с восстановлением между ними |
| 15 | Отдельные сети/инстансы/volumes/артефакты каждого запуска |
| 16 | Нулевой код всех обычных этапов, cleanup и отчёта обязателен; результаты — в протоколе |
| 17 | Новые `*IT.cpp`: один файл — один сценарий; fixtures и секции Arrange/Act/Assert |
