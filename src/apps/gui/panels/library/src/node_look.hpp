#pragma once
// How the ready blocks look and are named in the library, the same in its list, on its pages and in its description.
#include <imgui.h>

#include <fmt/format.h>

#include <cstddef>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "kk/gui/i18n.hpp"
#include "kk/gui/icons.hpp"
#include "kk/shop/catalogue.hpp"
#include "kk/shop/wanted.hpp"

namespace kk::gui {

inline constexpr const char* kKit = "kit";  // the topic of what only brings other blocks

template <class... A>
std::string say(const char* text, A&&... a) {
  return fmt::format(fmt::runtime(tr(text)), std::forward<A>(a)...);
}

std::string topic_title(const std::string& group);
ImVec4 topic_color(const std::string& group);
Icon node_icon(const shop::Node& n);  // its own, or that of its topic
std::string language_name(const std::string& id);
const std::string& purpose_of(const shop::Node& n);
const std::string& own_words(const std::string& text, const std::string& ru);  // in the language of the window, where there is such a text
std::string right_name(const std::string& kind);  // "files" of shop::Right, in the language of the window
std::string guarantee_of(const shop::Node& n, std::size_t i);  // block->gives[i] in words
// "cache.G3" in words; "": it names no guarantee.
std::string guarantee_of(const shop::Catalogue& c, const std::string& ref);
const std::string& text_of(const shop::Base& b);
std::string named(const shop::Node& n, const std::string& base);  // "cache on SQLite", only "cache" without such code
std::string variant_name(const shop::Node& n, const std::string& language, const std::string& base);  // "Python on SQLite", ""

Icon match_icon(shop::Match m);
ImVec4 match_color(shop::Match m);

using Options = std::vector<std::pair<std::string, std::string>>;  // what is chosen, how that is called
// A button that says what is chosen, `name` while nothing is, and opens the others under it; `any` chooses nothing. In the row of what
// stands before it where it fits there.
void choice(const char* id, const std::string& name, const char* any, std::string* value, const Options& options);
// A word over rows that belong together.
void heading(const std::string& text);
// A small word in a frame; where the next one begins.
float tag(ImDrawList* dl, ImVec2 at, const std::string& text, ImU32 color);

// The picture of a block: its icon on a ground of the color of its topic.
void tile(ImDrawList* dl, ImVec2 at, float size, Icon ic, ImVec4 color);
void wrapped(std::string_view text, ImVec4 color);
// What is under the mouse in more words.
void tooltip(const std::string& text);

}  // namespace kk::gui
