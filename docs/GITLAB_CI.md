# ЛР2 в GitLab CI

Это исторический проект настройки GitLab. В текущей версии `.gitlab-ci.yml`
и `tests/lab2/run_gitlab.py` не созданы; выбранный репозиторий размещён на GitHub.
Актуальная конфигурация: [GitHub Actions](GITHUB_CI.md).
Описанные ниже шаги GitLab не являются выполненной настройкой.

В репозитории подготовлена конфигурация [.gitlab-ci.yml](../.gitlab-ci.yml)
для запуска того же стенда, что используется локально. Тесты выполняются
в Docker: unit → integration дважды → отдельный HTTP E2E-клиент. Результат
успешного обычного прогона — 473 выполнения, Allure, JUnit XML, покрытие
строк/ветвлений, HTTP PCAP и подтверждение восстановления хранилищ.
Сценарии и граница E2E описаны в [tests/LAB2.md](../tests/LAB2.md).

Удалённый запуск считается подтверждённым после проверки pipeline конкретного
GitLab-проекта и скачанных артефактов. Подготовленная YAML-конфигурация и
локальные Docker-прогоны сами по себе этого не подтверждают. Фактически
выполненные проверки записываются в [LAB2_VERIFICATION.md](LAB2_VERIFICATION.md).

## Подготовить GitLab-проект

Создайте пустой проект либо используйте уже выбранный репозиторий. В корне
ветки должны находиться `.gitlab-ci.yml`, `compose.lab2.yml`, `CMakeLists.txt`,
каталоги `src/`, `tests/`, `database/` и остальные исходники проекта.
Архив, созданный `scripts/package_project.py`, включает GitLab-конфигурацию;
сборки и сгенерированные отчёты в него не входят.

Для папки, распакованной из ZIP и не имеющей собственной `.git`, создайте
репозиторий явно в этой папке. Пример для **пустого** удалённого проекта:

```bash
cd "/path/to/DentoBase_current"
git init -b main
git rev-parse --show-toplevel
git add .
git commit -m "Complete Lab 2 with isolated HTTP E2E tests"
git remote add origin "<URL из Clone вашего GitLab-проекта>"
git push -u origin main
```

Вместо текста в угловых скобках подставьте URL, скопированный из **Clone**
вашего проекта. Вывод `--show-toplevel` должен указывать
ровно на `DentoBase_current`: родительский Git-репозиторий может охватывать
личную папку пользователя. Если в удалённом проекте уже есть история,
используйте его clone и перенесите изменения в этот рабочий каталог.

## Подготовить runner

Нужен Linux GitLab Runner с Docker executor и поддержкой Docker-in-Docker
(`docker:dind`). CLI job и DinD service используют закреплённые версии образов
из `.gitlab-ci.yml`. Runner должен принимать job этого проекта: разрешите
нетегированные job либо согласуйте теги runner и job.

