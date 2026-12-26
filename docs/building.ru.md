# Сборка Karkas из исходников

[English](building.md) · [К началу](../README.ru.md)

Нужны GCC 14+ или Clang 18+, CMake 3.29+, Ninja, SQLite 3 с FTS5, libcurl и OpenGL; по желанию ccache, mold и Graphviz. Остальные
библиотеки берутся из системы или скачиваются фиксированных версий.

```sh
cmake --preset dev && cmake --build --preset dev     # отладочная сборка с тестами
ctest --preset dev                                   # 1969 тестов
cmake --workflow --preset package-linux              # пакеты: build/package-linux/packages
cmake --workflow --preset package-windows            # то же для Windows (MinGW-w64)
```

Arch Linux: `sudo pacman -S cmake ninja gcc sqlite curl glfw`, а для сборки под Windows ещё `mingw-w64-gcc wine`.

На самой Windows нужны Git for Windows и [MSYS2](https://www.msys2.org) с пакетами
`pacman -S --needed mingw-w64-ucrt-x86_64-{gcc,cmake,ninja,python}`. Затем в командной строке:

```bat
set PATH=C:\msys64\ucrt64\bin;%PATH%
cmake --preset windows-native && cmake --build --preset windows-native
ctest --preset windows-native
cmake --preset package-windows-native && cmake --build --preset package-windows-native
```

MSVC не поддерживается ([ADR 0074](adr/0074-building-on-windows.md)).

## Что где лежит

Karkas сам — проект Karkas: папки в `src` — его блоки, у каждого есть карточка, и `karkas check` сравнивает их с кодом.

```text
src/base        текст, ошибки, файлы, процессы, графы, Markdown, встроенные тексты
src/project     проект как данные: KSL, схема, karkas.toml, тикеты и другие записи
src/analysis    что говорят код и карточки: факты, индекс, виды, дрейф, раскладка
src/guarantees  что гарантирует каждая часть блока: сравнение, поиск, сборка формул
src/edit        изменения без модели: карточки, интерфейсы, генерация, импорт, заметки, команда
src/build       сборка и тесты целевого проекта, разбор сбоев
src/shop        библиотека готовых блоков: поиск, перенос в проект, проверка
src/models      ИИ: API, клиенты командной строки, стоимость, подключение
src/agents      роли, инструменты, движок от идеи до закрытого тикета
src/apps        karkas (командная строка), MCP-сервер, karkas-gui (окно)
tests/          интеграционные тесты, помощники, фикстуры, эталоны
templates/      промпты, шаблоны целевых проектов, готовые блоки (публикуются отсюда, в программу не встраиваются)
packaging/      иконка, пункт меню, скрипты установки, ресурсы Windows
docs/           SPEC.txt (спецификация), adr/ (решения), progress.md (состояние по этапам)
```
