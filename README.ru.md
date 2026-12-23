<p align="center">
  <img src="docs/media/logo.png" width="140" alt="Иконка Karkas">
</p>

<h1 align="center">Karkas</h1>

<p align="center">
  <b>Среда разработки, где проект — иерархическая схема блоков, а ИИ-агенты пишут код внутри них.</b><br>
  Детерминированный индекс, контроль расхождения кода и схемы, тикеты, MCP-сервер для Claude Code, GUI со схемой.
</p>

<p align="center">
  <a href="https://github.com/AbdurahmanTFX/Karkas/releases/latest"><img src="https://img.shields.io/github/v/release/AbdurahmanTFX/Karkas?label=alpha" alt="Альфа-версия"></a>
  <img src="https://img.shields.io/badge/C%2B%2B-23-blue" alt="C++23">
  <img src="https://img.shields.io/badge/platforms-Linux%20%7C%20Windows-lightgrey" alt="Linux | Windows">
  <a href="LICENSE"><img src="https://img.shields.io/badge/license-AGPL--3.0-green" alt="AGPL-3.0"></a>
</p>

<p align="center">
  <a href="README.md">English</a> ·
  <a href="https://github.com/AbdurahmanTFX/Karkas/releases/latest">Скачать</a> ·
  <a href="docs/SPEC.txt">Спецификация</a>
</p>

![Демонстрация Karkas](docs/media/karkas-demo.gif)

<p align="center"><i>Полное видео (1080p, 99 с): <a href="https://github.com/AbdurahmanTFX/Karkas/releases/download/v0.3.2/karkas-demo.mp4">karkas-demo.mp4</a></i></p>

## Зачем

ИИ-агенты для программирования при каждой задаче заново изучают проект: ищут файлы, читают код,
восстанавливают связи и только потом берутся за дело. Цена запроса растёт вместе с проектом, почти всю работу
делает одна дорогая модель, а знание о проекте между сессиями теряется. Человек, особенно не программист,
получает «чёрный ящик».

Karkas делает наоборот. **Проект с первого дня проектируется и хранится как схема:** дерево блоков
(блок → подблоки → … → листья), соединённых типизированными связями. Каждый блок — папка с короткой карточкой
на языке KSL, интерфейсом (в C++ это настоящий заголовок), кодом и тестами.

- Сильная модель (оркестратор) видит **только схему** и никогда не видит код.
- Дешёвые модели работают **каждая внутри своего блока**, в изолированном контексте.
- Общаются они короткими структурированными **тикетами**, которые дополняются, а не переписываются.
- Всё, что может сделать алгоритм, делается **без ИИ**: индекс, проверки, расхождение схемы и кода, картинка,
  запуск тестов, история.

Так выглядит карточка блока:

```text
@block mix
purpose mix N tracks with per-track gain, clip-safe
kind    leaf
thread  main
est     S
in      in Frame[] from=dsp.chain:out link=data
out     out Frame[]
fn      set_track_gain(size_t, float) -> void
use     shared.types
inv     output samples stay within [-1, 1]
inv     a single track with gain 1.0 passes through unchanged
```

## Возможности

**Схема и агенты**
- Карточки KSL у каждого блока; связи `data`, `event`, `call`, `use`; контракты превращаются в интерфейсы и тесты.
- Агенты по ролям (архитектор, тестировщики, исполнители, оркестратор), своя модель для каждого уровня и
  блока, эскалация к более сильной модели при неудаче; любой API Anthropic или совместимый с OpenAI
  (например, локальная Ollama).
- Тикеты, предложения изменений схемы (`C-NNNN`), которые утверждает человек, учёт затрат по ролям и тикетам.
- **Тикет доводит работу до конца сам**: проект собирается до первого агента, поэтому никто не отвечает за то, что было
  сломано раньше; сломанную сборку чинит один агент сразу во всех блоках; работа закрывается, только когда собирается весь
  проект. Квоту, которая обновится в ближайшие шесть часов, Karkas дожидается ([ADR 0085](docs/adr/0085-tickets-finish-by-themselves.md)).
