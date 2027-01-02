#include "kk/gui/worker.hpp"

#include "kk/agents/engine.hpp"
#include "kk/agents/notes_agent.hpp"
#include "kk/analysis/snapshot.hpp"
#include "kk/analysis/watch.hpp"
#include "kk/base/editor.hpp"
#include "kk/base/error.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/platform.hpp"
#include "kk/base/process.hpp"
#include "kk/base/text.hpp"
#include "kk/build/border.hpp"
#include "kk/build/done.hpp"
#include "kk/build/run.hpp"
#include "kk/edit/snapshot.hpp"
#include "kk/edit/changes.hpp"
#include "kk/edit/edit.hpp"
#include "kk/edit/marks.hpp"
#include "kk/edit/notes.hpp"
#include "kk/guarantees/book.hpp"
#include "kk/guarantees/sheet.hpp"
#include "kk/layout/layout.hpp"
#include "kk/models/metrics.hpp"
#include "kk/project/config.hpp"
#include "kk/project/lang.hpp"
#include "kk/project/model.hpp"
#include "kk/project/notes.hpp"
#include "kk/project/project_files.hpp"
#include "kk/project/schema.hpp"
#include "kk/project/tickets.hpp"
#include "kk/shop/catalogue.hpp"
#include "kk/shop/packing.hpp"
#include "kk/shop/taking.hpp"

#include <fmt/format.h>
#include <spdlog/spdlog.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <fcntl.h>
#include <poll.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <ctime>
#include <set>
#include <tuple>

#ifdef _WIN32
#include "kk/base/win_process.hpp"
#include "kk/gui/png.hpp"
#endif
#include "kk/gui/i18n.hpp"
#include "level.hpp"
#include "reader.hpp"
#include "work_profile.hpp"

#ifndef _WIN32
extern char** environ;
#endif

