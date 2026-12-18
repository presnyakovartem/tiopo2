# Перенос и первый запуск

## Что переносить

Распакуйте `DentoBase-transfer.zip` или скопируйте папку `DentoBase_current`.
Исходники, конфигурация, SQL, тесты и диаграммы включены. Сборки, установленный
Allure, логи, отчёты и сгенерированный `database/seed.sql` исключены:
они создаются на новом ПК.

Архив исходников не содержит Docker volumes с существующей БД. Если нужно
перенести реальные записи и снимки, отдельно сделайте backup PostgreSQL и
восстановите его на новом ПК. `--demo-data` создаёт учебные данные.

## Среда

Поддерживаемый путь сборки — Linux или WSL Ubuntu; проверено на Ubuntu 24.04,
GCC 13 и Qt 6. Нативная Windows-сборка здесь не настроена.

На Windows установите WSL 2 с Ubuntu и Docker Desktop, включите интеграцию
Docker с Ubuntu. Для GUI нужен WSLg/X11/Wayland:
[Docker + WSL](https://docs.docker.com/desktop/features/wsl/),
[GUI в WSL](https://learn.microsoft.com/en-us/windows/wsl/tutorials/gui-apps).
На Linux подходят Docker Engine и Compose. Docker должен быть запущен, а
`docker info` — успешно выполняться от вашего пользователя.

Следующие команды выполняются в терминале Linux/WSL, в папке проекта.
Один раз установите зависимости:

```bash
sudo apt update
sudo apt install build-essential cmake pkg-config python3 \
    libpqxx-dev libpq-dev libsqlite3-dev libspdlog-dev libfmt-dev libhiredis-dev \
    qt6-base-dev libgtest-dev libgmock-dev gcovr
```

Интернет нужен для установки пакетов и первоначальной загрузки Docker images.
После установки зависимостей unit-тесты запускаются без сети и сервисов.
Зависимости GoogleTest/GoogleMock берутся локально; скачивание по умолчанию
отключено в скриптах тестирования и первого запуска.

## Первый запуск

```bash
bash scripts/first_run.sh --demo-data
```

Скрипт проверит инструменты и Docker, соберёт приложение и unit-тесты в новом
`build/`, запустит unit-тесты, поднимет PostgreSQL 15 и Redis 7 и откроет GUI
с конфигурацией администратора. Инициализация новой БД выполняется Docker из
четырёх исходных SQL-файлов; их дубликаты хранить не нужно.

Флаг `--demo-data` добавляет по 1000 записей в каждую из десяти таблиц только
если все таблицы пустые. При существующих данных загрузка пропускается.
Генератор создаёт insert-only SQL в транзакции; он не очищает таблицы.
Без этого флага новая БД остаётся пустой.

Полезные варианты:

```bash
bash scripts/first_run.sh --demo-data --no-launch
bash scripts/first_run.sh --role doctor
bash scripts/first_run.sh --help
```

`--no-launch` готовит проект без открытия окна; Qt всё равно нужен для сборки.
Скрипты работают при вызове из другого каталога и сами переходят к корню проекта.

## Последующие запуски

```bash
bash scripts/launch.sh admin
bash scripts/launch.sh doctor
bash scripts/launch.sh technician
```

Используются уже собранный GUI и файлы `config/*.conf`. Сервисы запускаются
при необходимости, существующая БД сохраняется. Конфигурации содержат учебные
логины/пароли из `database/roles.sql`, адреса `127.0.0.1` и относительные пути логов.
Порты PostgreSQL и Redis — 5432 и 6379 на локальном интерфейсе.

Чтобы остановить сервисы с сохранением данных:

```bash
docker compose stop
```

Полное пересоздание учебной БД — отдельная операция, удаляющая её данные:

```bash
bash scripts/reset.sh --yes
```

Она не нужна для первого или повторного запуска. `--no-demo-data` оставляет
пересозданную БД пустой. Docker volumes автоматически не удаляются.

## Только тесты, покрытие и отчёты

Проверка без GUI и без PostgreSQL/Redis:

```bash
bash tests/scripts/run_tests.sh
bash tests/scripts/run_offline.sh
bash tests/scripts/run_coverage.sh
```

Для этих unit-команд Qt не требуется. Результаты создаются заново в
`test-results/`, покрытие строк/ветвей — в `coverage-unit/`.

Для Allure установите Linux Java и **Allure 2** по
[официальной инструкции](https://allurereport.org/docs/v2/install-for-linux/).
Убедитесь, что `java -version` и `allure --version` работают в том же терминале.
Локальная копия Allure со старого ПК не используется.

```bash
sudo apt install default-jre-headless
bash tests/scripts/run_all.sh
```

Самостоятельный HTML появится в `test-reports/unit/index.html`.
Allure не требуется для сборки приложения или обычного unit-прогона.
Описание классических и лондонских тестов — [tests/README.md](tests/README.md).

## Если запуск не удался

- `docker` не найден в WSL: включите интеграцию Ubuntu в Docker Desktop.
- `docker info` не работает: запустите Docker и проверьте доступ текущего пользователя.
- Порт 5432/6379 занят: освободите его либо согласованно измените Compose и конфиги.
- Не найдены библиотеки C++/Qt/GTest: установите пакеты из раздела зависимостей.
- GUI сообщает об отсутствии display: проверьте WSLg или используйте `--no-launch`.
- Существующая БД неполная: изучите `docker compose logs postgres`; `start.sh`
  останавливается с ошибкой и не заменяет её содержимое.

Сборка хранится локально и не переносится между компьютерами. Чтобы заново
подготовить архив только с исходниками:

```bash
python3 scripts/package_project.py
```

Он будет записан рядом с папкой проекта. Скрипт не включает сборки, отчёты,
логи, локальные инструменты и сгенерированные данные.
