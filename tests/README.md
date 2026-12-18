# DentoBase — тестирование

Команды ниже выполняются из `DentoBase_current` в Linux или WSL Ubuntu.
Сборка создаётся локально в `build-test/`; переносить её между ПК не нужно.
Файлы `.sh` запускаются через `bash`, без настройки executable bit.

## Классические, лондонские и интеграционные тесты

| Набор | Реальные объекты | Граница хранения | Что проверяется |
|---|---|---|---|
| Classic map, `unit/app/ApplicationServiceClassicTest.cpp`, `unit/services/*ClassicTest.cpp` | ApplicationService, ImageService, DiagnosisService | Stateful fake-репозитории: обычные `std::map` | Результат, исключение и итоговое состояние |
| Classic SQLite, `unit/app/ApplicationServiceSqliteClassicTest.cpp` | ApplicationService, сервисы, PostgreSQL-репозитории и SQL builders | SQLite `:memory:` через фабрику | Прикладные сценарии и состояние БД без внешнего сервера |
| London, `unit/app/ApplicationServiceLondonTest.cpp`, `unit/services/*ServiceTest.cpp` | Только проверяемый бизнес-класс | GoogleMock `StrictMock` сервисов/репозиториев | Существенные вызовы, аргументы, отсутствие записи при ошибке |
| Data access, `unit/repositories/` | PostgreSQL-репозитории и SQL builders | Mock IDbExecutor | Построение/передача SQL, преобразование строк в модели, исключения |
| SQL builders, `unit/sql_builders/` | Генераторы SQL | Внешних зависимостей нет | SQL, экранирование, граничные данные, отклонение некорректных UUID |
| Integration, `integration/` | Репозитории и PostgreSQL | Настоящая отдельная тестовая БД | SQL-диалект, ограничения, связи и сохранение данных |

Классический стиль не требует запускать всё приложение или обращаться к БД.
В наборе с `std::map` прикладные сценарии вызываются через `IApplicationService`, как в GUI.
Вместо PostgreSQL используются работающие хранилища объектов в памяти,
без `EXPECT_CALL` и SQL. В них нет заранее настроенных ответов:
прочитанный объект зависит от реально сохранённого состояния.