namespace kk::gui {

// `karkas done` beside the window: it builds and tests, which may take minutes. Closing the window ends it.
struct Worker::Check {
  std::atomic<bool> stop = false;
  std::thread thread;
  ~Check() {
    stop = true;
    if (thread.joinable()) thread.join();
  }
};

namespace {

// What changes when a snapshot is taken or a check ends; neither is seen by the watcher of the project.
std::pair<fs::file_time_type, fs::file_time_type> work_stamp(const fs::path& root) {
  std::error_code ec;
  const auto of = [&](const fs::path& p) {
    const auto t = fs::last_write_time(p, ec);
    return ec ? fs::file_time_type::min() : t;
  };
  return {of(build::done_file(root)), of(edit::snapshot_folder(root))};
}

}  // namespace

Worker::Worker(fs::path root, project::Config cfg, std::function<void()> wake)
    : root_(std::move(root)), cfg_(std::move(cfg)), wake_(std::move(wake)) {
  thread_ = std::thread([this] { loop(); });
}

Worker::~Worker() {
  {
    std::lock_guard lk(mu_);
    stop_ = true;
  }
  cv_.notify_all();
  if (thread_.joinable()) thread_.join();
}

void Worker::set_request(const Request& r) {
  {
    std::lock_guard lk(mu_);
    if (req_ == r) return;
    req_ = r;
    dirty_ = true;
  }
  cv_.notify_all();
}

std::shared_ptr<const Model> Worker::model() const {
  std::lock_guard lk(mu_);
  return model_;
}

std::uint64_t Worker::post(std::function<void()> job) {
  std::uint64_t number = 0;
  {
    std::lock_guard lk(mu_);
    jobs_.push_back(std::move(job));
    number = ++posted_;
  }
  cv_.notify_all();
  return number;
}

void Worker::change(std::function<void()> job) {
  post([this, job = std::move(job)] {
    if (!only_looked_at_) return job();
    message_ = pending_error_ = tr("A ready block is only looked at here. Take it into your project to change it.");
  });
}

void Worker::reindex() {
  std::lock_guard lk(mu_);
  files_changed_ = true;
  cv_.notify_all();
}

void Worker::propose(MakeEdit make) {
  change([this, make = std::move(make)] {
    pending_.reset();
    pending_error_.clear();
    auto s = project::load_schema(root_);
    if (!s) {
      pending_error_ = s.error().str();
      return;
    }
    auto op = make(*s);
    if (!op) {
      pending_error_ = op.error().message;
      return;
    }
    pending_ = std::move(*op);
    preview_of_.reset();
  });
}

void Worker::confirm() {
  post([this] {
    if (!pending_) return;
    auto r = edit::apply_edit(root_, *pending_);
    if (r) {
      message_ = tr("applied: ") + r->title;
      undo_.push_back(std::move(*r));
      pending_.reset();
      files_changed_ = true;
    } else {
      pending_error_ = r.error().message;
    }
  });
}

void Worker::cancel() {
  post([this] {
    pending_.reset();
    pending_error_.clear();
  });
}

void Worker::undo() {
  change([this] {
    if (undo_.empty()) return;
    auto e = std::move(undo_.back());
    undo_.pop_back();
    auto r = edit::undo_edit(root_, e);
    message_ = r ? tr("undone: ") + e.title : tr("undo failed: ") + r.error().message;
    files_changed_ = true;
  });
}

void Worker::reload_config() {
  post([this] {
    if (auto c = project::load_config(root_)) cfg_ = std::move(*c);
    shop_.nodes.reset();  // its folders are named there
  });
}

void Worker::refresh_run() {
  post([this] {
    RunInfo info;
    info.known = true;
    auto cfg = project::load_config(root_);
    auto schema = project::load_schema(root_);
    if (!cfg || !schema) {
      info.error = !cfg ? cfg.error().str() : schema.error().str();
    } else {
      auto t = build::run_target(*schema, *cfg);
      info.shown = t.shown;
      info.run_command = cfg->run_command;
      info.generated = t.generated;
      info.error = t.error;
      info.candidates = build::program_candidates(root_, *cfg);
    }
    run_info_ = std::move(info);
  });
}

void Worker::apply_now(MakeEdit make) {
  change([this, make = std::move(make)] {
    auto s = project::load_schema(root_);
    if (!s) {
      message_ = s.error().str();
      return;
    }
    auto op = make(*s);
    if (!op) {
      message_ = op.error().message;
      return;
    }
    auto r = edit::apply_edit(root_, *op);
    if (!r) {
      message_ = r.error().message;
      return;
    }
    message_ = tr("applied: ") + r->title;
    undo_.push_back(std::move(*r));
    files_changed_ = true;
  });
}

void Worker::save_note(const std::string& rel_file, std::string text) {
  post([this, rel_file, text = std::move(text)] {
    auto r = base::write_file(root_ / rel_file, text);
    message_ = r ? tr("saved: ") + rel_file : r.error().message;
    files_changed_ = true;
  });
}

void Worker::link_notes(const std::string& src, const std::string& dst) {
  post([this, src, dst] {
    auto s = project::load_schema(root_);
    auto r = s ? edit::add_note_link(*s, src, dst) : VoidResult(std::unexpected(s.error()));
    message_ = r ? fmt::format(fmt::runtime(tr("link: {} -> {}")), src, dst) : r.error().message;
    files_changed_ = true;
  });
}

void Worker::unlink_notes(const std::string& src, const std::string& dst) {
  post([this, src, dst] {
    auto s = project::load_schema(root_);
    if (!s) {
      message_ = s.error().str();
      return;
    }
    auto r = edit::remove_note_link(*s, src, dst);
    message_ = r ? fmt::format(fmt::runtime(tr("links removed: {}")), *r) : r.error().message;
    files_changed_ = true;
  });
}

void Worker::retitle_note(const std::string& id, const std::string& title) {
  post([this, id, title] {
    auto s = project::load_schema(root_);
    if (!s) {
      message_ = s.error().str();
      return;
    }
    auto r = edit::retitle_note(*s, id, title);
    message_ = r ? fmt::format(fmt::runtime(tr("renamed: {} (links followed in {} notes)")), title, r->size()) : r.error().message;
    files_changed_ = true;
  });
}

void Worker::approve_proposal(const std::string& id) {
  post([this, id] {
    auto r = agents::approve_notes_proposal(root_, id);
    message_ = r ? std::string(base::trim(*r)) : r.error().message;
    files_changed_ = true;
  });
}

void Worker::reject_proposal(const std::string& id) {
  post([this, id] {
    auto r = agents::reject_notes_proposal(root_, id);
    message_ = r ? std::string(base::trim(*r)) : r.error().message;
    files_changed_ = true;
  });
}

void Worker::link_mention(const std::string& src, const std::string& dst) {
  post([this, src, dst] {
    auto s = project::load_schema(root_);
    if (!s) {
      message_ = s.error().str();
      return;
    }
    auto r = edit::link_mention(*s, src, dst);
    message_ = !r ? r.error().message : *r ? fmt::format(fmt::runtime(tr("link: {} -> {}")), src, dst) : tr("nothing to link any more");
    files_changed_ = true;
  });
}

// The reader has the promises as the code is; the word of the human is written there, what came of it is said here.
void Worker::confirm_guarantees(const std::string& part, const std::vector<std::string>& ids) {
  change([this, part, ids] {
    reader_->with_book([this, part, ids](const Result<std::shared_ptr<const guarantees::Book>>& book) {
      std::string said;
      if (!book) {
        said = book.error().message;
      } else if (const auto r = edit::Marks((*book)->schema(), (*book)->graph()).still_holds(part, ids, edit::Says::Human); !r) {
        said = r.error().message;
      } else {
        said = !r->problems.empty() ? base::join(r->problems, "; ") : tr("confirmed: ") + (ids.empty() ? part : part + " " + base::join(ids, " "));
      }
      post([this, said] {
        message_ = said;
        files_changed_ = true;
      });
    });
  });
}

void Worker::take_nodes(const std::vector<std::string>& nodes, const shop::TakeOptions& how) {
  from_library([nodes, how](const fs::path& root, const shop::Catalogue& c) { return shop::take(root, c, nodes, how, "human"); });
}

void Worker::tidy_library() {
  from_library([](const fs::path& root, const shop::Catalogue& c) { return shop::tidy(root, c, "human"); });
}

void Worker::pack_block(const std::string& id) {
  change([this, id] {
    const auto r = shop::pack(root_, id, shop::own_blocks(), shop::open_shop(root_, cfg_));
    packed_.node = r ? r->node : std::string();
    packed_.error = r ? std::string() : r.error().message;
    ++packed_.count;
    message_ = r ? fmt::format(fmt::runtime(tr("{} is among your own blocks now")), r->node) : packed_.error;
    if (r) shop_.nodes = std::make_shared<const shop::Catalogue>(shop::open_shop(root_, cfg_));
    files_changed_ = true;
  });
}

void Worker::from_library(std::function<Result<shop::Taken>(const fs::path&, const shop::Catalogue&)> asks) {
  change([this, asks = std::move(asks)] {
    const auto r = asks(root_, shop_.nodes ? *shop_.nodes : shop::open_shop(root_, cfg_));
    took_.change = r ? r->change.id : std::string();
    took_.error = r ? std::string() : r.error().message;
    ++took_.count;
    message_ = r ? fmt::format(fmt::runtime(tr("{} waits for your approval")), took_.change) : took_.error;
    files_changed_ = true;
  });
}

// What the page of the shop shows; the shop is read once, when somebody opens its page.
void Worker::refresh_shop(bool open, const project::Schema* s) {
  if (open && !shop_.nodes) shop_.nodes = std::make_shared<const shop::Catalogue>(shop::open_shop(root_, cfg_));
  if (!shop_.nodes || s == nullptr) return;
  shop_.taken.clear();
  shop_.languages.clear();
  shop_.imported = false;
  shop_.news = shop::news(s->blocks, *shop_.nodes);
  shop_.idle = shop::idle(*s, *shop_.nodes);
  shop_.open = project::is_auto_lang(s->project);
  if (!shop_.open) {
    for (const auto* l : project::project_languages(s->project)) shop_.languages.push_back(l->id);
  }
  for (const auto& b : s->blocks) {
    shop_.imported = shop_.imported || b.external();
    const auto from = b.from_shop();
    if (!from) continue;
    const bool only = from->lang.empty() && shop_.languages.size() == 1;  // the card need not say it
    shop_.taken.emplace(from->node, TakenNode{.block = b.id, .language = only ? shop_.languages.front() : from->lang, .base = from->base});
  }
}

void Worker::stop_run(const fs::path& journal) {
  post([this, journal] {
    auto r = models::request_stop(root_, journal);
    message_ = r ? tr("stop requested: ") + journal.filename().string() : r.error().message;
  });
}

void Worker::save_cleared(Cleared c) {
  post([this, c = std::move(c)] {
    if (auto r = gui::save_cleared(root_, c); !r) message_ = r.error().message;
  });
}

void Worker::approve_change(const std::string& id) {
  change([this, id] {
    auto e = agents::Engine::create(root_, cfg_);
    if (!e) {
      message_ = e.error().message;
      return;
    }
    auto r = (*e)->approve(id);
    message_ = r ? id + " " + tr("approved") : r.error().message;
    files_changed_ = true;
  });
}

void Worker::reject_change(const std::string& id) {
  change([this, id] {
    edit::ChangeStore store(root_);
    auto r = store.set_status(id, "rejected");
    message_ = r ? id + " " + tr("rejected") : r.error().message;
    files_changed_ = true;
  });
}

void Worker::check_done(const fs::path& karkas) {
  change([this, karkas] {
    if (check_) return;
    check_error_.clear();
    check_ = std::make_unique<Check>();
    check_->thread = std::thread([this, karkas, c = check_.get()] {
      base::RunOptions o;
      o.argv = {karkas.string(), "-C", root_.string(), "done"};
      o.cwd = root_;
      o.timeout = std::chrono::milliseconds(0);
      o.clean_env = false;  // as somebody would type it
      o.stop = [c] { return c->stop.load(); };
      const auto began = base::unix_now();
      const auto r = base::run(o);
      std::string error;
      if (!r) error = r.error().message;
      else if (const auto d = build::last_done(root_); !d || !d->checked || d->at < began) error = std::string(base::trim(r->output));  // it could not be made
      post([this, error = std::move(error)] {
        check_.reset();
        check_error_ = error;
        files_changed_ = true;
      });
    });
  });
}

void Worker::accept_border(const std::string& block) {
  change([this, block] {
    if (const auto ok = build::accept_border(root_, block); !ok) check_error_ = ok.error().message;
    else check_error_.clear();
  });
}

void Worker::look_back(const std::string& snapshot) {
  post([this, snapshot] {
    back_ = {.id = snapshot, .lost = {}, .error = {}};
    if (auto c = edit::changed_since(root_, snapshot)) back_.lost = std::move(*c);
    else back_.error = c.error().message;
  });
}

void Worker::go_back(const std::string& snapshot) {
  change([this, snapshot] {
    back_ = {};
    if (check_) {
      message_ = tr("The project is being checked: go back when that has ended");
      return;
    }
    const auto r = edit::restore(root_, snapshot);
    if (r) {
      undo_.clear();  // they were made in what is no longer there
      pending_.reset();
      message_ = fmt::format(fmt::runtime(tr("The project is as it was at {}. What was there is kept as {}")), r->from, r->before);
    } else {
      message_ = r.error().message;
    }
    files_changed_ = true;
  });
}

void Worker::save_ticket(const std::string& id, const std::string& text) {
  change([this, id, text] {
    auto r = project::TicketStore(root_).edit_by_human(id, text);
    if (r) {
      ticket_edit_error_.clear();
      ++ticket_edit_saved_;
      message_ = id + " " + tr("saved");
    } else {
      ticket_edit_error_ = r.error().message;
    }
    files_changed_ = true;
  });
}

void Worker::edit_change(const std::string& id, const std::string& diff_text) {
  change([this, id, diff_text] {
    edit::ChangeStore store(root_);
    auto c = store.load(id);
    if (!c) {
      message_ = c.error().message;
      return;
    }
    if (c->status.value != "pending") {
      message_ = id + ": " + tr("only a pending change can be edited");
      return;
    }
    if (auto ok = edit::check_proposal(root_, diff_text); !ok) {
      message_ = id + ": " + ok.error().message;
      return;
    }
    auto d = edit::parse_diff(diff_text);
    if (!d) {
      message_ = d.error().message;
      return;
    }
    c->diff = std::move(*d);
    auto w = base::write_file(store.file(id), project::write_change(*c));
    message_ = w ? id + " " + tr("saved") : w.error().message;
    files_changed_ = true;
  });
}

std::uint64_t Worker::save_positions(const std::string& view, std::map<std::string, layout::Pos> pos) {
  return post([this, view, pos = std::move(pos)] {
    layout::LayoutStore store(root_);
    if (auto r = store.save_manual(view, pos); !r) message_ = r.error().message;
  });
}

void Worker::open_in_editor(const std::string& rel_file, int line) {
  post([this, rel_file, line] {
    auto path = root_ / rel_file;
    const auto abs = path.make_preferred().string();
    const int ln = std::max(line, 1);
    const auto command = base::editor_command(cfg_.editor_command);
    if (command.empty()) {
      message_ = tr("no text editor found: set editor_command in karkas.toml, [gui]");
      return;
    }
    std::string display = base::replace_all(base::replace_all(command, "{file}", abs), "{line}", std::to_string(ln));
    // Detached: the GUI never waits and leaves no zombie (14.7); the path never goes through a shell unless the
    // command itself is written for one.
    bool ok = false;
#ifndef _WIN32
    if (command.find_first_of("|&;<>()$`\\\n") != std::string::npos) {
      std::string quoted = "'" + base::replace_all(abs, "'", "'\\''") + "'";
      display = base::replace_all(base::replace_all(command, "{file}", quoted), "{line}", std::to_string(ln));
      ok = base::spawn_detached({"/bin/sh", "-c", display});
    } else
#endif
      ok = base::spawn_detached(base::expand_editor_argv(command, abs, ln));
    message_ = (ok ? tr("editor: ") : tr("cannot start the editor: ")) + display;
  });
}

namespace {

// What a change does to the schema, for drawing it before approval (ADR 0021).
ChangeGhost change_ghost(const fs::path& root, const project::Change& c) {
  ChangeGhost g;
  g.id = c.id;
  auto schema = project::load_schema(root);
  if (!schema) {
    g.error = schema.error().message;
    return g;
  }
  if (c.status.value != "pending") {
    // A decided change is in the cards already (or never will be): only its blocks are shown.
    std::set<std::string> ids;
    for (const auto& d : c.diff) {
      if (d.text.starts_with("@block ")) ids.insert(std::string(base::trim(std::string_view(d.text).substr(7))));
    }
    for (const auto& id : ids) {
      if (schema->find(id) != nullptr) g.touched.push_back(id);
    }
    std::string scope;
    bool first = true;
    for (const auto& id : g.touched) {
      std::string parent = project::parent_id(id);
      if (first) {
        scope = parent;
        first = false;
        continue;
      }
      while (!scope.empty() && !(parent == scope || parent.starts_with(scope + "."))) scope = project::parent_id(scope);
    }
    g.scope = scope;
    std::set<std::string> expand;
    for (const auto& id : g.touched) {
      for (std::string x = project::parent_id(id); !x.empty() && x != scope; x = project::parent_id(x)) expand.insert(x);
    }
    g.expand.assign(expand.begin(), expand.end());
    return g;
  }
  auto cards = edit::cards_after(root, c.diff);
  if (!cards) {
    g.error = cards.error().message;
    return g;
  }
  using LinkT = std::tuple<std::string, std::string, std::string, std::string, std::string>;
  auto dir_name = [](project::PortDir d) { return d == project::PortDir::In ? "in" : d == project::PortDir::Out ? "out" : "fn"; };
  auto ports_of = [&](const project::Block& b) {
    std::set<std::pair<std::string, std::string>> out;
    for (const auto& p : b.ports) out.insert({dir_name(p.dir), p.name});
    return out;
  };
  auto links_of = [](const project::Block& b) {
    std::set<LinkT> out;
    for (const auto& p : b.ports) {
      if (p.dir == project::PortDir::In && p.from) {
        out.insert({p.link == project::LinkKind::Event ? "event" : "data", p.from->block, p.from->port, b.id, p.name});
      }
    }
    for (const auto& cl : b.calls) out.insert({"call", b.id, "", cl.target.block, cl.target.port});
    for (const auto& u : b.uses) out.insert({"use", b.id, "", u.target, ""});
    return out;
  };
  std::vector<std::string> involved;
  for (const auto& [id, text] : *cards) {
    const auto* old = schema->find(id);
    if (text.empty()) {  // removed card
      if (old != nullptr) g.touched.push_back(id);
      involved.push_back(id);
      continue;
    }
    auto nb = project::parse_block_text(text, id + "/block.ksl");
    if (!nb) continue;
    involved.push_back(id);
    std::set<std::pair<std::string, std::string>> before;
    std::set<LinkT> links_before;
    if (old == nullptr) {
      GhostBlock gb{id, nb->kind_text.value, nb->purpose.value, {}};
      for (const auto& [d, n] : ports_of(*nb)) gb.ports.push_back({id, n, d, true});
      g.blocks.push_back(std::move(gb));
    } else {
      g.touched.push_back(id);
      before = ports_of(*old);
      links_before = links_of(*old);
      auto after = ports_of(*nb);
      for (const auto& [d, n] : after) {
        if (!before.contains({d, n})) g.ports.push_back({id, n, d, true});
      }
      for (const auto& [d, n] : before) {
        if (!after.contains({d, n})) g.ports.push_back({id, n, d, false});
      }
    }
    auto links_after = links_of(*nb);
    for (const auto& l : links_after) {
      if (!links_before.contains(l)) g.links.push_back({std::get<0>(l), std::get<1>(l), std::get<2>(l), std::get<3>(l), std::get<4>(l), true});
    }
    for (const auto& l : links_before) {
      if (!links_after.contains(l)) g.links.push_back({std::get<0>(l), std::get<1>(l), std::get<2>(l), std::get<3>(l), std::get<4>(l), false});
    }
  }
  for (const auto& l : g.links) {
    involved.push_back(l.src_block);
    involved.push_back(l.dst_block);
  }
  // The level: the deepest group that holds every block involved; groups below it on the way
  // to an involved block open in place, so the blocks themselves are on the canvas.
  std::string scope;
  bool first = true;
  for (const auto& id : involved) {
    std::string parent = project::parent_id(id);
    if (first) {
      scope = parent;
      first = false;
      continue;
    }
    while (!scope.empty() && !(parent == scope || parent.starts_with(scope + "."))) scope = project::parent_id(scope);
  }
  g.scope = scope;
  std::set<std::string> expand;
  for (const auto& id : involved) {
    for (std::string x = project::parent_id(id); !x.empty() && x != scope; x = project::parent_id(x)) {
      if (const auto* b = schema->find(x); b != nullptr && b->kind == project::BlockKind::Group) expand.insert(x);
    }
  }
  g.expand.assign(expand.begin(), expand.end());
  std::sort(g.touched.begin(), g.touched.end());
  g.touched.erase(std::unique(g.touched.begin(), g.touched.end()), g.touched.end());
  return g;
}

}  // namespace

namespace {

// Opens a folder, a file or an address with the desktop's program, detached (the GUI never waits for it);
// false when it cannot start (xdg-open; Windows: ShellExecute).
bool open_detached(const std::string& target) { return base::open_with_desktop(target); }

}  // namespace

void Worker::open_folder(const std::string& rel_dir) {
  post([this, rel_dir] {
    auto dir = rel_dir.empty() ? root_ : root_ / rel_dir;
    message_ = open_detached(dir.string()) ? tr("folder: ") + dir.string() : tr("cannot open the folder: ") + dir.string();
  });
}

void Worker::open_block_folder(const std::string& block) {
  post([this, block] {
    std::string rel;
    if (auto s = project::load_schema(root_)) {
      if (const auto* b = s->find(block)) {
        rel = b->dir;
        if (const auto folders = b->folders(); !folders.empty()) rel = folders.front();
        else if (const auto files = b->file_list(); !files.empty()) rel = fs::path(files.front()).parent_path().generic_string();
      }
    }
    auto dir = root_ / rel;
    message_ = open_detached(dir.string()) ? tr("folder: ") + dir.string() : tr("cannot open the folder: ") + dir.string();
  });
}

namespace {

#ifndef _WIN32
// What a program printed: run without a shell, stderr dropped, killed after `timeout_ms`.
struct Captured {
  bool started = false;  // the program was found
  bool ok = false;       // and ended with 0 in time
  std::string out;
};
Captured capture(const std::vector<std::string>& args, int timeout_ms) {
  Captured r;
  int fds[2];
  if (pipe(fds) != 0) return r;
  posix_spawn_file_actions_t fa;
  posix_spawn_file_actions_init(&fa);
  posix_spawn_file_actions_adddup2(&fa, fds[1], STDOUT_FILENO);
  posix_spawn_file_actions_addclose(&fa, fds[0]);
  posix_spawn_file_actions_addopen(&fa, STDERR_FILENO, "/dev/null", O_WRONLY, 0);
  std::vector<char*> argv;
  for (const auto& a : args) argv.push_back(const_cast<char*>(a.c_str()));
  argv.push_back(nullptr);
  pid_t pid = 0;
  int rc = posix_spawnp(&pid, argv[0], &fa, nullptr, argv.data(), environ);
  posix_spawn_file_actions_destroy(&fa);
  close(fds[1]);
  if (rc != 0) {
    close(fds[0]);
    return r;
  }
  r.started = true;
  constexpr std::size_t kMaxBytes = 64ull * 1024 * 1024;
  auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
  bool cut = false;
  std::vector<char> buf(1 << 16);
  while (true) {
    auto left = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now()).count();
    if (left <= 0) {
      cut = true;
      break;
    }
    pollfd pfd{fds[0], POLLIN, 0};
    int pr = ::poll(&pfd, 1, static_cast<int>(left));
    if (pr < 0 && errno == EINTR) continue;
    if (pr <= 0) {
      cut = pr == 0;
      break;
    }
    auto n = read(fds[0], buf.data(), buf.size());
    if (n <= 0) break;
    r.out.append(buf.data(), static_cast<std::size_t>(n));
    if (r.out.size() > kMaxBytes) {
      cut = true;
      break;
    }
  }
  close(fds[0]);
  if (cut) ::kill(pid, SIGKILL);
  int status = 0;
  waitpid(pid, &status, 0);
  r.ok = !cut && WIFEXITED(status) && WEXITSTATUS(status) == 0;
  return r;
}
#endif

// A file name not taken in `dir`: "name.ext", else "name-2.ext", "name-3.ext" ...
fs::path free_name(const fs::path& dir, const std::string& stem, const std::string& ext) {
  std::error_code ec;
  fs::path p = dir / (stem + ext);
  for (int n = 2; fs::exists(p, ec); ++n) p = dir / (stem + "-" + std::to_string(n) + ext);
  return p;
}

bool same_bytes(const fs::path& a, const fs::path& b) {
  std::error_code ec;
  if (fs::file_size(a, ec) != fs::file_size(b, ec) || ec) return false;
  auto x = base::read_file(a);
  auto y = base::read_file(b);
  return x && y && *x == *y;
}

// A Markdown link to `rel` (from the note's folder): ![stem](rel) for an image, [name](rel) for another
// file; a path with spaces or brackets goes between < and >.
std::string md_link(const fs::path& file, const std::string& rel) {
  bool image = base::md::is_image_file(file.filename().string());
  std::string text = image ? file.stem().string() : file.filename().string();
  std::erase_if(text, [](char c) { return c == '[' || c == ']' || c == '|'; });
  bool plain = rel.find_first_of(" ()<>") == std::string::npos;
  return std::string(image ? "!" : "") + "[" + text + "](" + (plain ? rel : "<" + rel + ">") + ")";
}

}  // namespace

