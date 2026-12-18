# Протокол проверки ЛР2

## GitHub Pages и живой захват Wireshark — 18 декабря 2026

Публичный Allure: **https://presnyakovartem.github.io/tiopo2/**.
Проверен удалённый [запуск 50256045361](https://github.com/presnyakovartem/tiopo2/actions/runs/50256045361)
коммита `9555fbc336518b14941d38d4c866b446861b9e6b`: job `tests` и отдельный
**Publish Allure report** завершились успешно. Сайт публикуется официальными
Pages actions из полного `allure-report`, включая историю.
HTML, JS, `widgets/summary.json`, executor текущего CI и история трёх прогонов
прочитаны с публичного URL, все ответы HTTP 200. Результат: 473 passed,
0 failed/broken/skipped. Машинная проверка: [verification.json](../test-results/github-pages/verification.json).

Добавлен [wireshark_live.py](../tests/lab2/wireshark_live.py): Windows Wireshark
получает поток пакетов Wireshark dumpcap из WSL через локальный named pipe.
Демонстрация начинается до запуска тестов и показывает HTTP самого C++ E2E,
затем отдельного replay; PCAPNG сохраняется в `test-results/wireshark/`.
Порядок запуска: [LAB2_DEMO.md](LAB2_DEMO.md).

Транспорт проверен без открытия GUI через Windows TShark 4.6.9 одновременно с
полным прогоном `wireshark-live-20261218`: 473 passed, все коды отчёта, cleanup и
teardown равны 0. Захвачены, получены Windows и декодированы **1352 пакета**,
**191536 байт**, **0 потерь**. В HTTP есть отдельные имена пациента C++ E2E и
replay, 28 GET / 24 POST, ответы 200/201/400/404/409 и финальный replay-маркер.
Проверены ограничение длительности, прерывание и отсутствие оставшихся dumpcap.
Визуальный запуск GUI в автоматической проверке не выполнялся.
[Проверка захвата](../test-results/wireshark/verification-20261218.json).

## GitHub Actions — 18 декабря 2026

Исходники и CI загружены в
[presnyakovartem/tiopo2](https://github.com/presnyakovartem/tiopo2).
Проверен настоящий удалённый workflow на GitHub-hosted `ubuntu-24.04`:
[запуск 50252060700 — success](https://github.com/presnyakovartem/tiopo2/actions/runs/50252060700).
Проверенный коммит: `5a1bc8347665d9ffe58fc46415926e538e1c55ce`.

Скачан и независимо проверен artifact `lab2-50252060700-1`, ID `17207330118`:

| Проверка | Результат |
|---|---|
| Unit | 388 / 388 |
| Integration | 42 / 42, два прогона |
| Независимый HTTP E2E | 1 / 1 |
| Allure и все JUnit XML | 473 passed, 0 failed, 0 skipped |
| HTTP replay | 26 запросов, 336 пакетов, 0 потерь |
| Покрытие строк / ветвей | 95,2% / 50,1% |
| Восстановление данных и прав | Все пять проверок успешны |
| Остаточные DB-соединения / Redis | 0 соединений, только marker-ключ |
| Cleanup, удаление стенда, cache и artifact upload | Успешны |
| Allure executor | GitHub Actions, ссылка на реальный запуск, buildOrder 1 |

Локальная копия загруженного отчёта:
[Allure](../test-results/github-actions/50252060700/report.html),
[проверка артефакта](../test-results/github-actions/50252060700/verification.json).
Отчёт, XML, покрытие, HTTP-захват и JSON-подтверждения также доступны в разделе
**Artifacts** страницы запуска. Получение отчётов: [GITHUB_CI.md](GITHUB_CI.md).

## HTTP E2E как чёрный ящик — 20 ноября 2026

По уточнённому требованию преподавателя E2E переделан: отдельный контейнер
клиента обращается к отдельному процессу приложения только по HTTP. Клиент не
линкуется с DentoBase/PostgreSQL/Redis и не получает конфигурацию хранилищ.
Прежний сценарий через `ApplicationService` перенесён в интеграционный набор.

Успешный полный Docker-прогон: `lab2-http-final-20261120`, host exit **0**.
Приложение запускается как `dentobase_http_server`, а E2E — как самостоятельный
клиент в другом контейнере. Все подготовка данных и проверки E2E выполнены через
публичные `POST`/`GET`; SQL и Redis доступны только интеграционным тестам и
инфраструктуре подготовки/восстановления после остановки приложения.

| Проверка | Результат |
|---|---|
| Unit, seed 2026 | 388 / 388 |
| Integration, seeds 2026 и 2027 | 42 / 42 в каждом прогоне |
| HTTP E2E | 1 / 1, включая публичные ответы 201/200/400/404/409 |
| Allure | 473 passed, 0 failed, 0 skipped |
| Независимый HTTP replay | 26 запросов, `LAB2_HTTP_REPLAY_OK` |
| HTTP PCAP | 336 пакетов, 0 потерь ядром |
| Покрытие backend с новым HTTP-кодом | Строки 1299 / 1365 = 95,2%; ветви 1978 / 3946 = 50,1% |
| Завершение HTTP-приложения | Нормальный SIGTERM; в журнале `HTTP application stopped` |
| Запись результата / отчёт / очистка / удаление стенда | Все коды завершения 0 |
| Offline на итоговом образе, seed 777 | 388 / 388; `--network none`, host exit 0 |

Покрытие измерено за полный прогон и включает добавленный HTTP-адаптер;
оно не сопоставимо напрямую с прежним процентом по меньшей области исходников.

Автоматическая проверка границы чёрного ящика прошла:
[http-blackbox-audit.json](../test-results/lab2/http-blackbox-audit.json).
Проверены отдельная клиентская сеть, отсутствие настроек PostgreSQL/Redis,
исходников/конфигурации/SQL приложения и доступа к снимку БД. `ldd` и `nm`
подтверждают отсутствие линковки E2E с библиотеками и компонентами DentoBase,
PostgreSQL и Redis. Клиентский образ содержит только клиентский executable
и три скрипта запуска/replay поверх общих установленных зависимостей.

Актуальные артефакты:

- [Allure HTML](../test-results/lab2/lab2-http-final-20261120/report.html).
- [Статусы и граница E2E](../test-results/lab2/lab2-http-final-20261120/summary.json).
- [Исходный HTTP E2E XML](../test-results/lab2/lab2-http-final-20261120/results/e2e.xml).
- [Запросы и ответы E2E](../test-results/lab2/lab2-http-final-20261120/client/e2e-http.jsonl).
- [Независимый HTTP replay](../test-results/lab2/lab2-http-final-20261120/traffic/http-replay.json).
- [PCAP HTTP](../test-results/lab2/lab2-http-final-20261120/traffic/capture.pcap).
- [Восстановление данных и прав](../test-results/lab2/lab2-http-final-20261120/cleanup.json).

Нативная проверка на отдельных PostgreSQL/Redis также успешна: дополнительно
проверены некорректные UUID, календарная дата, неизвестное JSON-поле и три
некорректных бинарных значения.

Два одновременных запуска `lab2-http-parallel-a-20261120` и
`lab2-http-parallel-b-20261120` прошли с 473 успешными выполнениями каждый.
Их интервалы реально пересекались на 53,36 секунды; использована одна и та же
неизменяемая пара образов приложения и клиента, отдельные хранилища/сети/тома.
Каждый HTTP replay: 26 запросов, 336 пакетов, ноль потерь. Все этапы регистрации
результатов, отчётности, cleanup и teardown завершились кодом 0. Проверено
нормальное завершение HTTP-процесса и удаление ресурсов стендов.
[Доказательство параллельности](../test-results/lab2/http-parallel-validation.json).

Все три контрольных отказа новой версии проверены на итоговой паре образов:

| Намеренный отказ | Passed | Искусственная failure | Skipped |
|---|---:|---:|---:|
| unit | 388 | 1 | 85 |
| integration | 472 | 1 | 1 |
| e2e | 473 | 1 | 0 |

В каждом случае host exit 1 ожидаем, а запись отчёта, внешний cleanup и teardown
успешны. Для integration/E2E подтверждён реальный откат изменённой контрольной
строки и дополнительного ключа Redis: fingerprint данных/прав вернулся к
исходному, соединений 0, ключей Redis 1. Исходный XML отдельного HTTP-клиента
сохранён; результат E2E и HTTP replay импортированы в общий Allure.
[Сводка отказов HTTP-версии](../test-results/lab2/http-failure-validation.json).
[Проверка отчётов, покрытия и ресурсов](../test-results/lab2/http-artifact-verification.json).

## Историческая проверка версии от 19 ноября 2026

Ниже сохранены результаты прежнего внутрипроцессного сценария. Они относятся
к старой версии и не подтверждают новое требование HTTP black-box E2E.

Проверяется локальная копия DentoBase в WSL Ubuntu. Удалённый GitHub Actions
здесь не запускался: workflow подготовлен для собственного репозитория студента.

### Проверки исходников и компонентов

| Проверка | Фактический результат |
|---|---|
| Чистая CMake-сборка integration и E2E в WSL | Успешна: GCC 11.4, libpqxx 6.4 |
| Unit после изменений, seed 2026 | 388 тестов в 35 suites, все прошли |
| Docker unit, `--network none`, seed 777 | 388 тестов прошли на итоговом образе; PostgreSQL/Redis не запускались |
| Настоящий PostgreSQL 15 + Redis 7 в отдельных временных контейнерах | 41 integration-тест прошёл с seed 2026 и повторно с seed 2027 |
| Демонстрационный E2E через ApplicationService | 1 тест прошёл; реальные PostgreSQL/Redis, без GUI и mock |
| Очистка C++ fixtures | После тестов производственные таблицы пустые, Redis содержит только marker; временные контейнеры удалены |
| Python, shell и YAML | Синтаксис корректен; новые shell-скрипты прошли shellcheck; проверены LF, условия CI, отсутствие опубликованных портов |
| Архивирование исходников | В перечне есть Dockerfile, compose, workflow и все файлы ЛР2; результаты и сборки исключены |

XML и логи компонентного прогона: `test-results/lab2-smoke/`.
Сборка для этой проверки: `build-lab2-wsl/`.

Отдельно проверена оркестрация: остановка после ошибки, skipped для заблокированных
тестов, повреждённый XML, SIGTERM. На отдельном временном PostgreSQL/Redis
проверены восстановление непустого снимка, закрытие двух оставленных соединений,
очистка кэша и внешний `--cleanup-only`. Allure 2 с реальными XML подтвердил
failed/skipped и историю двух запусков. Это проверки отдельных механизмов;
результаты полного контейнерного запуска приведены ниже.

### Полный Docker-прогон

Успешный запуск: `lab2-final-pass-20261119`, код завершения **0**.
Docker 29.1.3, Compose 2.40.3; внутри образа Ubuntu 24.04, GCC 13.3,
libpqxx 7.8.1, libpq/клиенты PostgreSQL 16.15. Серверы — PostgreSQL
15.15-bookworm и Redis 7.4.7-alpine. GUI не собирался и не запускался.

Зафиксированный образ:
`sha256:3ce6661310d297535622cb399b1d64496e22ead3f365f887931ebea3ea00ca64`.

| Проверка | Результат |
|---|---|
| Unit, seed 2026 | 388 / 388 |
| Integration, seed 2026 | 41 / 41 |
| Повтор integration, seed 2027 | 41 / 41 |
| E2E | 1 / 1 |
| Итого в Allure | 471 passed, 0 failed, 0 skipped |
| SQL replay через psql | `LAB2_REPLAY_OK` |
| Сетевой захват | 57 пакетов, PCAP 11 744 байта, 0 потерь ядром |
| Покрытие строк backend | 1016 / 1042 = 97,5% |
| Покрытие ветвей backend | 1252 / 2101 = 59,6% |
| Восстановление после этапов и внешний cleanup | Все проверки прошли; данные и права совпадают со снимком |
| Оставшиеся соединения / Redis | 0 соединений, 1 safety marker |
| Завершение стенда | Контейнеры и сеть удалены, teardown exit 0 |

Покрытие относится ко всему прогону unit + integration + E2E, а не только unit.
GUI исключён; внешние адаптеры включены. Компилятор учитывает дополнительные
ветви, в том числе пути исключений, поэтому покрытие ветвей ниже покрытия строк.

Артефакты успешного прогона:

- [Самостоятельный Allure HTML](../test-results/lab2/lab2-final-pass-20261119/report.html).
- [Статусы этапов, время, PID и команды](../test-results/lab2/lab2-final-pass-20261119/summary.json).
- [Проверки отката и прав](../test-results/lab2/lab2-final-pass-20261119/cleanup.json).
- [Внешнее аварийное восстановление](../test-results/lab2/lab2-final-pass-20261119/cleanup-only.json).
- [PCAP](../test-results/lab2/lab2-final-pass-20261119/traffic/capture.pcap),
  [SQL и ответы](../test-results/lab2/lab2-final-pass-20261119/traffic/replay.log).
- [Покрытие](../test-results/lab2/lab2-final-pass-20261119/coverage/index.html).

### Изоляция и история

Одновременно выполнены `lab2-parallel-a-20261119` (seed 2026) и
`lab2-parallel-b-20261119` (seed 777). Интервалы выполнения пересекаются примерно
на 63,6 секунды. Каждый прогон: **471 passed**, host exit 0, cleanup 0,
teardown 0. Оба использовали тот же неизменяемый образ, что успешный основной
прогон, но отдельные PostgreSQL, Redis, сети и каталоги результатов.

В каждом прогоне все пять проверок восстановления успешны. Проверено отсутствие
контейнеров, сетей и volumes этих проектов после завершения. В Allure сохранены
истории нескольких запусков; одновременное обновление истории не повредило её.

Доказательства: [пересечение интервалов](../test-results/lab2/parallel-validation.json),
[проверки артефактов и ресурсов](../test-results/lab2/parallel-artifact-verification.json).

Offline-прогон итогового образа — `lab2-final-offline-20261119`: 388 / 388,
seed 777, `--network none`, host exit 0. XML:
[offline-unit.xml](../test-results/lab2/lab2-final-offline-20261119/results/offline-unit.xml).

### Отказы этапов и восстановление

Проверены три команды с `--no-build --fail-stage <этап>` на итоговом образе.
Каждая намеренно вернула host exit **1**, при этом внешний cleanup и teardown
вернули **0**. Ожидаемые бизнес-тесты не изменялись: единственная failure —
явная `InfrastructureFailureDemonstration` оркестратора.

| Этап намеренного отказа | Passed | Искусственная failure | Skipped | Проверок восстановления |
|---|---:|---:|---:|---:|
| unit | 388 | 1 | 83 | 2 |
| integration | 470 | 1 | 1 (E2E) | 4 |
| e2e | 471 | 1 | 0 | 5 |

Для integration/E2E перед отказом реально изменялись контрольная строка БД и
ключ Redis. `pipeline-finally` зафиксировал отличающийся fingerprint и лишний
ключ до восстановления; после него данные и GRANT совпали со снимком,
активных соединений — 0, ключей Redis — 1. Все проверки отката прошли.
Во всех трёх случаях созданы Allure, XML и покрытие; статусы Allure совпали с XML.

Результаты находятся в `test-results/lab2/lab2-failed-{unit,integration,e2e}-20261119/`.
[Сводка проверок отказов](../test-results/lab2/failure-validation.json).

Workflow GitHub Actions подготовлен и проверен по структуре YAML и официальным
параметрам действий; удалённый запуск требует размещения исходников в
GitHub-репозитории студента. В нём вызывается та же проверенная Docker-команда.

Команды воспроизведения и соответствие требованиям:
[tests/LAB2.md](../tests/LAB2.md).
