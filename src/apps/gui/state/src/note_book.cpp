#include "kk/gui/note_book.hpp"

#include <string>

#include "kk/base/markdown.hpp"
#include "kk/base/text.hpp"
#include "kk/gui/i18n.hpp"
#include "kk/gui/images.hpp"
#include "kk/gui/markdown_view.hpp"
#include "kk/gui/state.hpp"
#include "kk/gui/worker.hpp"
#include "kk/project/notes.hpp"
#include "kk/project/schema.hpp"

namespace kk::gui {

NoteBook::NoteBook(State& s) : s_(s) {
  images_.set_root(s_.root);
  images_.set_wake(s_.wake);
}

// --- notes and their titles -------------------------------------------------------------------------

const NoteText* NoteBook::of(const Model& m, const std::string& id) const {
  if (!m.note_texts) return nullptr;
  auto it = m.note_texts->find(id);
  return it == m.note_texts->end() ? nullptr : &it->second;
}

std::string NoteBook::id_of_file(const Model& m, const std::string& file) const {
  if (!m.note_texts) return {};
  for (const auto& [id, n] : *m.note_texts) {
    if (n.file == file) return id;
  }
  return {};
}

std::string NoteBook::title(const Model& m, const std::string& id) const {
  if (s_.notes) {
    if (const auto* b = m.snap->block(id); b != nullptr && !b->purpose.empty()) return b->purpose;
  }
  return project::last_segment(id);
}

std::string NoteBook::new_id(const Model& m, const std::string& parent, const std::string& title) const {
  auto seg = project::ident_from_title(title);
  auto id = parent.empty() ? seg : parent + "." + seg;
  for (int n = 2; m.snap->block(id) != nullptr; ++n) id = (parent.empty() ? seg : parent + "." + seg) + "_" + std::to_string(n);
  return id;
}

void NoteBook::open(const Model& m, const std::string& id) {
  if (const auto* n = of(m, id)) {
    s_.open_file(n->file);
    s_.req.open_file = n->file;
    s_.ask.note_keyboard = n->file;
  }
}

std::string NoteBook::link_target(const Model& m, const std::string& from_file, const std::string& href, bool wiki) const {
  if (link_cache_key_[0] != m.snap.get() || link_cache_key_[1] != m.note_texts.get()) {
    link_cache_.clear();
    link_cache_key_[0] = m.snap.get();
    link_cache_key_[1] = m.note_texts.get();
  }
  auto key = from_file + "\n" + href + (wiki ? "\nw" : "\nm");
  if (auto it = link_cache_.find(key); it != link_cache_.end()) return it->second;
  std::string found;
  if (!wiki) {
    if (auto f = project::note_link_file(from_file, href)) found = id_of_file(m, *f);
  } else if (auto id = base::replace_all(std::string(base::trim(href)), "/", "."); m.snap->block(id) != nullptr) {
    found = id;  // as resolve_note: an id, else the one note or topic of that title or last id part
  } else {
    auto folded = project::fold_title(href);
    int n = 0;
    for (const auto& b : m.snap->blocks) {
      if (project::fold_title(b.purpose) == folded || project::fold_title(project::last_segment(b.id)) == folded) {
        found = b.id;
        ++n;
      }
    }
    if (n != 1) found.clear();
  }
  link_cache_[key] = found;
  return found;
}

MdLinkKind NoteBook::link_kind(const Model& m, const std::string& from_file) const {
  return [this, &m, from_file](const std::string& href, bool wiki) {
    if (!link_target(m, from_file, href, wiki).empty()) return kMdNote;
    if (wiki || project::note_link_file(from_file, href)) return kMdNowhere;  // names a note that is not there
    return kMdOut;
  };
}

void NoteBook::follow(const Model& m, const std::string& from_file, const MdClick& c, bool in_tab) {
  if (c.href.empty()) return;
  if (c.image) {  // an image opens in its program; a web image in the browser (it is never fetched here)
    if (!c.file.empty()) {
      s_.worker.open_link("", "/" + c.file);
    } else if (!c.wiki && base::md::is_url(c.href)) {
      s_.worker.open_link(from_file, c.href);
    }
    return;
  }
  if (auto id = c.image ? std::string() : link_target(m, from_file, c.href, c.wiki); !id.empty()) {
    const auto* b = m.snap->block(id);
    if (!in_tab || b == nullptr || b->kind == "group") {
      s_.go_to(m, id);
    } else {
      s_.enter(project::parent_id(id));
      s_.select(id);
      open(m, id);
    }
    return;
  }
  if (c.wiki || c.href.starts_with('#') || project::note_link_file(from_file, c.href)) return;  // no such note
  s_.worker.open_link(from_file, c.href);
}

// --- images (ADR 0041) -------------------------------------------------------------------------------

MdImageFn NoteBook::image_fn(const std::string& note_file) {
  return [this, note_file](const base::md::Run& r) {
    MdImage out;
    if (!r.wiki && base::md::is_url(r.href)) return out;  // a web image: a link, never fetched
    auto im = images_.get(note_file, r.href, r.wiki);
    using S = NoteImage::State;
    out.state = im.state == S::Ready     ? MdImage::State::Ready
                : im.state == S::Missing ? MdImage::State::Missing
                : im.state == S::Failed  ? MdImage::State::Failed
                                         : MdImage::State::Loading;
    out.tex = im.tex;
    out.w = static_cast<float>(im.w);
    out.h = static_cast<float>(im.h);
    out.file = im.file;
    out.error = im.state == S::Missing ? std::string(tr("the file is not there")) : im.error;
    return out;
  };
}

}  // namespace kk::gui