void Worker::push_insert(const std::string& note_file, std::string text) {
  inserts_.push_back(NoteInsert{++insert_id_, note_file, std::move(text)});
  if (inserts_.size() > 16) inserts_.erase(inserts_.begin());
  files_changed_ = true;  // a new file, and the model carries the insert
}

void Worker::say(std::string message) {
  post([this, message = std::move(message)] { message_ = message; });
}

void Worker::attach_files(const std::string& note_file, std::vector<std::string> paths) {
  post([this, note_file, paths = std::move(paths)] {
    const fs::path note_dir = (root_ / note_file).parent_path();
    std::vector<std::string> links;
    for (const auto& p : paths) {
      std::error_code ec;
      fs::path src = fs::path(p).lexically_normal();
      if (!fs::is_regular_file(src, ec)) {
        message_ = tr("not a file: ") + p;
        continue;
      }
      fs::path target = src;
      if (!base::is_within(root_, src)) {  // from outside the project: a copy next to the note
        bool image = base::md::is_image_file(src.filename().string());
        fs::path dir = note_dir / (image ? "images" : "files");
        fs::create_directories(dir, ec);
        target = dir / src.filename();
        if (!(fs::exists(target, ec) && same_bytes(src, target))) {
          target = free_name(dir, src.stem().string(), src.extension().string());
          fs::copy_file(src, target, ec);
          if (ec) {
            message_ = tr("cannot copy: ") + p + ": " + ec.message();
            continue;
          }
        }
      }
      links.push_back(md_link(src, fs::relative(target, note_dir, ec).generic_string()));
    }
    if (links.empty()) return;
    message_ = fmt::format(fmt::runtime(tr("added to the note: {}")), links.size());
    push_insert(note_file, base::join(links, "\n"));
  });
}

