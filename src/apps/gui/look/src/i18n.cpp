#include "kk/gui/i18n.hpp"

#include <atomic>
#include <cstdlib>
#include <string>
#include <unordered_map>
#include <vector>

namespace kk::gui {

namespace {

std::atomic<int> g_lang{static_cast<int>(Lang::En)};

// Texts added with the panels of ADR 0021 (tickets, changes, windows, chat feed).
const std::unordered_map<std::string_view, const char*>& ru_more() {
  static const std::unordered_map<std::string_view, const char*> m = {
#include "i18n_more.inc"
  };
  return m;
}

// Texts added with ADR 0032 and later.
const std::unordered_map<std::string_view, const char*>& ru_tiles() {
  static const std::unordered_map<std::string_view, const char*> m = {
#include "i18n_tiles.inc"
  };
  return m;
}

// Texts added with ADR 0055 (AI auto-discovery, setup wizard, provider-neutral MCP).
const std::unordered_map<std::string_view, const char*>& ru_ai() {
  static const std::unordered_map<std::string_view, const char*> m = {
#include "i18n_ai.inc"
  };
  return m;
}

const std::unordered_map<std::string_view, const char*>& ru() {
  static const std::unordered_map<std::string_view, const char*> m = {
      // windows and menus
      {"Blocks", "Блоки"},
      {"Schema", "Схема"},
      {"Inspector", "Инспектор"},
      {"Details", "Подробности"},
      {"Settings", "Настройки"},
      {"Quit", "Выход"},
      {"View", "Вид"},
      {"indexing...", "индексация..."},
      // toolbar
      {"All levels", "Все уровни"},
      {"use links", "связи use"},
      {"Add block", "Добавить блок"},
      {"the project", "проект"},
      // node and background menus
      {"Open", "Открыть"},
      {"Add port...", "Добавить порт..."},
      {"Rename...", "Переименовать..."},
      {"Split...", "Разделить..."},
      {"Merge into...", "Слить с..."},
      {"Remove", "Удалить"},
      {"Open card in editor", "Открыть карточку в редакторе"},
      {"Add block...", "Добавить блок..."},
      {"Fit to view", "Вписать в окно"},
      {"Reset size", "Сбросить размер"},
      {"Auto layout (reset positions and sizes)", "Авто-раскладка (сбросить позиции и размеры)"},
      {"links", "связи"},
      // inspector and code
      {"Enter", "Войти"},
      {"Files", "Файлы"},
      {"thread", "поток"},
      // bottom tabs
      {"Tickets", "Тикеты"},
      {"Agents", "Агенты"},
      {"Build & tests", "Сборка и тесты"},
      {"Costs", "Затраты"},
      {"Drift", "Дрейф"},
      {"role", "роль"},
      {"block", "блок"},
      {"tier", "уровень"},
      {"outcome", "исход"},
      {"tokens in/out", "токены вх/вых"},
      {"cache read", "чтение кэша"},
      {"usd", "$"},
      {"contract", "контракт"},
      {"unit", "модульные"},
      {"integration", "интеграционные"},
      {"failures", "ошибки"},
      {"(stale)", "(устарело)"},
      {"build failed", "сборка не прошла"},
      {"by block", "по блокам"},
      {"by model", "по моделям"},
      {"by ticket", "по тикетам"},
      {"Approve", "Утвердить"},
      {"Reject", "Отклонить"},
      // dialogs
      {"Edit", "Правка"},
      {"KSL diff", "Изменения KSL"},
      {"New block in %s", "Новый блок в %s"},
      {"name", "имя"},
      {"kind", "вид"},
      {"purpose", "назначение"},
      {"Preview", "Предпросмотр"},
      {"Cancel", "Отмена"},
      {"New port of %s", "Новый порт блока %s"},
      {"dir", "направление"},
      {"signature: name(params) -> R", "сигнатура: имя(параметры) -> R"},
      {"type", "тип"},
      {"new name", "новое имя"},
      {"merge into (block id)", "слить с (id блока)"},
      {"new block name", "имя нового блока"},
      {"ports to move (comma separated)", "переносимые порты (через запятую)"},
      {"Rename %s", "Переименовать %s"},
      {"Merge %s into", "Слить %s с"},
      {"Split %s", "Разделить %s"},
      {"Apply", "Применить"},
      {"Close", "Закрыть"},
      {"{} → {}: {} {} links", "{} → {}: связей {}: {}"},
      {"Clear", "Сбросить"},
      {"Link colors", "Цвет связей"},
      {"by block", "по блоку"},
      {"by link kind", "по виду связи"},
      {"no block {}", "нет блока {}"},
      // projects and folders
      {"Open project", "Открыть проект"},
      {"Recent projects", "Недавние проекты"},
      {"Show project folder", "Показать папку проекта"},
      {"Open folder", "Открыть папку"},
      {"folder: ", "папка: "},
      {"cannot open the folder: ", "не удалось открыть папку: "},
      {"Parent folder", "Папка выше"},
      {"Home", "Домой"},
      {"Show hidden folders", "Показывать скрытые папки"},
      {"(no folders)", "(нет папок)"},
      {"not a folder: ", "не папка: "},
      // IDE shell
      {"Explorer", "Проводник"},
      {"Search", "Поиск"},
      {"Schema changes", "Изменения схемы"},
      {"Up one level", "На уровень выше"},
      {"agents working: {}", "работают агенты: {}"},
      {"pending", "ожидает"},
      {"approved", "утверждено"},
      {"Block colors", "Цвет блоков"},
      {"by status", "по статусу"},
      {"BLOCKS", "БЛОКИ"},
      {"PORTS", "ПОРТЫ"},
      {"FILES", "ФАЙЛЫ"},
      {"HISTORY", "ИСТОРИЯ"},
      {"INVARIANTS", "ГАРАНТИИ"},
      {"Folder", "Папка"},
      {"Highlighted blocks (click to clear)", "Подсвеченные блоки (щёлкните, чтобы сбросить)"},
      {"opened in place", "раскрыто на месте"},
      {"Open in the external editor", "Открыть во внешнем редакторе"},
      {"Search blocks, purposes, ports", "Поиск блоков, назначений, портов"},
      {"Show on the schema", "Показать на схеме"},
      {"Undo the last edit", "Отменить последнюю правку"},
      {"id", "id"},
      {"title", "заголовок"},
      {"status", "статус"},
      {"PROJECT", "ПРОЕКТ"},
      {"STATUSES", "СТАТУСЫ"},
      {"These two points cannot be linked", "Эти две точки нельзя соединить"},
      {"Remove the link", "Удалить связь"},
      {"Remove {}", "Удалить {}"},
      {"Remove all {} links", "Удалить все связи ({})"},
      {"Appearance", "Внешний вид"},
      // new project (picker.cpp)
      {"New project", "Новый проект"},
      {"Create", "Создать"},
      // models and APIs (ui_models.cpp)
      {"level {}", "уровень {}"},
      {"block {}", "блок {}"},
      {"{} (pinned: {})", "{} (закреплено: {})"},
      {"by size of the task (role {})", "по размеру задачи (роль {})"},
      {"{} (role {})", "{} (роль {})"},
      {"auto", "авто"},
      {"Level {}: every block at this depth", "Уровень {}: все блоки этой глубины"},
      {"by role (default)", "по ролям (по умолчанию)"},
      {"Block {} and everything inside it", "Блок {} и всё внутри него"},
      {"as its level", "как у его уровня"},
      {"now: {}", "сейчас: {}"},
      {"Name", "Имя"},
      {"Model", "Модель"},
      {"Address", "Адрес"},
      {"{} is set", "{} задана"},
      {"Save", "Сохранить"},
      {"Delete", "Удалить"},
      {"used by: {}", "используется: {}"},
      {"name: a-z, 0-9, _ or -, not taken", "имя: a-z, 0-9, _ или -, ещё не занятое"},
      {"Level {}", "Уровень {}"},
      // empty schema
      {"No blocks on this level.", "На этом уровне нет блоков."},
      // settings
      {"Language", "Язык"},
      {"Interface text size", "Размер текста интерфейса"},
      {"Reset block sizes in this view", "Сбросить размеры блоков на этом уровне"},
      // worker messages
      {"applied: ", "применено: "},
      {"undone: ", "отменено: "},
      {"undo failed: ", "отмена не удалась: "},
      {"rejected", "отклонено"},
      {"editor: ", "редактор: "},
      {"no text editor found: set editor_command in karkas.toml, [gui]",
       "текстовый редактор не найден: укажите editor_command в karkas.toml, [gui]"},
      {"cannot start the editor: ", "не удалось запустить редактор: "},
      {"stop requested: ", "запрошена остановка: "},
      // bottom panels: clearing (ADR 0019)
      {"Restore ({})", "Вернуть ({})"},
      {"Remove from this list", "Убрать из списка"},
      // stopping agents (ADR 0019)
      {"Stop", "Остановить"},
      {"Stop command", "Остановить команду"},
      {"stopping the command...", "команда останавливается..."},
      {"Kill", "Убить"},
      // orchestrator chat (ADR 0019)
      {"orchestrator", "оркестратор"},
      {"orchestrator: working", "оркестратор: работает"},
      {"orchestrator: {}", "оркестратор: {}"},
      {"task", "задача"},
      {"bug", "баг"},
      {"command", "команда"},
      {"stopping...", "останавливается..."},
      {"Send", "Отправить"},
      {"Continue", "Продолжить"},
      // chat messages written by the program (kept in English in chat.jsonl)
      {"stopping: the agents finish their journals, the ticket stays open",
       "остановка: агенты завершают журналы, тикет остаётся открытым"},
      {"stopped", "остановлено"},
      {"killed", "завершено принудительно"},
      {"done", "готово"},
  };
  return m;
}

}  // namespace

void set_lang(Lang l) { g_lang = static_cast<int>(l); }
Lang lang() { return static_cast<Lang>(g_lang.load()); }
const char* lang_code(Lang l) { return l == Lang::Ru ? "ru" : "en"; }
Lang lang_from_code(std::string_view c) { return c.starts_with("ru") ? Lang::Ru : Lang::En; }
const char* lang_name(Lang l) { return l == Lang::Ru ? "Русский" : "English"; }

Lang lang_from_env() {
  for (const char* v : {"LC_ALL", "LC_MESSAGES", "LANG"}) {
    const char* s = std::getenv(v);
    if (s != nullptr && *s != '\0') return lang_from_code(s);
  }
  return Lang::En;
}

const char* tr(const char* en) {
  if (lang() == Lang::En) return en;
  auto it = ru().find(en);
  if (it != ru().end()) return it->second;
  if (auto jt = ru_more().find(en); jt != ru_more().end()) return jt->second;
  if (auto kt = ru_tiles().find(en); kt != ru_tiles().end()) return kt->second;
  auto lt = ru_ai().find(en);
  return lt == ru_ai().end() ? en : lt->second;
}

std::string title(const char* en) { return std::string(tr(en)) + "###" + en; }

std::string tr_filled(std::string_view text, const char* format) {
  // The literal pieces between the {} of the format; the text must be them with something in each gap.
  std::vector<std::string_view> pieces;
  std::string_view f(format);
  for (auto at = f.find("{}"); at != std::string_view::npos; at = f.find("{}")) {
    pieces.push_back(f.substr(0, at));
    f.remove_prefix(at + 2);
  }
  if (pieces.empty()) return {};
  pieces.push_back(f);
  if (!text.starts_with(pieces.front()) || !text.ends_with(pieces.back()) ||
      text.size() < pieces.front().size() + pieces.back().size()) {
    return {};
  }
  std::vector<std::string_view> parts;
  std::string_view rest = text.substr(pieces.front().size());
  rest.remove_suffix(pieces.back().size());
  for (std::size_t i = 1; i + 1 < pieces.size(); ++i) {
    const auto at = rest.find(pieces[i]);
    if (at == std::string_view::npos) return {};
    parts.push_back(rest.substr(0, at));
    rest.remove_prefix(at + pieces[i].size());
  }
  parts.push_back(rest);
  for (auto p : parts) {
    if (p.empty()) return {};
  }
  // The translated format with the parts in its {} in order; a part is never read as a format.
  std::string out;
  std::string_view tf(tr(format));
  std::size_t next = 0;
  for (auto at = tf.find("{}"); at != std::string_view::npos && next < parts.size(); at = tf.find("{}")) {
    out.append(tf.substr(0, at));
    out.append(parts[next++]);
    tf.remove_prefix(at + 2);
  }
  out.append(tf);
  return out;
}

namespace {
std::atomic<bool> g_notes_kinds{false};
}  // namespace

void set_notes_kinds(bool on) { g_notes_kinds = on; }
bool notes_kinds() { return g_notes_kinds; }

const char* tr_kind(const std::string& k) {
  if (g_notes_kinds && (k == "group" || k == "leaf")) {
    if (lang() == Lang::En) return k == "group" ? "topic" : "note";
    return k == "group" ? "тема" : "заметка";
  }
  if (lang() == Lang::En) return k.c_str();
  if (k == "group") return "группа";
  if (k == "leaf") return "лист";
  if (k == "entry") return "вход";
  if (k == "shared") return "общий";
  return k.c_str();
}

const char* tr_ticket_status(const std::string& s) {
  if (lang() == Lang::En) return s.c_str();
  if (s == "open") return "открыт";
  if (s == "descending") return "спуск";
  if (s == "fixing") return "исправление";
  if (s == "verifying") return "проверка";
  if (s == "closed") return "закрыт";
  if (s == "escalated") return "у человека";
  if (s == "delegated") return "передан участнику";
  if (s == "waiting") return "ждёт решения";
  return s.c_str();
}

const char* tr_status(const std::string& s) {
  if (lang() == Lang::En) return s.c_str();
  if (s == "design") return "проектирование";
  if (s == "api_frozen") return "api заморожен";
  if (s == "tests_ready") return "тесты готовы";
  if (s == "implemented") return "реализован";
  if (s == "passing") return "проходит";
  if (s == "failing") return "падает";
  if (s == "drift") return "дрейф";
  if (s == "needs_review") return "на проверку";
  return s.c_str();
}

}  // namespace kk::gui
