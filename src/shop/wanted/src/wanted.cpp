#include "kk/shop/wanted.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <bitset>
#include <cctype>
#include <iterator>
#include <optional>
#include <string_view>
#include <utility>

#include "kk/base/text.hpp"
#include "kk/project/lang.hpp"
#include "kk/project/model.hpp"

namespace kk::shop {

namespace {

constexpr double kYes = 0.75, kNear = 0.45;  // the share of the words of a wanted guarantee that a guarantee says
constexpr double kNearCounts = 0.6;          // what a line counts that is only near
constexpr double kBrought = 0.5;             // what a line counts that only something else has, which comes along: of a kit all of them
constexpr double kEnough = 0.3;              // the share of its lines a node has to have when its words do not name it

// Words that ask for the same, a row each: a function is known by the first word of its name.
constexpr std::string_view kSame[] = {
    "put set add insert store save write push enqueue append положить поставить добавить записать сохранить вставить",
    "get find fetch read load lookup peek получить найти прочитать загрузить достать",
    "take pop next dequeue claim acquire reserve взять забрать занять",
    "allow take acquire пустить пропустить",
    "remove delete erase discard drop forget clear off unsubscribe удалить убрать стереть забыть очистить отписаться",
    "close cancel stop end logout закрыть отменить остановить завершить выйти",
    "open create make start begin new открыть создать сделать начать",
    "sign login auth authenticate войти",
    "check verify validate test can is has allowed enabled проверить можно",
    "run execute call perform invoke retry выполнить запустить вызвать повторить",
    "emit publish send fire dispatch notify raise deliver отправить опубликовать послать сообщить доставить",
    "on subscribe listen watch подписаться слушать",
    "size count length len размер количество число сколько",
    "done complete finish ack confirm готово выполнено подтвердить",
    "failed fail reject nack не_удалось",
    "undo back revert отменить вернуть",
    "log write record trace записать",
    "say text translate message перевести сказать",
    "at every schedule after через каждый запланировать",
    "grant allow permit give разрешить выдать",
    "revoke deny forbid запретить отнять",
};

// What people want the code on a base for, a row each, however they say it: it is kept over a restart, several processes know it, it is a
// database, OWASP says so. With a '*' the word goes on in any way; what is only like one of these means something else ("restore", "to process").
constexpr std::string_view kOfBases[] = {
    "restart* reboot* persistent persistence persisted durable disk disks "
    "перезапуск перезапуска перезапуске перезапуску перезапуском перезапусков перезагрузк* персистентн* диск диска диске диску",
    "processes multiprocess процесс процесса процессу процессом процессы процессов процессам процессами процессах",
    "database databases db sql sqlite* postgres* mysql mariadb база базы базе базу базой бд",
    "owasp",
};
using Kinds = std::bitset<std::size(kOfBases)>;

// The rows of these somebody speaks of.
Kinds kinds_in(const Speech& text) {
  struct Word {
    std::u32string begins;
    bool goes_on = false;
  };
  static const auto rows = [] {
    std::vector<std::vector<Word>> out;
    for (const auto row : kOfBases) {
      auto& words = out.emplace_back();
      for (const auto& w : base::split_ws(row)) words.push_back({speech(w).front(), w.ends_with('*')});
    }
    return out;
  }();
  Kinds out;
  for (std::size_t i = 0; i < rows.size(); ++i) {
    out[i] = std::ranges::any_of(text, [&](const auto& w) { return std::ranges::any_of(rows[i], [&](const Word& x) { return x.goes_on ? w.starts_with(x.begins) : w == x.begins; }); });
  }
  return out;
}

// What else asks for the same as this word, in whatever form it stands here.
Speech others_for(std::u32string_view word) {
  static const auto rows = [] {
    std::vector<Speech> out;
    for (const auto row : kSame) out.push_back(speech(row));
    return out;
  }();
  Speech out;
  for (const auto& row : rows) {
    if (std::ranges::any_of(row, [&](const auto& w) { return same_word(w, word); })) out.insert(out.end(), row.begin(), row.end());
  }
  return out;
}

// "signIn", "sign_in", "sign in" -> {sign, in}
std::vector<std::string> words_of_name(std::string_view name) {
  std::string spaced;
  for (std::size_t i = 0; i < name.size(); ++i) {
    const auto c = static_cast<unsigned char>(name[i]);
    if (c == '_' || c == '-' || c == '.') {
      spaced += ' ';
      continue;
    }
    if (std::isupper(c) != 0 && i > 0 && std::islower(static_cast<unsigned char>(name[i - 1])) != 0) spaced += ' ';
    spaced += name[i];
  }
  return base::split_ws(base::to_lower(spaced));
}

struct Function {
  std::vector<std::string> name;
  Speech means;                     // the first word of it, and what else asks for the same
  Speech with;                      // its other words
  std::optional<std::size_t> args;  // nothing: they were not named
};

Function function_of(std::string_view text) {
  Function f;
  text = base::trim(text);
  const auto open = text.find('(');
  f.name = words_of_name(base::trim(text.substr(0, std::min(open, text.find("->")))));
  if (auto first = speech(f.name.empty() ? "" : f.name.front()); !first.empty()) {
    f.means = others_for(first.front());
    f.means.push_back(std::move(first.front()));
    f.with = gist(base::join(std::vector(f.name.begin() + 1, f.name.end()), " "));
  }
  if (open == std::string_view::npos) return f;
  const auto close = text.find(')', open);
  const auto inside = base::trim(text.substr(open + 1, close == std::string_view::npos ? std::string_view::npos : close - open - 1));
  f.args = inside.empty() ? 0 : static_cast<std::size_t>(std::ranges::count(inside, ',')) + 1;
  return f;
}

// What of a node is the thing its functions work with: "job_queue", "put(key, value) -> void", its purpose.
std::string about(const Node& n, const project::Port& p) { return base::join(words_of_name(n.id), " ") + " " + base::join(p.params, " ") + " " + p.ret + " " + n.purpose + " " + n.ru; }

Match fits(const Function& asked, const Node& n, const project::Port& p) {
  if (p.dir != project::PortDir::Fn || asked.name.empty()) return Match::No;
  const auto name = words_of_name(p.name);
  if (asked.name == name) return !asked.args || *asked.args == p.params.size() ? Match::Yes : Match::Near;
  const auto words = speech(name.front());
  if (words.empty() || std::ranges::none_of(asked.means, [&](const auto& w) { return same_word(w, words.front()); })) return Match::No;
  // "find_session" of sessions is its find: the other words have to be about what the block works with.
  if (asked.with.empty()) return Match::Near;
  return said_in(asked.with, speech(about(n, p) + " " + base::join(name, " "))).share >= kNear ? Match::Near : Match::No;
}

Match fits(const Said& s) {
  if (s.share >= kYes) return Match::Yes;
  return s.share >= kNear && s.found >= 2 ? Match::Near : Match::No;
}

// The better of what was found before and `match` at `at` of `n`.
void better(Row& row, Match match, const Node& n, std::size_t at) {
  if (match <= row.match) return;
  row.match = match;
  row.node = n.id;
  row.at = at;
}

Row function_row(const std::string& asked, const std::vector<const Node*>& of) {
  Row row{.asked = asked};
  const auto f = function_of(asked);
  for (const auto* n : of) {
    if (!n->block) continue;
    for (std::size_t i = 0; i < n->block->ports.size(); ++i) better(row, fits(f, *n, n->block->ports[i]), *n, i);
  }
  return row;
}

// It has code in this language on this base; "" = in any, on any or its own.
bool has_code(const Node& n, const std::string& language, const std::string& base) {
  return std::ranges::any_of(n.variants(), [&](const std::string& v) { return (language.empty() || language_of(v) == language) && (base.empty() || base_of(v) == base); });
}

bool may_stand_on(const Node& n, const Base& b, const Filter& only) {
  if (!only.base.empty() && only.base != b.id) return false;
  return std::ranges::any_of(n.variants(), [&](const std::string& v) { return base_of(v) == b.id && (only.language.empty() || language_of(v) == only.language) && std::ranges::none_of(n.libs, [&](const Lib& l) { return l.variant == v && copyleft(l.licence); }); });
}

// All a node says of itself, without what its code gives on a base.
std::string own_words(const Node& n) {
  std::string out = n.id + " " + n.purpose + " " + n.ru + " " + base::join(n.find, " ");
  for (const auto& [_, text] : n.gives_ru) out += " " + text;
  if (!n.block) return out;
  for (const auto& p : n.block->ports) out += " " + p.signature();
  for (const auto& i : n.block->invs) out += " " + i.text;
  return out;
}

// How much of what is asked for only the code on this base has: the kinds of it the node does not speak of itself, and one for its name.
std::size_t only_on(const Node& n, const Base& b, const Speech& asked) {
  const auto name = speech(b.id + " " + b.name);
  const bool named = std::ranges::any_of(asked, [&](const auto& w) { return std::ranges::any_of(name, [&](const auto& x) { return same_word(w, x); }); });
  auto kinds = kinds_in(asked);
  if (kinds.any()) kinds &= kinds_in(speech(b.id + " " + b.name + " " + b.text + " " + b.ru)) & ~kinds_in(speech(own_words(n)));
  return kinds.count() + (named ? 1 : 0);
}

Said said_in_either(const Speech& gist, const std::string& english, const std::string& russian) {
  const auto a = said_in(gist, speech(english)), b = said_in(gist, speech(russian));
  return b.share > a.share ? b : a;
}

// `only`: its language and base are those of the code that may answer.
Row give_row(const Catalogue& c, const std::string& asked, const std::optional<project::Claim>& claim, const std::vector<const Node*>& of, const Filter& only) {
  Row row{.asked = asked};
  const auto says = claim ? Speech{} : gist(asked);
  double best = 0;
  const auto answers = [&](const Said& said, Row with) {
    with.match = fits(said);
    if (with.match == Match::No || said.share <= best) return;
    best = said.share;
    row = std::move(with);
  };
  for (const auto* n : of) {
    if (!n->block) continue;
    if (claim) {
      const auto cover = cover_of(c, *n, *claim);
      if (!cover) continue;
      const auto it = std::ranges::find(n->block->gives, cover->give, [](const project::Give& g) { return g.ref(); });
      better(row, cover->fit == Fit::Exact || cover->fit == Fit::Stronger ? Match::Yes : Match::Near, *n, static_cast<std::size_t>(it - n->block->gives.begin()));
      continue;
    }
    for (std::size_t i = 0; i < n->block->gives.size(); ++i) {
      const auto ru = n->gives_ru.find(n->block->gives[i].id);
      answers(said_in_either(says, i < n->block->invs.size() ? n->block->invs[i].text : "", ru == n->gives_ru.end() ? "" : ru->second), {.asked = asked, .node = n->id, .at = i});
    }
    for (const auto& b : n->bases) {
      if (!may_stand_on(*n, b, only)) continue;
      auto said = said_in_either(says, b.name + " " + b.text, b.ru);
      if (fits(said) == Match::No && only_on(*n, b, speech(asked)) > 0) said = {.share = kNear, .words = said.words, .found = 2};  // in other words
      answers(said, {.asked = asked, .node = n->id, .base = b.id});
    }
  }
  return row;
}

// The base whose code alone has what `asked` is about, of the node itself or of what comes along.
void ask_for_base(Hit& h, const Speech& asked, const std::vector<const Node*>& of, const Filter& only) {
  std::size_t most = 0;
  for (const auto* n : of) {
    for (const auto& b : n->bases) {
      const auto found = may_stand_on(*n, b, only) ? only_on(*n, b, asked) : 0;
      if (found <= most) continue;
      most = found;
      h.base = b.id;
      h.base_node = n->id;
    }
  }
}

double worth(const std::vector<Row>& rows, const Node& of) {
  double out = 0;
  for (const auto& r : rows) out += (r.match == Match::Yes ? 1 : r.match == Match::Near ? kNearCounts : 0) * (r.node == of.id ? 1 : kBrought);
  return out;
}

// What a node does itself is looked at first, then what comes along.
std::vector<const Node*> own_first(const Catalogue& c, const Node& n) {
  auto out = with_taken(c, n);
  if (n.block) std::ranges::rotate(out, out.end() - 1);
  return out;
}

std::vector<std::string> said(const std::vector<std::string>& lines) {
  std::vector<std::string> out;
  for (const auto& l : lines) {
    if (const auto text = base::trim(l); !text.empty()) out.emplace_back(text);
  }
  return out;
}

// What a line about a guarantee claims, where it is a claim or names the guarantee of a node.
std::optional<project::Claim> claim_of(const Catalogue& c, const std::string& line) {
  auto claim = need_of(c, line);
  return claim ? std::optional(std::move(*claim)) : std::nullopt;
}

}  // namespace

bool Wanted::described() const { return !base::trim(words).empty() || !said(functions).empty() || !said(gives).empty(); }

std::size_t Hit::met() const {
  const auto has = [](const Row& r) { return r.match != Match::No; };
  return static_cast<std::size_t>(std::ranges::count_if(functions, has) + std::ranges::count_if(gives, has));
}

std::vector<std::string> languages_of(const Catalogue& c, const std::vector<std::string>& nodes) {
  std::vector<std::string> out;
  for (const char* id : {"cpp", "javascript", "python"}) {
    const auto has = [&](const Node* n) { return std::ranges::any_of(n->languages(), [&](const std::string& l) { return l == id; }); };
    const bool all = !nodes.empty() && std::ranges::all_of(nodes, [&](const std::string& name) {
      const auto* n = c.find(name);
      return n != nullptr && std::ranges::all_of(with_taken(c, *n), has);
    });
    if (all) out.emplace_back(id);
  }
  return out;
}

bool passes(const Catalogue& c, const Node& n, const Filter& f) {
  if (!f.group.empty() && n.group != f.group) return false;
  const auto of = with_taken(c, n);
  const auto in_language = [&](const Node* x) { return has_code(*x, f.language, ""); };
  if (!f.language.empty() && !(n.block ? in_language(&n) : std::ranges::any_of(of, in_language))) return false;
  return f.base.empty() || std::ranges::any_of(of, [&](const Node* x) { return has_code(*x, f.language, f.base); });
}

std::vector<Hit> match(const Catalogue& c, const Wanted& w) {
  const auto functions = said(w.functions), gives = said(w.gives);
  std::vector<std::optional<project::Claim>> claims;
  for (const auto& g : gives) claims.push_back(claim_of(c, g));
  const auto named = score_words(c, w.words);
  const auto asked = speech(w.words);
  const bool words = !base::trim(w.words).empty();
  const auto lines = static_cast<double>(functions.size() + gives.size());
  std::vector<Hit> out;
  for (const auto& n : c.nodes) {
    if (!passes(c, n, w.filter)) continue;
    // What asks something of the whole program is there for whoever names it (docs/adr/0125).
    if (w.described() && base::trim(w.words) != n.id && !offered(c, n, w.filter.language, w.filter.base)) continue;
    Hit h{.node = &n};
    if (!w.described()) {
      out.push_back(std::move(h));
      continue;
    }
    const auto of = own_first(c, n);
    for (const auto& f : functions) h.functions.push_back(function_row(f, of));
    for (std::size_t i = 0; i < gives.size(); ++i) h.gives.push_back(give_row(c, gives[i], claims[i], of, w.filter));
    const auto it = std::ranges::find(named, &n, &Found::node);
    const double by_words = it == named.end() ? 0 : it->score / named.front().score;
    const double by_lines = lines > 0 ? (worth(h.functions, n) + worth(h.gives, n)) / lines : 0;
    if (by_words <= 0 && by_lines < kEnough) continue;
    // A line said exactly counts as much as all the words together, more lines count more than they do.
    h.score = ((words ? by_words : 0) + by_lines * lines) / ((words ? 1 : 0) + lines);
    ask_for_base(h, asked, of, w.filter);
    out.push_back(std::move(h));
  }
  const auto size = [&](const Hit& h) { return with_taken(c, *h.node).size(); };
  std::ranges::stable_sort(out, [&](const Hit& a, const Hit& b) { return a.score != b.score ? a.score > b.score : w.described() && size(a) < size(b); });
  return out;
}

Choice together(const Catalogue& c, const Wanted& w, std::size_t most) {
  std::vector<project::Claim> needs;
  std::vector<const Node*> blocks;
  const auto may = [&](const Node& n) { return passes(c, n, w.filter) && offered(c, n, w.filter.language, w.filter.base); };
  for (const auto& n : c.nodes) {
    if (n.block && may(n)) blocks.push_back(&n);
  }
  for (const auto& line : said(w.gives)) {
    auto claim = claim_of(c, line);
    if (!claim) {
      const auto row = give_row(c, line, std::nullopt, blocks, w.filter);
      if (row.match == Match::No || !row.base.empty()) continue;  // the code on a base has it, that is no claim
      claim = c.find(row.node)->block->gives[row.at].claim;
    }
    if (std::ranges::find(needs, *claim) == needs.end()) needs.push_back(std::move(*claim));
  }
  return needs.empty() ? Choice{} : pick(c, needs, most, may);
}

std::string to_text(const Wanted& w) {
  std::string out;
  if (const auto words = base::trim(w.words); !words.empty()) out += std::string(words) + "\n";
  if (const auto f = said(w.functions); !f.empty()) out += "functions: " + base::join(f, "; ") + "\n";
  if (const auto g = said(w.gives); !g.empty()) out += "guarantees:\n- " + base::join(g, "\n- ") + "\n";
  if (!w.filter.group.empty()) out += "topic: " + w.filter.group + "\n";
  if (!w.filter.language.empty()) {
    const auto* l = project::language_by_id(w.filter.language);
    out += "language: " + (l != nullptr ? l->name : w.filter.language) + "\n";
  }
  if (!w.filter.base.empty()) out += "stands on: " + w.filter.base + "\n";
  return out;
}

}  // namespace kk::shop