Fake — тоже тестовый двойник, но не mock и не stub с заданными ответами.
Такие подмены изолируют только ввод/вывод. Классические тесты SQL builders
вообще обходятся без двойников. Различие проверки состояния и взаимодействий
описано у [Martin Fowler](https://martinfowler.com/articles/mocksArentStubs.html).

Операции справочников и таблиц, которые пока строят SQL прямо в ApplicationService,
проверяются SQLite-набором по состоянию БД и лондонским набором через IDbExecutor.
В классическом наборе с `std::map`
`NoDatabaseExecutor` бросает исключение при попытке выполнить SQL: случайное
возвращение к интеграционным тестам не останется незаметным.

### Фабрика подключений и базовый класс

`src/app/IDbExecutorFactory.h` — общий базовый класс фабрик: `connectionString()`
возвращает параметры подключения, `create()` создаёт `IDbExecutor`.
`PostgresDbExecutorFactory` получает строку подключения (в интеграционных тестах —
из `DENTOBASE_DB_CONN`), открывает PostgreSQL-соединение и создаёт исполнители для него.
`tests/fixtures_db/InMemoryDbExecutorFactory.h` выбирает `:memory:` и каждый раз
создаёт отдельную SQLite-БД с тестовой схемой. Пароли PostgreSQL и настройка
`DENTOBASE_DB_CONN` не влияют на SQLite-фабрику.

`DatabaseTestFixture` выполняет общую подготовку через фабрику. Наследники
`ApplicationServiceSqliteClassicTest` и `PostgresIntegrationTest` переопределяют
`createDbFactory()`, выбирая нужную реализацию. Прикладной сервис и репозитории
получают общий `IDbExecutor`, поэтому им не нужно знать, какая фабрика выбрана.
SQLite-набор перенесён из `integration/ApplicationServiceIClassicTest.cpp`
в обычный запуск тестов; каждый `TEST_F` получает пустую БД.

SQLite-адаптер переводит используемые SQL builders конструкции BYTEA, epoch,
timestamp и приведения типов. Он поддерживает транзакции с откатом при ошибке,
но не воспроизводит весь диалект, функции и триггеры PostgreSQL. Проверка этих
свойств по-прежнему требует интеграционного набора с настоящим PostgreSQL.

В London-наборе ApplicationService даже ImageService/DiagnosisService заменены
моками IImageService/IDiagnosisService. Сами реализации этих сервисов проверяются
в собственных suites с mock-репозиториями. Таким образом London не повторяет
проверку нескольких реальных бизнес-классов одним тестом.

## Зависимости

Для Ubuntu нужны CMake, GCC, Python 3, pkg-config, libpqxx/libpq, SQLite, hiredis,
spdlog/fmt и GoogleTest/GoogleMock. Qt для unit-тестов не требуется:

```bash
sudo apt install cmake g++ pkg-config python3 libpqxx-dev libpq-dev \
    libsqlite3-dev libhiredis-dev libspdlog-dev libfmt-dev libgtest-dev libgmock-dev gcovr
```

Для HTML-отчёта нужны установленный Allure 2 и Java с настроенным PATH/JAVA_HOME.
Установка зависимостей выполняется заранее, до отключения интернета.

## Один запуск, XML и HTML-отчёт

```bash
bash tests/scripts/run_all.sh
```

Скрипт конфигурирует и собирает unit executable, запускает его один раз в случайном
порядке, сохраняет `test-results/unit/gtest.xml`, затем генерирует самостоятельный
`test-reports/unit/index.html`. Браузер и PostgreSQL не запускаются. Allure импортирует
стандартный JUnit XML GoogleTest; расширенные Allure steps/attachments не добавляются.
Код завершения тестов сохраняется даже при генерации отчёта после падения теста.

Для обновления тестов вместе с Allure запускайте `run_all.sh`. Команда
`run_tests.sh` обновляет только XML; после неё HTML можно пересобрать отдельно
через `run_allure.sh`. Основной отчёт — `test-reports/unit/index.html`.
Если в проекте остались прежние каталоги `allure-report/` и `allure-results/`,
при стандартном запуске генератора также обновляются их `index.html` и `gtest.xml`.

Отдельные команды:

```bash
bash tests/scripts/run_tests.sh       # сборка + unit + XML
bash tests/scripts/run_allure.sh      # HTML из уже полученного XML, без повторного прогона
bash tests/scripts/run_offline.sh     # сборка и запуск без загрузки зависимостей
bash tests/scripts/run_coverage.sh    # отдельная инструментированная сборка, строки и ветви
```

Скрипты работают и при вызове из другого каталога. Первый аргумент тестового
скрипта задаёт каталог сборки. `run_allure.sh` принимает каталоги результатов и отчёта,
а `run_coverage.sh` — каталоги сборки и покрытия.

Установите Allure 2 и Linux Java в том же окружении Linux/WSL, где запускаются
скрипты, по [официальной инструкции](https://allurereport.org/docs/v2/install-for-linux/).
Проверьте `java -version` и `allure --version`. Все инструменты устанавливаются
на новом ПК; зависимости от локальной копии Allure со старого компьютера нет.

## Offline, случайный порядок и повторение ошибки

По умолчанию скрипты включают `DENTOBASE_OFFLINE=ON`. CMake использует установленный
GoogleTest/GoogleMock или локальные исходники `/usr/src/googletest`. Можно указать их явно:

```bash
export DENTOBASE_GTEST_SOURCE_DIR=/path/to/googletest
bash tests/scripts/run_offline.sh
```

Если зависимостей нет, offline-конфигурация завершится понятной ошибкой и не будет
скачивать их. Для разрешения первоначального скачивания GoogleTest:
`DENTOBASE_OFFLINE=OFF bash tests/scripts/run_tests.sh`.
Сам unit executable не подключается к PostgreSQL, Redis или интернету,
даже если в окружении задано `DENTOBASE_INTEGRATION=1`.

```bash
DENTOBASE_TEST_SEED=2026 bash tests/scripts/run_tests.sh
./build-test/dist/dentobase_tests --gtest_filter='*ClassicTest.*' --gtest_shuffle
./build-test/dist/dentobase_tests --gtest_filter='*LondonTest*' --gtest_shuffle
```

GoogleTest печатает seed. Значение 0 выбирает его автоматически; конкретное число
воспроизводит порядок в той же версии набора.

## Покрытие

```bash
bash tests/scripts/run_coverage.sh
```

`DENTOBASE_ENABLE_COVERAGE=ON` добавляет `--coverage -O0 -g` к production-библиотекам,
а не только к тестам. Перед прогоном удаляются только счётчики `.gcda` выбранной
сборки внутри проекта. gcovr читает данные этого каталога и формирует:

- `coverage-unit/report.html` — исходники, строки и ветвления;
- `coverage-unit/coverage.xml` — Cobertura XML;
- `coverage-unit/summary.json` — итоговые значения.

В область отчёта входят backend-файлы `src/`, кроме GUI. Внешние адаптеры
PostgresDbExecutor/RedisCache не скрываются: unit-тесты не проверяют их реальное I/O.
Поэтому процент покрытия не равен 100% и не подменяет проверку сценариев.
Готовые отчёты исключены из переносимой версии и создаются этими командами заново.

## Процессы

```bash
ctest --test-dir build-test -N
ctest --test-dir build-test -L unit -V
```

Для unit-набора зарегистрирован один CTest test, запускающий один процесс
`dentobase_tests`. Все `TEST_F`/`TEST_P` выполняются внутри него; fixture создаётся
заново для каждого теста. Дополнительные процессы компилятора/Allure не являются
процессами выполнения unit-тестов. Death tests и fork в наборе не используются.

Распределение определяется регистрациями `add_test` и выбранным способом запуска.
`gtest_discover_tests` мог бы зарегистрировать каждый GoogleTest отдельно, а
`ctest -j` — выполнять регистрации параллельно. Здесь discover/sharding не включены.
Integration executable имеет отдельную регистрацию и не запускается по `-L unit`.

## Лабораторная работа № 2: Docker и CI

```bash
python3 tests/lab2/run.py
```

Команда собирает образы приложения и независимого HTTP-клиента, создаёт отдельные
PostgreSQL/Redis и запускает unit → integration (дважды) → E2E. E2E вызывает
работающий `dentobase_http_server` только через публичный HTTP API; клиент не
связан с C++-бизнес-классами и не имеет сети/параметров доступа к PostgreSQL/Redis.
Прямой сценарий визита находится в `integration/ApplicationDentalVisitIT.cpp`.
Всего: 388 unit, 42 integration и один E2E; при двух integration-повторах —
473 выполнения. HTTP replay сохраняет запросы/ответы и PCAP трафика порта 8080.

Allure с историей и покрытие формируются и после ошибки. База восстанавливается
после попыток integration и после остановки HTTP-приложения; стенд удаляется
после прогона. Существующий `docker-compose.yml` приложения для ЛР2 не используется.
Нужны Python 3.10+ и работающие Docker/Compose v2. После изменения исходников
обновите оба Docker-образа обычной командой перед использованием `--no-build`.

Интеграционные фикстуры теперь требуют БД `dentobase_lab2` и защитные маркеры
текущего прогона: запуск против произвольной БД запрещён. Подробные команды,
сценарии, таблица выполнения требований и ограничения: [LAB2.md](LAB2.md).
Актуальные результаты ЛР2: [LAB2_VERIFICATION.md](../docs/LAB2_VERIFICATION.md).

Подготовка данных и соответствие пунктам лабораторной описаны в [LAB1.md](LAB1.md).
Результаты выполненной проверки и ссылки на артефакты — [VERIFICATION.md](VERIFICATION.md).
