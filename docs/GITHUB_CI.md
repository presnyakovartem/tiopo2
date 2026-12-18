# ЛР2 в GitHub Actions

Репозиторий: [presnyakovartem/tiopo2](https://github.com/presnyakovartem/tiopo2).
Конфигурация: [.github/workflows/lab2.yml](../.github/workflows/lab2.yml).

Workflow `Lab 2 tests` запускается при push исходников, pull request и вручную через
**Actions → Lab 2 tests → Run workflow**. Он получает исходники и на
`ubuntu-24.04` выполняет ту же команду, что проверена локально:

```bash
python3 tests/lab2/run.py --history-dir test-results/lab2-history/ci
```

Push, изменяющий только Markdown/`docs/`, не пересобирает тестовые образы.
Проверенный удалённый запуск от 18 декабря 2026 года:
[50252060700 — success](https://github.com/presnyakovartem/tiopo2/actions/runs/50252060700),
коммит `5a1bc8347665d9ffe58fc46415926e538e1c55ce`, 473 passed.

Команда собирает Docker-образы приложения и независимого HTTP-клиента,
создаёт PostgreSQL/Redis, запускает unit → integration дважды → HTTP E2E.
Все этапы находятся в одном job, чтобы сохранить один изолированный стенд
до завершения проверок и восстановления данных. При ошибке последующие
тестовые этапы пропускаются; XML, Allure и cleanup формируются до завершения job.

При стандартном запуске ожидаются 388 unit + 42 integration × 2 + 1 HTTP E2E,
всего 473 успешных выполнения. Подробные сценарии: [LAB2.md](../tests/LAB2.md).

В **Actions** откройте нужный запуск и проверьте его commit и итоговый статус.
Внизу страницы скачайте artifact `lab2-<run-id>-<attempt>` и распакуйте ZIP.
В каталоге `test-results/lab2/ci-<run-id>-<attempt>/` либо в корне распакованного
artifact находятся:

- `report.html` — самостоятельный Allure HTML;
- `results/*.xml` — unit, два integration-повтора и E2E;
- `summary.json`, `host-summary.json` — этапы и коды завершения;
- `coverage/` — покрытие строк и ветвлений;
- `traffic/` — HTTP PCAP и запросы/ответы;
- `cleanup.json` — проверка восстановления данных и прав доступа.

История Allure сохраняется через Actions cache отдельно для каждой ветки и
переносится в следующий отчёт. Запуски одной ветки выполняются по очереди,
чтобы не перезаписывать историю одновременно. Сохранение истории, загрузка
artifact и дополнительное удаление стенда выполняются через `always()`.

Для демонстрации отказа в ручном запуске выберите `fail_stage`:
`unit`, `integration` или `e2e`. Это намеренная ошибка оркестратора;
ожидаются failed job, сохранённый отчёт, пропуски следующих этапов и успешный
откат. При обычном запуске оставьте значение по умолчанию.

Фактические результаты проверенного удалённого запуска записываются в
[LAB2_VERIFICATION.md](LAB2_VERIFICATION.md). Локальный прогон сам по себе
не является подтверждением выполнения GitHub Actions.