#ifdef _WIN32
namespace {
// The image on the Windows clipboard as a file's bytes and extension: the "PNG" format browsers and screenshot
// tools put there, else the bitmap (CF_DIB) written as PNG. Empty when there is none.
std::pair<std::string, std::string> clipboard_image() {
  std::pair<std::string, std::string> r;
  if (!::OpenClipboard(nullptr)) return r;
  if (UINT png = ::RegisterClipboardFormatW(L"PNG"); png != 0 && ::IsClipboardFormatAvailable(png)) {
    if (HANDLE h = ::GetClipboardData(png)) {
      if (const void* p = ::GlobalLock(h)) {
        r = {std::string(static_cast<const char*>(p), ::GlobalSize(h)), ".png"};
        ::GlobalUnlock(h);
      }
    }
  }
  if (r.first.empty() && ::IsClipboardFormatAvailable(CF_DIB)) {
    if (HANDLE h = ::GetClipboardData(CF_DIB)) {
      const auto* bi = static_cast<const BITMAPINFOHEADER*>(::GlobalLock(h));
      if (bi != nullptr && (bi->biBitCount == 32 || bi->biBitCount == 24) &&
          (bi->biCompression == BI_RGB || bi->biCompression == BI_BITFIELDS)) {
        const int w = bi->biWidth;
        const int h_abs = bi->biHeight < 0 ? -bi->biHeight : bi->biHeight;
        const bool bottom_up = bi->biHeight > 0;
        const int bpp = bi->biBitCount / 8;
        const std::size_t stride = (static_cast<std::size_t>(w) * bpp + 3) & ~std::size_t{3};
        const auto* bits = reinterpret_cast<const std::uint8_t*>(bi) + bi->biSize +
                           (bi->biCompression == BI_BITFIELDS && bi->biSize == sizeof(BITMAPINFOHEADER) ? 12 : 0);
        std::vector<std::uint8_t> rgba(static_cast<std::size_t>(w) * h_abs * 4);
        bool any_alpha = false;
        for (int y = 0; y < h_abs; ++y) {
          const auto* row = bits + stride * static_cast<std::size_t>(bottom_up ? h_abs - 1 - y : y);
          for (int x = 0; x < w; ++x) {
            auto* o = &rgba[(static_cast<std::size_t>(y) * w + x) * 4];
            o[0] = row[x * bpp + 2];
            o[1] = row[x * bpp + 1];
            o[2] = row[x * bpp + 0];
            o[3] = bpp == 4 ? row[x * bpp + 3] : 255;
            any_alpha = any_alpha || o[3] != 0;
          }
        }
        if (!any_alpha) {
          for (std::size_t i = 3; i < rgba.size(); i += 4) rgba[i] = 255;  // 32-bit bitmaps without alpha
        }
        auto tmp = fs::temp_directory_path() / fmt::format("karkas-paste-{}.png", base::current_pid());
        if (w > 0 && h_abs > 0 && write_png(tmp.string(), w, h_abs, rgba)) {
          if (auto bytes = base::read_file(tmp)) r = {*bytes, ".png"};
          std::error_code ec;
          fs::remove(tmp, ec);
        }
      }
      if (bi != nullptr) ::GlobalUnlock(h);
    }
  }
  ::CloseClipboard();
  return r;
}
}  // namespace
#endif