- **MCP-сервер** (`karkas mcp`): Claude Code по подписке получает схему, метод, проверки и предложения
  изменений как инструменты. Подключённые клиенты могут сами выполнять ходы агентов Karkas, а ИИ по API и по MCP можно
  сочетать по уровням и блокам.
- **Не только C++**: веб-страницы, Python, Rust, Go и другие языки. Там блок хранит файлы прямо в своей папке, без `api/`
  ([ADR 0086](docs/adr/0086-projects-outside-cpp-and-errors-that-end-a-run.md)).
- **Небольшой проект — работа одного сеанса**: вне C/C++ проект до 12 блоков и 200 КБ кода один агент пишет и меняет целиком, и с него
  спрашивается тест, который запускает настоящие блоки вместе; в проекте больше у каждого блока свой агент
  ([ADR 0092](docs/adr/0092-a-small-project-is-one-session.md)).
- **Формулы частей** (`karkas spec`): блок делится на небольшие части, и каждая говорит, что она гарантирует, утверждениями, которые
  сравнивает программа. По ним задача находит своё место до чтения кода; после правки заново читается только изменившаяся часть, а
  формулу блока программа собирает из формул его частей без модели. За гарантией стоят тесты, которые замечают небольшие неверные
  правки, а `karkas spec review` показывает изменение по тому, что стало гарантироваться иначе
  ([ADR 0095](docs/adr/0095-formulas-of-parts.md)).
- **Готовые блоки** (`karkas shop`): кэш, вход, сессии, очередь заданий, отмена действий и другие; у каждого свои гарантии, код на C++, Python и
  JavaScript и тесты, измеренные небольшими неверными правками. Их выбирают словами или по нужным гарантиям, без модели; в новый проект
  они приходят изменением, которое вы утверждаете, и писать их заново никому не платят. Из своих блоков собирается свой магазин
  ([ADR 0096](docs/adr/0096-the-shop-of-nodes.md)).
- **Закрепления**: постоянные указания на блоке или проекте для каждого агента, который там работает.
- **Командный режим через git**: блоки назначаются людям, замечания и просьбы ходят между ними.
- Импорт существующего кода на любом из 28 языков (C/C++, Python, JS/TS, Go, Rust, Java, Kotlin, C#, shell, Lua,
  Ruby, PHP, ...; `lang cpp python bash` в project.ksl): файлы остаются на месте, карточки ссылаются на них.
  C/C++, TypeScript, Rust и Java разбирает tree-sitter (ADR 0067), остальные языки — детерминированные лексические
  правила (ADR 0051).

**Детерминированное ядро**
- Индекс на SQLite (FTS5) с отслеживанием файлов, запросы к схеме (`children`, `path`, `dependents`, `drift`…).
- Контроль дрейфа: анализ tree-sitter находит, где код разошёлся со схемой.
- **Pull request**: `karkas check --base origin/main` показывает, что принесло изменение (новые и исправленные
  проблемы, блоки, строки карточек и связи); GitHub Action пишет это комментарием ([docs/github-action.md](docs/github-action.md)).
- `kk_removal_impact` / `karkas query removal_impact <блок>`: пробное удаление блока или связи — разорванные
  связи, код снаружи, который им ещё пользуется, новые проблемы и diff изменения.
- Генерация CMake, моков и проб; сборка и тесты через CMake/CTest или команды самого проекта, со сжатыми журналами.
- **Меньше токенов**: `karkas now` говорит новому чату, где остановилась работа, `karkas code` даёт одну функцию вместо
  файла, `karkas fix` чинит простые ошибки, и всё это без модели; `karkas chat` показывает, сколько стоили чаты проекта.

**Окно** (Dear ImGui + imgui-node-editor)
- Уровни схемы открываются как папки; при наведении на блок видны только его связи; «Все уровни» раскрывают
  каждую группу на месте, линии идут в обход блоков.
