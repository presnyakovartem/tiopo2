# Показ ЛР2: живой Wireshark и Allure в GitHub Pages

## Подготовка до защиты

На этом компьютере Docker daemon работает внутри WSL Ubuntu. Windows Wireshark
установлен в `C:\Program Files\Wireshark`. В WSL доступны `dumpcap` и Docker.
Если на другом компьютере `dumpcap` отсутствует, установите в WSL пакет `tshark`:

```bash
sudo apt update
sudo apt install tshark
```

Из корня проекта в WSL заранее соберите актуальные образы и выполните проверку:

```bash
python3 tests/lab2/run.py
```

Сборка скачивает зависимости; сам стенд и тесты работают в изолированных сетях.
Не используйте `--no-build` после изменения исходников до обычной пересборки.

## Живой захват при преподавателе

Откройте два терминала в корне проекта: **PowerShell** и **WSL Ubuntu**.
Сначала в PowerShell запустите:

```powershell
py tests/lab2/wireshark_live.py --duration 180
```

Команда открывает Windows Wireshark и начинает захват. `dumpcap`, входящий в
Wireshark, получает пакеты на интерфейсах WSL с capture filter `tcp port 8080`.
Поток поступает в окно Wireshark по Windows named pipe, без текстового
PowerShell pipeline. Путь сохраняемого PCAPNG выводится в терминале.
Это новый живой захват: пакеты появляются во время работы приложения.

После начала захвата выполните во втором терминале, WSL:

```bash
python3 tests/lab2/run.py --no-build --seed 2026
```

Стенд запускает unit → integration дважды → самостоятельное HTTP-приложение →
E2E-клиент. Во время HTTP-этапа Wireshark показывает запросы и ответы настоящего
E2E, затем отдельного HTTP replay. Дождитесь окончания прогона и остановите
захват через Ctrl+C в PowerShell или дождитесь указанного ограничения времени.

В Wireshark используйте display filter:

```text
http.request || http.response
```

Чтобы видеть также TCP-пакеты:

```text
tcp.port == 8080
```

Выберите `POST /api/patients` → **Follow → TCP Stream**. Покажите JSON запроса
и ответ `201 Created`, затем GET созданного пациента с `200 OK`. Также можно
показать создание медкарты, снимка, заключения и ожидаемые ошибки 400/404/409.
Фильтр по URI: `http.request.uri contains "/api/diagnoses"`.

Порты стенда на Windows не публикуются, поэтому захват обычного Wi-Fi/Ethernet
в Windows может не показать обмен между Docker-контейнерами. Здесь пакеты
снимаются внутри WSL, где работает Docker. Если Docker работает в другой WSL
дистрибуции, задайте `--distro <имя>`; это не переносит захват внутрь VM
Docker Desktop. Способ чтения пакетов через pipe описан в
[Wireshark CaptureSetup/Pipes](https://wiki.wireshark.org/CaptureSetup/Pipes).

Helper не меняет E2E: клиент по-прежнему обращается только к HTTP API и не
получает доступ к PostgreSQL/Redis. По умолчанию захватывается только порт 8080.
Автоматический `traffic/capture.pcap` pipeline — отдельный захват только replay;
живой захват Wireshark включает также HTTP-обмен самого C++ E2E.

## PostgreSQL в живом захвате

Сначала остановите предыдущий HTTP-захват. Чтобы записывать PostgreSQL, запустите
в PowerShell новый захват:

```powershell
py tests/lab2/wireshark_live.py --port 5432 --duration 180
```

Для одновременного показа HTTP и PostgreSQL:

```powershell
py tests/lab2/wireshark_live.py --port 8080 --port 5432 --duration 180
```

После `LIVE CAPTURE READY` запустите обычный прогон во втором терминале WSL:

```bash
python3 tests/lab2/run.py --no-build
```

В Wireshark `tcp.port == 5432` показывает все PostgreSQL TCP-пакеты,
`pgsql` — декодированные сообщения PostgreSQL, `pgsql.query` — SQL-запросы.
Для конкретной операции используйте:

```text
pgsql.query contains "INSERT INTO patients"
```

Выберите пакет и раскройте **PostgreSQL → Query**, либо **Follow → TCP Stream**.
Если сообщения показаны только как TCP/Data, выберите **Analyze → Decode As…**
для TCP-порта 5432 и протокол PGSQL. Уберите оставшийся display filter `http`,
если он был задан вручную: такой фильтр скрывает пакеты PostgreSQL.
Фильтры протокола описаны в [Wireshark PostgreSQL reference](https://www.wireshark.org/docs/dfref/p/pgsql.html).

В тестовом Compose настроено `sslmode=disable`, поэтому SQL читается в захвате.
Трафик включает подготовку/откат БД, integration и обращения приложения к БД
при E2E. Чтобы показать именно E2E, найдите `INSERT INTO patients` с именем
`O'Brien Demo Patient`, либо сравните время пакета с `client/e2e-http.jsonl`
и `app/http.log` каталога прогона. Это соединение **приложение → PostgreSQL**;
E2E-клиент продолжает работать через HTTP API.

## Allure в GitHub Pages

Откройте **https://presnyakovartem.github.io/tiopo2/** непосредственно в браузере.
Это полный статический Allure, опубликованный workflow, с деталями тестов и
историей. Покажите Overview, Suites и Graphs с трендами.

Обычный успешный запуск содержит 388 unit + 42 integration × 2 + 1 HTTP E2E:
**473 выполнения, 431 уникальный тест**. В Suites есть `unit.*`,
`integration.repeat1.*`, `integration.repeat2.*` и `e2e.*`.

Страница отражает последний опубликованный **CI-запуск** ветки `main`.
Локальный прогон сам по себе сайт не обновляет; его `report.html` лежит по пути,
который выведен в конце команды. Для обновления Pages при преподавателе откройте
**GitHub → Actions → Lab 2 tests → Run workflow → main** и дождитесь обоих job:
**tests** и **Publish Allure report**. Затем обновите страницу Pages.

В CI сохранены ZIP-артефакты с покрытием, XML, трафиком и подтверждением отката.
Их получение и условия публикации: [GITHUB_CI.md](GITHUB_CI.md).