void Worker::paste_image(const std::string& note_file) {
  post([this, note_file] {
#ifdef _WIN32
    auto [bytes, ext] = clipboard_image();
    if (bytes.empty()) {
      message_ = tr("no image in the clipboard");
      return;
    }
    std::tm tm = base::local_tm(std::time(nullptr));
    char stamp[32];
    std::strftime(stamp, sizeof stamp, "paste-%Y%m%d-%H%M%S", &tm);
    const fs::path note_dir = (root_ / note_file).parent_path();
    std::error_code ec;
    fs::create_directories(note_dir / "images", ec);
    auto target = free_name(note_dir / "images", stamp, ext);
    if (auto w = base::write_file(target, bytes); !w) {
      message_ = w.error().message;
      return;
    }
    message_ = tr("image pasted: ") + base::rel_str(root_, target);
    push_insert(note_file, md_link(target, fs::relative(target, note_dir, ec).generic_string()));
#else
    const char* wl = std::getenv("WAYLAND_DISPLAY");
    const bool wayland = wl != nullptr && *wl != '\0';
    auto types = capture(wayland ? std::vector<std::string>{"wl-paste", "--list-types"}
                                 : std::vector<std::string>{"xclip", "-selection", "clipboard", "-t", "TARGETS", "-o"},
                         3000);
    if (!types.started) {
      message_ = wayland ? tr("install wl-clipboard to paste")
                         : tr("install xclip to paste");
      return;
    }
    auto lines = base::split(types.out, '\n');
    static const std::pair<const char*, const char*> kTypes[] = {{"image/png", ".png"}, {"image/jpeg", ".jpg"}, {"image/gif", ".gif"}, {"image/bmp", ".bmp"}};
    for (const auto& [mime, ext] : kTypes) {
      if (std::none_of(lines.begin(), lines.end(), [&](const std::string& l) { return base::trim(l) == mime; })) continue;
      auto data = capture(wayland ? std::vector<std::string>{"wl-paste", "--no-newline", "--type", mime}
                                  : std::vector<std::string>{"xclip", "-selection", "clipboard", "-t", mime, "-o"},
                          5000);
      if (!data.ok || data.out.empty()) continue;
      std::time_t now = std::time(nullptr);
      std::tm tm = base::local_tm(now);
      char stamp[32];
      std::strftime(stamp, sizeof stamp, "paste-%Y%m%d-%H%M%S", &tm);
      const fs::path note_dir = (root_ / note_file).parent_path();
      std::error_code ec;
      fs::create_directories(note_dir / "images", ec);
      auto target = free_name(note_dir / "images", stamp, ext);
      if (auto w = base::write_file(target, data.out); !w) {
        message_ = w.error().message;
        return;
      }
      message_ = tr("image pasted: ") + base::rel_str(root_, target);
      push_insert(note_file, md_link(target, fs::relative(target, note_dir, ec).generic_string()));
      return;
    }
    message_ = tr("no image in the clipboard");
#endif
  });
}