- **Упорядочить**: послойная раскладка с минимумом пересечений и ортогональными трассами; линии с прямыми углами.
- Инспектор с карточкой, портами, гарантиями и файлами; панели тикетов, агентов, сборки, затрат и проблем;
  вкладка «Запуск» для программы проекта.
- **Изменения схемы видны на схеме**: предложенное ИИ рисуется поверх блоков, и ничего не записывается, пока
  вы не утвердите.
- **Режим проектирования**: нарисуйте нужные блоки и связи, и архитектор построит уровень по наброску.
- **Чат о выделенном**: выделите один или несколько блоков, и запрос останется внутри них.
- Терминал в нижней панели; файлы и карточки открываются вкладками; панель можно вынести отдельным окном.
- Меню «Проект»: что это за проект, его команды сборки, запуска и тестов, его ИИ.
- Один поиск по блокам, функциям, заметкам и командам; стартовая страница с вашими проектами и заметками.
- Семь тем, каждая тёмная и светлая; окна и панели тянутся за угол; свои клавиши для любого инструмента.
- Заблокированный режим мыши (только смотреть и выделять) и «Только схема» — схема на всё окно.
- **Режим заметок**: база знаний как граф Markdown-заметок — ссылки `[[…]]`, отображение с таблицами и кодом,
  картинки перетаскиванием или Ctrl+V, ИИ-ассистент, который предлагает правки на утверждение.
- Интерфейс на русском и английском. Руководство по окну: [docs/gui.ru.md](docs/gui.ru.md).

## Скриншоты

| | |
|---|---|
| ![Схема и инспектор](docs/media/02-schema.png) | ![Уровень группы](docs/media/03-level.png) |
| Схема проекта и карточка блока | Уровень группы |
| ![Предложенное изменение](docs/media/05-change.png) | ![Все уровни](docs/media/04-all-levels.png) |
| Изменение, которое предложил ИИ, ждёт утверждения | «Все уровни»: группы раскрыты на месте, линии в обход блоков |
| ![Светлая тема и чат](docs/media/06-light.png) | ![Стартовая страница](docs/media/01-start.png) |
| Светлая тема, чат о выделенном блоке | Стартовая страница |
| ![Заметки](docs/media/07-notes.png) | ![Редактор заметки](docs/media/08-notes-editor.png) |
| Режим заметок: все темы раскрыты, заметка в инспекторе | Текст заметки и результат рядом |

<details>
<summary>Сборка для Windows под wine</summary>

![Сборка для Windows под wine](docs/media/09-windows-wine.png)
</details>

## Скачать

