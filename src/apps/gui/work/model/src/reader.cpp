#include "reader.hpp"

#include <chrono>
#include <optional>
#include <utility>

#include "kk/analysis/folders.hpp"
#include "kk/analysis/index.hpp"
#include "kk/analysis/views.hpp"
#include "kk/base/markdown.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/text.hpp"
#include "kk/edit/changes.hpp"
#include "kk/guarantees/change.hpp"
#include "kk/project/config.hpp"
#include "kk/project/notes.hpp"
#include "kk/project/tickets.hpp"
#include "work_profile.hpp"

namespace kk::gui {

namespace {

// The text of every note, with its first lines for the schema.
std::shared_ptr<const std::map<std::string, NoteText>> read_notes(const project::Schema& s) {
  constexpr std::size_t kPreviewLines = 12;
  auto texts = std::make_shared<std::map<std::string, NoteText>>();
  for (const auto& b : s.blocks) {
    const auto file = project::note_file(b);
    if (file.empty()) continue;
    NoteText n;
    n.file = file;
    n.text = base::read_file(s.root / file).value_or("");
    n.markdown = base::md::is_markdown_file(file);
    if (n.markdown) {
      n.preview = base::md::plain_lines(n.text, kPreviewLines);
      n.doc = std::make_shared<const std::vector<base::md::Block>>(base::md::parse(n.text));
    } else {
      for (const auto& l : base::split(n.text, '\n')) {
        if (n.preview.size() >= kPreviewLines) break;
        if (!base::trim(l).empty()) n.preview.emplace_back(base::trim(l));
      }
    }
    (*texts)[b.id] = std::move(n);
  }
  return texts;
}

std::shared_ptr<const TicketOrder> order_of(const fs::path& root, const project::Schema* s) {
  auto out = std::make_shared<TicketOrder>();
  if (const auto all = project::TicketStore(root).list()) {
    const auto g = project::ticket_graph(*all, s);
    out->ready = static_cast<int>(g.ready.size());
    for (const auto& [id, needs] : g.waiting) out->waits_for[id] = base::join(needs, ", ");
  }
  return out;
}

// How much code nobody has cut there is, and where it lies.
std::shared_ptr<const Boxes> boxes_of(analysis::Index& index, const project::Schema& s) {
  auto out = std::make_shared<Boxes>();
  for (const auto& b : s.blocks) {
    if (b.box == project::Box::None) continue;
    auto& x = (*out)[b.id];
    x.closed = b.box == project::Box::Closed;
    x.folders = analysis::folders_of(index, b.id);
    for (const auto& f : x.folders) {
      x.files += f.files;
      x.lines += f.lines;
    }
    if (x.closed) x.folders.clear();
  }
  return out;
}

}  // namespace

struct Reader::Own {
  std::unique_ptr<analysis::ICodeAnalyzer> analyzer = guarantees::code_analyzer();
  std::unique_ptr<analysis::Index> index;
  std::string no_index;                      // why there is none
  std::uint64_t read = 0;                    // the last question answered
  std::shared_ptr<const Reading> last;
  bool book_old = false;                     // the code or a card changed since the book was read
  WorkProfile profile;
};

Reader::Reader(fs::path root, std::function<void()> news) : root_(std::move(root)), news_(std::move(news)), thread_([this] { loop(); }) {}

Reader::~Reader() {
  {
    std::lock_guard lk(mu_);
    stop_ = true;
  }
  cv_.notify_all();
  thread_.join();
}

Reader::Latest Reader::latest() const {
  std::lock_guard lk(mu_);
  return latest_;
}

void Reader::read(std::uint64_t asked) {
  {
    std::lock_guard lk(mu_);
    asked_ = asked;
  }
  cv_.notify_all();
}

void Reader::describe(const std::string& block) {
  {
    std::lock_guard lk(mu_);
    if (look_at_ == block) return;
    look_at_ = block;
    look_again_ = !block.empty();
  }
  cv_.notify_all();
}

void Reader::with_book(BookJob job) {
  {
    std::lock_guard lk(mu_);
    jobs_.push_back(std::move(job));
  }
  cv_.notify_all();
}

void Reader::tell(const std::function<void(Latest&)>& what) {
  {
    std::lock_guard lk(mu_);
    what(latest_);
  }
  news_();
}

// The most urgent first: the project, what somebody looks at, what is asked of the promises, and the promises themselves, which take the
// longest and which a new reading would make old.
void Reader::loop() {
  Own own;
  if (auto opened = analysis::Index::open(root_)) own.index = std::move(*opened);
  else own.no_index = opened.error().str();
  if (own.index) {
    if (auto stored = own.index->snapshot(); !stored.blocks.empty()) {
      auto r = std::make_shared<Reading>();
      if (auto s = project::load_schema(root_)) r->schema = std::make_shared<const project::Schema>(std::move(*s));
      if (r->schema && !project::is_notes_project(r->schema->project)) {
        r->snap = std::make_shared<const analysis::Snapshot>(std::move(stored));
        r->boxes = boxes_of(*own.index, *r->schema);
        r->runs = own.index->runs();
        r->tickets = order_of(root_, r->schema.get());
        tell([&](Latest& l) { l.reading = std::move(r); });
      }
    }
  }
  while (true) {
    std::uint64_t asked = 0;
    std::optional<std::string> look_at;
    BookJob job;
    {
      std::unique_lock lk(mu_);
      cv_.wait(lk, [&] { return stop_ || asked_ != own.read || (own.last && (look_again_ || !jobs_.empty() || own.book_old)); });
      if (stop_) return;
      asked = asked_;
      if (asked == own.read && std::exchange(look_again_, false)) look_at = look_at_;
      else if (asked == own.read && !jobs_.empty()) {
        job = std::move(jobs_.front());
        jobs_.pop_front();
      }
    }
    if (asked != own.read) {
      read_now(own, asked);
    } else if (look_at) {
      describe_now(own, *look_at);
    } else {
      if (own.book_old) open_book(own);
      if (job) {
        const auto book = latest().book;
        job(book ? Result<std::shared_ptr<const guarantees::Book>>(book) : fail("index", own.last->error.empty() ? "the project has no words for promises (words.ksl)" : own.last->error));
      }
    }
  }
}

void Reader::read_now(Own& own, std::uint64_t asked) {
  own.profile.start();
  auto r = std::make_shared<Reading>();
  r->asked = asked;
  if (own.index) {
    const auto st = own.index->update({false, own.analyzer.get()});
    if (!st) r->error = st.error().str();
    else r->index_ms = st->ms;
    own.profile.mark("index");
    // What did not change is shared with the reading before.
    const bool same = st && !st->changed && own.last && own.last->snap;
    const bool code = !st || (st->changed && !st->service_only) || !own.last;
    r->snap = same ? own.last->snap : std::make_shared<const analysis::Snapshot>(own.index->snapshot());
    // A card that cannot be read: the schema stays as it could be read last.
    if ((!st || !code) && own.last && own.last->schema) r->schema = own.last->schema;
    else if (st) r->schema = std::make_shared<const project::Schema>(*own.index->schema());
    r->runs = same ? own.last->runs : own.index->runs();
    if (r->schema) r->boxes = same ? own.last->boxes : boxes_of(*own.index, *r->schema);
    own.book_old = own.book_old || code;
    own.profile.mark("snapshot");
  } else {
    r->error = own.no_index;
  }
  if (r->schema && project::is_notes_project(r->schema->project)) {
    r->notes = true;
    r->note_texts = read_notes(*r->schema);
    if (auto list = agents::NotesProposalStore(root_).list()) r->proposals = std::move(*list);
    own.profile.mark("notes");
  }
  if (r->schema && !r->notes) {
    const auto cfg = project::load_config(root_);
    r->tool = cfg && cfg->tool();
    if (r->tool) r->work = std::make_shared<const build::Work>(build::work_now(root_, *r->schema));
    own.profile.mark("the work");
  }
  if (auto list = edit::ChangeStore(root_).list()) r->changes = std::move(*list);
  r->tickets = order_of(root_, r->schema.get());
  own.profile.mark("changes");
  own.read = asked;
  own.last = r;
  const bool words = r->schema && !r->notes && !r->schema->words.own().empty();
  if (!words) own.book_old = false;
  own.profile.done("the project read");
  {
    std::lock_guard lk(mu_);
    look_again_ = look_again_ || !look_at_.empty();
  }
  tell([&](Latest& l) {
    l.reading = r;
    if (!words) l.book.reset();
    l.book_comes = words && l.book == nullptr;
  });
}

void Reader::describe_now(Own& own, const std::string& block) {
  std::string text;
  if (const auto* b = own.last->snap ? own.last->snap->block(block) : nullptr) {
    const auto v = analysis::Views(*own.index).view(b->id, b->kind == "group" ? 1 : 2);
    text = v ? *v : v.error().message;
  }
  tell([&](Latest& l) {
    l.seen_block = block;
    l.seen_text = std::move(text);
  });
}

void Reader::open_book(Own& own) {
  own.profile.start();
  own.book_old = false;
  auto book = guarantees::Book::open(*own.index, own.analyzer.get());
  own.profile.done("the promises read");
  tell([&](Latest& l) {
    if (book) l.book = std::move(*book);
    l.book_comes = false;
  });
}

}  // namespace kk::gui