void Worker::open_link(const std::string& from_file, const std::string& href) {
  post([this, from_file, href] {
    std::string target;
    if (base::md::is_url(href)) {
      auto l = base::to_lower(href);
      if (!l.starts_with("http://") && !l.starts_with("https://") && !l.starts_with("mailto:") && !l.starts_with("www.")) {
        message_ = tr("not opened (only web and mail addresses): ") + href;
        return;
      }
      target = l.starts_with("www.") ? "https://" + href : href;
    } else {
      auto dest = base::md::percent_decode(href.substr(0, href.find_first_of("#?")));
      if (dest.empty()) return;
      fs::path p = dest.starts_with('/') ? root_ / dest.substr(1) : root_ / fs::path(from_file).parent_path() / dest;
      target = p.lexically_normal().string();
      std::error_code ec;
      if (!fs::exists(target, ec)) {
        message_ = tr("no such file: ") + target;
        return;
      }
    }
    message_ = open_detached(target) ? tr("opened: ") + target : tr("cannot open: ") + target;
  });
}

// What the jobs came to so far.
Outcome Worker::outcome(std::uint64_t reading) {
  Outcome o;
  if (pending_) {
    if (preview_of_ != reading) preview_ = edit::preview_edit(root_, *pending_);
    preview_of_ = reading;
    o.has_pending = true;
    o.pending_title = pending_->title;
    o.pending_preview = preview_;
  }
  o.pending_error = pending_error_;
  o.can_undo = !undo_.empty();
  o.message = message_;
  o.ticket_edit_error = ticket_edit_error_;
  o.ticket_edit_saved = ticket_edit_saved_;
  o.run = run_info_;
  o.note_inserts = inserts_;
  o.took = took_;
  o.packed = packed_;
  o.checking = check_ != nullptr;
  o.check_error = check_error_;
  o.back = back_;
  return o;
}