Альфа-версия **[v0.3.2](https://github.com/AbdurahmanTFX/Karkas/releases/tag/v0.3.2)**:

| Пакет | Linux x86-64 | Windows x86-64 |
|---|---|---|
| **Karkas** — приложение (окно и CLI, который оно запускает) | [karkas-gui-0.3.2-linux-x86_64.tar.gz](https://github.com/AbdurahmanTFX/Karkas/releases/download/v0.3.2/karkas-gui-0.3.2-linux-x86_64.tar.gz) | [karkas-gui-0.3.2-windows-x86_64.zip](https://github.com/AbdurahmanTFX/Karkas/releases/download/v0.3.2/karkas-gui-0.3.2-windows-x86_64.zip) |
| **karkas** — только командная строка | [karkas-cli-0.3.2-linux-x86_64.tar.gz](https://github.com/AbdurahmanTFX/Karkas/releases/download/v0.3.2/karkas-cli-0.3.2-linux-x86_64.tar.gz) | [karkas-cli-0.3.2-windows-x86_64.zip](https://github.com/AbdurahmanTFX/Karkas/releases/download/v0.3.2/karkas-cli-0.3.2-windows-x86_64.zip) |

**Linux** — glibc 2.38 и новее (Ubuntu 24.04, Fedora 39, Debian 13, Arch…), в системе нужны libcurl,
SQLite 3 и OpenGL 3.3. Распакуйте и запустите `./bin/karkas-gui` или установите для себя с пунктом меню и иконкой:

```sh
tar xf karkas-gui-0.3.2-linux-x86_64.tar.gz
cd karkas-gui-0.3.2-linux-x86_64
./install.sh            # в ~/.local;  sudo PREFIX=/usr/local ./install.sh — для всех
```

**Windows** 10/11 — распакуйте и запустите `karkas-gui.exe` (`karkas.exe` должен лежать рядом). Каждый `.exe` —
один статический файл. Порт на Windows новый: он собран кросс-компилятором MinGW-w64. Более ранняя сборка запускалась на
настоящей Windows 11, эта версия проверена только под wine — сообщения о проблемах приветствуются.

Агенты работают с **любым ИИ** — по API (`DEEPSEEK_API_KEY`, `OPENAI_API_KEY`, `GEMINI_API_KEY`,
`OPENROUTER_API_KEY`, `ANTHROPIC_API_KEY`, локальные Ollama / LM Studio / llama.cpp или любой
OpenAI-совместимый адрес) либо по MCP (Antigravity, Cursor, VS Code, Codex CLI, Gemini CLI, Claude Code
или любой клиент с `.mcp.json`). Karkas сам находит доступные ИИ на компьютере: в GUI (меню **Проект**,
где можно назначать разные API и MCP-клиенты по уровням дерева и блокам) и в CLI (`karkas ai`).

## Как пользоваться

### Новый проект

```sh
karkas init myproj --idea "..."    # project.ksl, karkas.toml, .karkas/
cd myproj
karkas design                      # архитектор: верхний уровень → ОСТАНОВКА
karkas view / karkas gui           # посмотреть, поправить карточки
karkas approve L0
karkas expand --all                # раскрытие групп и api/ листьев → ОСТАНОВКА
karkas approve api                 # заморозка + gen cmake/skel/mocks/probe (только C/C++)
karkas implement all               # тестировщики, исполнители, корень сборки
karkas test
```

Из GUI: «Файл» → «Новый проект».

### Существующий проект

```sh
cd ~/мой/проект
karkas init .                      # каркас: project.ksl, karkas.toml, .karkas/
karkas import --dry-run            # что получится: группы по папкам, блоки по парам файлов
karkas import                      # предложение C-NNNN → утвердить во вкладке «Изменения»
                                   # GUI или karkas approve C-NNNN
```

Из GUI то же самое делает «Новый проект» → «Импорт проекта».

Код не переносится: карточки лежат в blocks/, а в них строка `files` указывает на
существующие файлы (docs/adr/0009). Свой CMakeLists.txt остаётся как был.

### Подключение ИИ (API или MCP)

```sh
karkas ai                          # автопоиск ключей API, локальных серверов (Ollama, LM Studio...) и MCP-клиентов
karkas ai use deepseek             # или openai, gemini, openrouter, ollama, lmstudio, anthropic...
karkas ai connect agy              # или cursor, vscode, codex, gemini, claude, generic (.mcp.json)
karkas ai disconnect agy           # отключает его и убирает его [models.mcp_agy]
karkas ai disconnect deepseek      # и API: его [models.*] уходят из проекта
```

В окне всё это лежит в меню **Проект**: *Подключения ИИ*, *Кто где работает* (API или MCP-клиент для
любого уровня и блока) и *MCP*.

`karkas init` пишет общее руководство `AGENTS.md` (`CLAUDE.md` и `.claude/agents/` создаются только если
установлен Claude Code), а MCP-сервер даёт подключённому клиенту схему (`kk_overview`, `kk_view`…), метод
(`kk_guide`), синтаксис карточек (`kk_ksl_reference`), проверки (`kk_check`, `kk_run_tests`) и предложения
изменений схемы (`kk_propose_change` → `C-NNNN`). Утверждает изменения всегда человек: вкладка «Изменения»
в GUI или `karkas approve C-NNNN` (docs/adr/0012, docs/adr/0055).

`karkas now` говорит, где сейчас работа, не больше чем в 3 КБ: цель, состояние, открытые тикеты, решения, что уже
пробовали, следующий шаг, блоки. Текст собирает программа, без модели. `karkas ai connect claude` добавляет хук, который
кладёт его в каждый новый чат Claude Code: чат можно очистить после задачи и ничего не потерять. Другие клиенты вызывают
инструмент `kk_now`.

Та же команда добавляет ещё два хука, потому что чат на каждом шаге отправляет себя целиком: первый в конце ответа говорит,
что чат перерос `[limits] chat_tokens` (100 тыс.) и новый будет дешевле, второй просит читать большие файлы кода по частям
(`karkas code <блок> <функция>`, инструмент `kk_code`). `karkas chat` показывает, сколько стоили чаты этого проекта,
`--chat-model sonnet` задаёт модель, с которой они начинаются. `karkas fix` чинит простые ошибки без модели.

### Работа с проектом

```sh
karkas task "добавить эффект reverb"
karkas debug "звук трещит" --fact "contract stream.ring FAIL"
karkas ticket list | show T-0001 --path
karkas change list | show C-0001 ; karkas approve C-0001
karkas check | index --watch | view stream | query path io.reader mix
karkas check --base origin/main    # что принесла ветка: новые и исправленные проблемы, изменения схемы
karkas query removal_impact dsp.gain   # что сломается без блока (или связи a->b), и diff, который его удаляет
karkas cost --by role
karkas mcp --project .             # для Claude Code: claude mcp add karkas -- karkas mcp --project <dir>
karkas bench run --scenario s3 --method C --reps 3 ; karkas bench report
```

### Окно (GUI)

```sh
karkas gui                         # или karkas-gui --project <dir>
```

Окно открывается стартовой страницей: слева «Проекты» и «Заметки», в центре новый проект, открытие папки и
недавние. В проекте слева полоса значков (проводник, поиск, изменения схемы, чат, настройки), в центре схема и
вкладки файлов, справа инспектор, снизу тикеты, агенты, сборка и тесты, затраты, проблемы, запуск и терминал.

- Двойной щелчок по группе открывает её уровень. Наведение на блок оставляет только его связи.
- Ctrl+Shift+щелчок выделяет несколько блоков, и чат работает только внутри них.
- Предложенные изменения открываются значком «Изменения схемы»: их видно на схеме, там же «Утвердить».
- Настройки: язык, размер текста, темы (луна и солнце переключают тёмную и светлую), схема, клавиши. Они
  хранятся в `~/.config/karkas/gui.json` (Windows: `%APPDATA%\karkas\gui.json`), а расположение блоков — в
  `.karkas/layout/` проекта.

Подробно: [docs/gui.ru.md](docs/gui.ru.md), тот же текст открывается в самой программе (Справочник).

### Модели и API по уровням

Каждому уровню дерева блоков и каждому блоку можно дать свою модель и свой API
(docs/adr/0011). В окне — значок агента на панели схемы и «Проект → Кто где работает».
В karkas.toml:

```toml
[models.local]                     # ещё один API рядом с strong/medium/cheap
provider    = "openai_compat"
model       = "qwen3-coder"
base_url    = "http://localhost:11434/v1"
api_key_env = "OLLAMA_API_KEY"     # имя переменной; сам ключ в файлы не пишется

[levels]
0 = "strong"                       # проект: оркестратор, архитектор верхнего уровня
2 = "cheap"

[blocks]
"world.pickups" = "local"          # блок и всё внутри него
```

Порядок: свой блок → уровень → роль ([roles]) и маршрутизация по размеру задачи.
Ключи — только в переменных окружения (по умолчанию ANTHROPIC_API_KEY / OPENAI_API_KEY).
Цены моделей — в [prices] (сверить с официальной страницей).

## Сборка из исходников

Нужны GCC 14+ или Clang 18+, CMake 3.29+, Ninja; SQLite 3 (FTS5), libcurl, OpenGL; по желанию ccache, mold,
Graphviz. Остальные библиотеки (Dear ImGui, imgui-node-editor, GLFW, tree-sitter, spdlog, fmt, CLI11, toml++,
nlohmann/json, doctest…) берутся из системы или скачиваются фиксированных версий.

```sh
cmake --preset dev && cmake --build --preset dev     # отладочная сборка с тестами
ctest --preset dev                                   # 1247 тестов
cmake --preset headless && cmake --build --preset headless     # без GUI
cmake --workflow --preset package-linux              # пакеты: build/package-linux/packages
cmake --workflow --preset package-windows            # пакеты Windows, кросс-компилятор MinGW-w64
```

Arch Linux: `sudo pacman -S cmake ninja gcc sqlite curl glfw` (и `mingw-w64-gcc wine` для сборки под Windows).
Для Graphviz-раскладки — `sudo pacman -S graphviz` и пересборка (иначе встроенный алгоритм Сугиямы). Сборку
для Windows можно проверить на Linux: `cmake --preset windows && cmake --build --preset windows`, затем
`wine build/windows/src/project/schema/kk_project_schema_tests.exe`.

На самой Windows нужны Git for Windows и [MSYS2](https://www.msys2.org) с пакетами
`pacman -S --needed mingw-w64-ucrt-x86_64-{gcc,cmake,ninja,python}`. Затем в командной строке:

```bat
set PATH=C:\msys64\ucrt64\bin;%PATH%
cmake --preset windows-native && cmake --build --preset windows-native          # отладочная сборка с тестами
ctest --preset windows-native
cmake --preset package-windows-native && cmake --build --preset package-windows-native   # zip-пакеты
```

MSVC не поддерживается. Подробнее — [ADR 0074](docs/adr/0074-building-on-windows.md).

## Устройство репозитория

```text
src/base        текст, ошибки, файлы, процессы, графы, Markdown, встроенные тексты
src/project     проект как данные: KSL, схема, karkas.toml, тикеты и другие записи
src/analysis    что говорят код и карточки: факты tree-sitter, индекс SQLite, виды, дрейф, раскладка
src/guarantees  что гарантирует каждая часть блока: сравнение, поиск, сборка формул (ADR 0095)
src/edit        изменения без модели: карточки, заголовки api, генерация, импорт, заметки, команда
src/build       сборка и тесты целевого проекта, разбор сбоев
src/shop        готовые блоки: каталог, выбор по гарантиям, перенос в проект, проверка (ADR 0096)
src/models      ИИ: API, клиенты командной строки, стоимость, подключение, Karkas Hub
src/agents      роли, инструменты, движок от идеи до закрытого тикета
src/apps        karkas (командная строка), MCP-сервер, karkas-gui (окно)
tests/          интеграционные тесты по группам, помощники тестов, фикстуры, эталоны
templates/      промпты, шаблоны целевых проектов и узлы магазина (встраиваются в программу)
packaging/      иконка, .desktop, скрипты установки, ресурсы Windows
docs/           SPEC.txt (спецификация), adr/ (записи решений), progress.md (состояние по этапам)
```

## Состояние

Версия 0.3.2 — это **альфа**: программа работает, но форматы и окно ещё меняются от версии к версии.
Основная платформа — Linux, порт на Windows новый. Спецификация и записи решений лежат в репозитории.

## Как это сделано

Karkas — проект автора: идея, спецификация ([docs/SPEC.txt](docs/SPEC.txt)), решения и направление работы
принадлежат **AbdurahmanTFX**. Большая часть кода, тестов и документации написана **с помощью ИИ-ассистентов —
в основном Claude (Anthropic) через Claude Code**, — которые работали по этапам под руководством автора;
такие коммиты помечены строкой `Co-Authored-By: Claude`. Автор ставил каждый этап, проверял результат на
настоящих проектах, находил ошибки и вложил в проект очень много своего времени и сил. ИИ сделал возможным
такой объём кода; программой его сделал автор.

## Лицензия

[GNU AGPL-3.0](LICENSE).