Для собственного runner откройте **Settings → CI/CD → Runners → Create project
runner**, выполните показанные GitLab команды регистрации и выберите executor
`docker`; default image можно указать `docker:29.1.3-cli`. Создание и регистрацию описывает
[руководство GitLab](https://docs.gitlab.com/tutorials/create_register_first_runner/).

В `config.toml` администратора runner требуется:

```toml
[[runners]]
  executor = "docker"
  [runners.docker]
    privileged = true
```

Это фрагмент существующей конфигурации; URL, token и остальные настройки
задаются при регистрации runner. `privileged` настраивается на стороне runner,
его нельзя включить обычной переменной проекта. Для DinD это требование
[Docker executor GitLab](https://docs.gitlab.com/runner/executors/docker/#use-docker-in-docker-with-privileged-mode).
Администратор runner должен обеспечить доступ к внешним registries и источникам
пакетов на этапе сборки образов. Сами тесты работают в изолированных сетях стенда.

## Что выполняет job

Job использует `docker:29.1.3-cli`, service `docker:29.1.3-dind` с alias `docker`
и Python 3, установленный через `apk`. Основная команда:

```bash
python3 tests/lab2/run_gitlab.py
```

Helper создаёт run ID `gl-${CI_PIPELINE_ID}-${CI_JOB_ID}` и вызывает существующий
`run.py` с обычной сборкой обоих образов. Один job сохраняет стенд между этапами;
unit, integration и E2E выполняются последовательно внутри него. Тесты ЛР1
сохранены. При ошибке одного этапа последующие не выполняются, в XML записывается
`skipped`, а Allure и cleanup всё равно запускаются.

Соединение Docker CLI с daemon настраивается в YAML:

| Переменная | Значение |
|---|---|
| `DOCKER_HOST` | `tcp://docker:2375` |
| `DOCKER_TLS_CERTDIR` | Пустая строка |
| `HEALTHCHECK_TCP_PORT` у service | `2375` |

Это вариант DinD без TLS внутри изолированного job, описанный в
[официальной инструкции GitLab](https://docs.gitlab.com/ci/docker/docker_in_docker/).
Сокет Docker хоста в job не монтируется.

Перед запуском helper проверяет, что Docker daemon видит `CI_PROJECT_DIR`:
создаёт marker и читает его через read-only bind mount в `ubuntu:24.04`.
GitLab разделяет `/builds` между job и service — см.
[Shared builds directory](https://docs.gitlab.com/ci/services/#shared-builds-directory).
Если собственный runner изменяет mounts/builds_dir и проверка не проходит,
обеспечьте общий checkout по одинаковому абсолютному пути в job и DinD.
Без этого bind mounts SQL и результатов указывали бы на другой файловый каталог.

В `after_script` предусмотрен дополнительный вызов:

```bash
python3 tests/lab2/run_gitlab.py --cleanup-only
```

`--no-build` предназначен только для локальной репетиции с заранее импортированными
образами; GitLab job его не передаёт. История Allure сохраняется в
`test-results/lab2-history/gitlab` через cache с `when: always`; jobs одной ветки
сериализуются `resource_group`, чтобы одновременно не перезаписать историю.
Первый запуск или очищенный cache начинают новую историю; артефакты отдельных
запусков сохраняются независимо от наличия cache.

## Посмотреть настоящий результат

После push откройте **Build → Pipelines** проекта и выберите pipeline своей
ветки. Для повторного ручного запуска используйте **New pipeline**.
Проверьте журнал job: стенд должен развернуться, unit пройти до integration,
а HTTP-клиент запуститься после успешных integration-повторов.

В обычном запуске ожидаются `passed` и нулевые коды тестов, отчёта, cleanup и
удаления стенда. Проверять следует pipeline именно загруженного commit;
успех чужого job или только синтаксическая проверка YAML этого не заменяют.

В job выберите **Download artifacts** и распакуйте архив. В каталоге
`test-results/lab2/gl-<pipeline-id>-<job-id>/` откройте `report.html`. Также сохранены:

- `results/*.xml` — тесты и skipped-результаты;
- `summary.json`, `host-summary.json` — этапы и итоговые коды;
- `coverage/` — HTML и Cobertura с покрытием строк и ветвлений;
- `traffic/capture.pcap`, `traffic/http-replay.json` — HTTP-трафик и запросы/ответы;
- `cleanup.json` — восстановление fingerprint, отсутствие DB-соединений и очищенный Redis.

Настройка `artifacts: when: always` сохраняет файлы и после неуспешного job;
способы скачивания описаны в
[Job artifacts](https://docs.gitlab.com/ci/jobs/job_artifacts/).
Отчёт не может быть создан, если job остановлен до сборки/старта тестового
runner; в этом случае первичный источник причины — журнал сборки и инфраструктуры.
JUnit GitLab импортирует только `results/*.xml` общего отчёта: сырая копия XML
из `client/` не дублирует тесты. Cobertura из `coverage/cobertura.xml` публикуется
как отчёт покрытия. Это дополняет самостоятельный HTML Allure в архиве.

## Что показать на защите

Покажите URL проекта, commit и pipeline, 473 успешных выполнения в Allure,
два integration XML, HTTP-сценарий и PCAP, а также `cleanup.json`.
Второй запуск с сохранённой историей должен показать тренд предыдущего.
Режим намеренного отказа должен дать failed job, skipped следующих этапов
и сгенерированный отчёт; он не является успешным обычным прогоном.