namespace {

// What is known of the project, whatever level is shown.
void show_project(Model& m, const Reading& r) {
  m.snap = r.snap;
  m.schema = r.schema;
  m.boxes = r.boxes;
  m.tickets = r.tickets;
  m.reading = r.asked;
  m.runs = r.runs;
  m.changes = r.changes;
  m.work = r.work;
  m.notes = r.notes;
  m.note_texts = r.note_texts;
  m.proposals = r.proposals;
  m.index_ms = r.index_ms;
}

// The code of a block, relative to the root: its folder, and what the card of an imported one names (its code lives elsewhere).
std::vector<std::string> code_files(const fs::path& root, const std::string& dir, const std::string& card_text) {
  std::vector<std::string> files;
  std::error_code ec;
  for (auto it = fs::recursive_directory_iterator(root / dir, fs::directory_options::skip_permission_denied, ec); it != fs::recursive_directory_iterator(); it.increment(ec)) {
    if (ec) break;
    if (it->is_regular_file(ec) && project::is_code_file(it->path())) files.push_back(base::rel_str(root, it->path()));
  }
  if (const auto card = project::parse_block_text(card_text, dir + "/block.ksl"); card && card->external()) {
    for (const auto& f : card->file_list()) files.push_back(f);
  }
  std::ranges::sort(files);
  return files;
}

// What is selected and open, as it is on the disk now.
void show_files(Model& m, const fs::path& root) {
  const auto& req = m.req;
  if (const auto* b = m.snap ? m.snap->block(req.selected) : nullptr) {
    m.card_text = base::read_file(root / b->dir / "block.ksl").value_or("");
    if (b->kind != "group") m.files = code_files(root, b->dir, m.card_text);
  }
  if (!req.open_file.empty()) {
    std::error_code ec;
    const bool unwritten = m.notes && !fs::exists(root / req.open_file, ec);  // a note not written yet has no file: its text is empty (ADR 0038)
    m.code_text = unwritten ? std::string() : base::read_file(root / req.open_file).value_or("(cannot read)");
  }
  if (!req.ticket.empty()) m.ticket_text = base::read_file(root / ".karkas" / "tickets" / (req.ticket + ".ksl")).value_or("");
}

bool same_runs(const std::vector<models::ActiveRun>& a, const std::vector<models::ActiveRun>& b) {
  return std::ranges::equal(a, b, {}, &models::ActiveRun::journal, &models::ActiveRun::journal);
}

}  // namespace

