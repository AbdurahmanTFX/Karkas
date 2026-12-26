<p align="center">
  <img src="docs/media/logo.png" width="140" alt="Иконка Karkas">
</p>

<h1 align="center">Karkas</h1>

<p align="center">
  <b>Среда разработки, где проект — дерево блоков, а ИИ-агенты пишут код внутри них.</b>
</p>

<p align="center">
  <a href="https://github.com/AbdurahmanTFX/Karkas/releases/latest"><img src="https://img.shields.io/github/v/release/AbdurahmanTFX/Karkas?label=alpha" alt="Альфа-версия"></a>
  <img src="https://img.shields.io/badge/C%2B%2B-23-blue" alt="C++23">
  <img src="https://img.shields.io/badge/platforms-Linux%20%7C%20Windows-lightgrey" alt="Linux | Windows">
  <a href="LICENSE"><img src="https://img.shields.io/badge/license-AGPL--3.0-green" alt="AGPL-3.0"></a>
</p>

<p align="center">
  <a href="README.md">English</a> ·
  <a href="#начало">Начало</a> ·
  <a href="docs/features.ru.md">Всё, что умеет Karkas</a> ·
  <a href="docs/gui.ru.md">Руководство по окну</a>
</p>

![Схема проекта и инспектор блока](docs/media/02-schema.png)

ИИ-агенты при каждой задаче изучают проект заново, а вы получаете код, в котором никто не видит целого. Karkas хранит это целое в самом
проекте: схему из блоков и связей. Вы видите её как картинку, ИИ читает её вместо всего кода, а программа проверяет, что код по-прежнему
делает то, что сказано в схеме.

## Как это работает

1. **Вы говорите, что нужно**, в чате.
2. **ИИ предлагает блоки.** Вы видите их на схеме и двигаете, меняете или убираете то, что не нравится. Пока вы не утвердите, ничего не
   записывается.
3. **Агенты пишут код и тесты**, каждый внутри одного блока. Для большей части работы хватает дешёвых моделей.
4. **Karkas проверяет результат без ИИ**: проект собирается, тесты проходят, код не расходится со схемой.

Готовый проект тоже подойдёт: Karkas разделит его код на блоки, а файлы оставит на своих местах.

## Начало

**1. Скачайте** альфа-версию [v0.5.0](https://github.com/AbdurahmanTFX/Karkas/releases/tag/v0.5.0):

| Пакет | Linux x86-64 | Windows x86-64 |
|---|---|---|
| **Karkas**, приложение: окно и командная строка, которую оно запускает | [karkas-gui-0.5.0-linux-x86_64.tar.gz](https://github.com/AbdurahmanTFX/Karkas/releases/download/v0.5.0/karkas-gui-0.5.0-linux-x86_64.tar.gz) | [karkas-gui-0.5.0-windows-x86_64.zip](https://github.com/AbdurahmanTFX/Karkas/releases/download/v0.5.0/karkas-gui-0.5.0-windows-x86_64.zip) |
| **karkas**, только командная строка | [karkas-cli-0.5.0-linux-x86_64.tar.gz](https://github.com/AbdurahmanTFX/Karkas/releases/download/v0.5.0/karkas-cli-0.5.0-linux-x86_64.tar.gz) | [karkas-cli-0.5.0-windows-x86_64.zip](https://github.com/AbdurahmanTFX/Karkas/releases/download/v0.5.0/karkas-cli-0.5.0-windows-x86_64.zip) |

- **Linux**: распакуйте и запустите `./bin/karkas-gui`, а для пункта в меню выполните `./install.sh`. Нужны glibc 2.38 и новее
  (Ubuntu 24.04, Fedora 39, Debian 13, Arch), libcurl, SQLite 3 и OpenGL 3.3.
- **Windows** 10/11: распакуйте и запустите `karkas-gui.exe`, рядом должен лежать `karkas.exe`. Порт новый: более ранняя версия запускалась
  на настоящей Windows 11, эта проверена только под wine.

**2. Подключите ИИ**: «Проект» → «Подключения ИИ». Karkas сам найдёт то, что есть на компьютере: ключ (Anthropic, OpenAI, Gemini, DeepSeek,
OpenRouter), локальный сервер (Ollama, LM Studio) или программу по вашей подписке (Claude Code, Cursor, Codex и другие). Ключи остаются в
переменных окружения и не попадают в файлы проекта.

**3. Создайте проект**: стартовый экран → «Новый проект», потом расскажите в чате, что должна делать программа. Для кода, который уже
есть: «Новый проект» → «Импорт проекта».

То же самое в терминале:

```sh
karkas init myproj --idea "WAV-микшер с эффектами"
cd myproj
karkas ai                        # какой ИИ есть и как его подключить
karkas talk "составь план"       # чат; окно открывает karkas gui
```

## Что ещё есть

- **[Любой язык](docs/features.ru.md#схема)**: C++, Python, JavaScript, Go, Rust, Java и другие, всего 28.
- **[Библиотека готовых блоков](docs/features.ru.md#библиотека-готовых-блоков)** в интернете: вход, кэш, очередь заданий, поиск и другие, с
  проверенным кодом. Войдите через GitHub или Google и перетащите блок прямо на схему. Ваш ИИ тоже умеет в ней искать, а все блоки
  видны на [сайте](https://karkas-library.abdurahmanilahunov.workers.dev).
- **Свои блоки** можно отправить в эту библиотеку: прежде чем их получат другие, каждый читает модератор.
- **[Своя модель для каждой работы](docs/features.ru.md#агенты)**: сильная проектирует, дешёвые пишут. Модель и её усердие выбираются для всего
  проекта, уровня или одного блока, и видно, сколько стоила каждая.
- **Несколько проектов сразу**, вкладками над схемой.
- **[Проверка в pull request](docs/github-action.md)**: что изменение сделало со схемой и где код от неё отошёл.
- **[Заметки](docs/features.ru.md#окно)**: папка Markdown-файлов как граф ссылок.
- **[Ваш ИИ-клиент](docs/features.ru.md#агенты)** может работать со схемой через MCP.

Остальное — в [полном списке](docs/features.ru.md). Как собрать Karkas самому: [docs/building.ru.md](docs/building.ru.md).

## Состояние

Версия 0.5.0 — это **альфа**: программа работает, но форматы и окно ещё меняются от версии к версии. Основная платформа — Linux, порт
на Windows новый. В проекте на C++ тесты блоков на другом языке пока не запускаются. Подробнее всего программу описывает
[спецификация](docs/SPEC.txt).

## Как это сделано

Karkas — проект автора: идея, спецификация ([docs/SPEC.txt](docs/SPEC.txt)), решения и направление работы
принадлежат **AbdurahmanTFX**. Большая часть кода, тестов и документации написана **с помощью ИИ-ассистентов,
в основном Claude (Anthropic) через Claude Code**, которые работали по этапам под руководством автора;
такие коммиты помечены строкой `Co-Authored-By: Claude`. Автор ставил каждый этап, проверял результат на
настоящих проектах, находил ошибки и вложил в проект очень много своего времени и сил. ИИ сделал возможным
такой объём кода; программой его сделал автор.

## Лицензия

[GNU AGPL-3.0](LICENSE).