// The change that is chosen, worked out once for a reading: its cards before and after, and what it does to the schema.
void Worker::show_change(Model& m, const std::shared_ptr<const Reading>& r) {
  const auto& id = m.req.change;
  if (id.empty()) return;
  if (id.starts_with("N-")) {
    for (const auto& p : m.proposals) {
      if (p.id == id) m.proposal_preview = agents::notes_proposal_preview(root_, p);
    }
    return;
  }
  if (chosen_.of != r || chosen_.id != id) {
    chosen_ = Chosen();
    chosen_.of = r;
    chosen_.id = id;
    if (const auto c = std::ranges::find(m.changes, id, &project::Change::id); c != m.changes.end()) {
      chosen_.cards = edit::preview_diff(root_, c->diff);
      chosen_.preview = project::write_change(*c) + "\n" + chosen_.cards;
      chosen_.ghost = change_ghost(root_, *c);
    }
  }
  m.change_cards = chosen_.cards;
  m.change_preview = chosen_.preview;
  m.ghost = chosen_.ghost;
}

// Links to suggest for the selected note, worked out once for a reading.
void Worker::show_mentions(Model& m, const std::shared_ptr<const Reading>& r) {
  if (!m.notes || !r->schema) return;
  if (mentions_of_ != r || mentions_for_ != m.req.selected) {
    mentions_.clear();
    mentions_of_ = r;
    mentions_for_ = m.req.selected;
    if (!mentions_for_.empty()) {
      mentions_ = edit::unlinked_mentions(*r->schema, mentions_for_);
      const auto of = edit::mentions_of(*r->schema, mentions_for_);
      mentions_.insert(mentions_.end(), of.begin(), of.end());
    }
  }
  m.mentions = mentions_;
}

// What the parts of the selected block promise, from the promises as they were read last.
void Worker::show_formulas(Model& m, const std::shared_ptr<const guarantees::Book>& book, bool come) {
  const auto scope = m.snap && m.snap->block(m.req.selected) != nullptr ? m.req.selected : std::string();
  if (!book) sheet_.reset();
  else if (!sheet_ || sheet_of_ != book || sheet_->scope != scope) sheet_ = std::make_shared<guarantees::Sheet>(guarantees::sheet_of(*book, scope));
  sheet_of_ = book;
  m.formulas = sheet_;
  m.formulas_come = come;
}

// The project is read by a thread of its own (docs/adr/0101): a request is answered at once with what is known. What a job wrote is
// shown together with what the job says about it, by the first reading after it.
void Worker::loop() {
  Reader reader(root_, [this] {
    {
      std::lock_guard lk(mu_);
      news_ = true;
    }
    cv_.notify_all();
  });
  reader_ = &reader;
  analysis::Watcher watcher;
  (void)watcher.start(root_, [this] { reindex(); });
  const auto engine = layout::default_engine();
  const layout::LayoutStore store(root_);
  std::shared_ptr<const Reading> reading;  // the one that is shown
  Outcome outcome;
  std::uint64_t asked = 0;      // the last reading asked for
  std::uint64_t jobs_need = 0;  // the first one that knows what the jobs did
  std::uint64_t jobs_done = 0;
  WorkProfile profile;
  auto stamp = work_stamp(root_);
  while (true) {
    Request req;
    std::deque<std::function<void()>> jobs;
    bool woke = false;
    bool show = false;
    {
      std::unique_lock lk(mu_);
      woke = cv_.wait_for(lk, std::chrono::seconds(2), [&] { return stop_ || dirty_ || news_ || files_changed_ || !jobs_.empty(); });
      if (stop_) break;
      show = dirty_ || news_ || !woke;
      dirty_ = news_ = false;
      req = req_;
      jobs.swap(jobs_);
    }
    if (const auto now = work_stamp(root_); !woke && reading && reading->tool && now != stamp) {
      stamp = now;
      reader.read(++asked);
      continue;
    }
    // Timer tick: only the "agent working" markers can change without a file event the watcher sees (14.8).
    if (!woke && (!reading || same_runs(models::active_runs(root_), active_))) continue;
    for (auto& j : jobs) j();
    jobs_done += jobs.size();
    bool changed = false;
    {
      std::lock_guard lk(mu_);
      changed = std::exchange(files_changed_, false);
    }
    if (changed) reader.read(++asked);
    if (changed && !jobs.empty()) jobs_need = asked;
    if (!show && (changed || jobs.empty())) continue;  // the reading says when there is something to show
    profile.start();
    const auto known = reader.latest();
    if (known.reading && known.reading->asked >= jobs_need) {
      if (reading != known.reading && !known.reading->error.empty()) message_ = known.reading->error;
      reading = known.reading;
      outcome = this->outcome(reading->asked);
    }
    if (!reading) continue;
    auto m = std::make_shared<Model>();
    static_cast<Outcome&>(*m) = outcome;
    m->req = req;
    m->engine = engine->name();
    m->jobs = jobs_done;
    m->settled = reading->asked == asked;
    show_project(*m, *reading);
    profile.mark("project");
    show_change(*m, reading);  // a new block needs a place in the level
    profile.mark("change");
    if (m->snap) lay_out(*m, store, *engine);
    profile.mark("level");
    show_files(*m, root_);
    profile.mark("files");
    show_formulas(*m, known.book, known.book_comes);
    profile.mark("promises");
    refresh_shop(req.shop, reading->schema.get());
    m->shop = shop_;
    profile.mark("shop");
    reader.describe(req.agent_view ? req.selected : std::string());
    if (req.agent_view && known.seen_block == req.selected) m->view_text = known.seen_text;
    show_mentions(*m, reading);
    active_ = models::active_runs(root_);
    m->active = active_;
    std::erase_if(m->active, [](const models::ActiveRun& r) { return r.role == "assistant"; });  // it talks in the chat, it is none of those at work
    m->serial = ++serial_;
    profile.done("model of '" + req.scope + "' ('" + req.selected + "' selected)");
    {
      std::lock_guard lk(mu_);
      model_ = std::move(m);
    }
    if (wake_) wake_();
  }
  watcher.stop();
  reader_ = nullptr;
}

}  // namespace kk::gui
