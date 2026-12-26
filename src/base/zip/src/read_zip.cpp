// The way back of zip.cpp. The page of the library (site/zip.js there) reads an archive by the same rules.
#include <fmt/format.h>

#include <algorithm>
#include <cstdint>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "deflate.hpp"
#include "inflate.hpp"
#include "kk/base/text.hpp"
#include "kk/base/zip.hpp"

namespace kk::base {

namespace {

constexpr std::size_t kEnd = 22, kInList = 46, kHead = 30;

struct Entry {
  std::string name;
  std::uint32_t flags = 0, method = 0, crc = 0;
  std::size_t packed = 0, size = 0, start = 0, data = 0, end = 0;
};

// Numbers of the archive, the lowest byte first; what lies behind its end is nothing.
class Bytes {
 public:
  explicit Bytes(std::string_view all) : all_(all) {}
  [[nodiscard]] std::uint32_t u16(std::size_t at) const { return byte(at) | byte(at + 1) << 8; }
  [[nodiscard]] std::uint32_t u32(std::size_t at) const { return u16(at) | u16(at + 2) << 16; }
  [[nodiscard]] std::string_view cut(std::size_t at, std::size_t n) const { return at > all_.size() ? std::string_view() : all_.substr(at, n); }
  [[nodiscard]] std::size_t size() const { return all_.size(); }

 private:
  [[nodiscard]] std::uint32_t byte(std::size_t at) const { return at < all_.size() ? static_cast<unsigned char>(all_[at]) : 0U; }
  std::string_view all_;
};

bool stays_inside(std::string_view name) {
  if (std::ranges::any_of(name, [](char c) { return static_cast<unsigned char>(c) < 0x20 || c == '\\' || c == ':' || c == 0x7f; })) return false;
  return !name.empty() && std::ranges::none_of(split(name, '/', false), [](const auto& p) { return p.empty() || p == "." || p == ".."; });
}

std::unexpected<Error> broken(std::string_view name) { return fail("zip", fmt::format("{} is not what the list of the archive says", name)); }

// What the file says about itself in front of its data and, written as a stream, behind them: the same as the list.
VoidResult beside_the_list(const Bytes& in, Entry& e, std::size_t list) {
  if (e.start + kHead > list || in.u32(e.start) != 0x04034B50 || in.u16(e.start + 6) != e.flags || in.u16(e.start + 8) != e.method) return broken(e.name);
  if (in.u16(e.start + 26) != e.name.size() || in.cut(e.start + kHead, e.name.size()) != e.name) return broken(e.name);
  e.data = e.start + kHead + e.name.size() + in.u16(e.start + 28);
  e.end = e.data + e.packed;
  if (e.end > list) return broken(e.name);
  auto said = e.start + 14;
  if ((e.flags & 8U) != 0) {
    said = e.end + (in.u32(e.end) == 0x08074B50 ? 4 : 0);
    e.end = said + 12;
  }
  if (e.end > list || in.u32(said) != e.crc || in.u32(said + 4) != e.packed || in.u32(said + 8) != e.size) return broken(e.name);
  return {};
}

Result<std::vector<Entry>> listed(const Bytes& in, const UnzipMost& most) {
  const auto none = [] { return fail("zip", "this is no zip archive in one piece, or something stands before or after it"); };
  if (in.size() < kEnd) return none();
  const auto end = in.size() - kEnd;
  const std::size_t count = in.u16(end + 10), size = in.u32(end + 12), list = in.u32(end + 16);
  if (in.u32(end) != 0x06054B50 || in.u32(end + 4) != 0 || in.u16(end + 8) != count || in.u16(end + 20) != 0 || list + size != end) return none();
  if (count > most.files) return fail("zip", fmt::format("{} files, {} are the most", count, most.files));
  std::vector<Entry> out;
  std::set<std::string> names;
  std::size_t at = list, all = 0;
  for (std::size_t i = 0; i < count; ++i) {
    const std::size_t name = in.u16(at + 28), extra = in.u16(at + 30), next = at + kInList + name + extra + in.u16(at + 32);
    if (in.u32(at) != 0x02014B50 || next > end) return none();
    Entry e{.name = std::string(in.cut(at + kInList, name)), .flags = in.u16(at + 8), .method = in.u16(at + 10), .crc = in.u32(at + 16),
            .packed = in.u32(at + 20), .size = in.u32(at + 24), .start = in.u32(at + 42)};
    if (!stays_inside(e.name)) return fail("zip", fmt::format("a file of an archive cannot be called '{}'", e.name.substr(0, 80)));
    for (auto x = at + kInList + name; x + 4 <= at + kInList + name + extra; x += 4 + in.u16(x + 2)) {
      if (in.u16(x) == 0x0001 || in.u16(x) == 0x7075) return fail("zip", e.name + " has a second name or size");
    }
    if ((e.flags & 1U) != 0) return fail("zip", "the archive has a password");
    if ((e.flags & ~0x080EU) != 0 || (e.method != 0 && e.method != 8)) return fail("zip", e.name + " is packed in a way that is not read here");
    const auto kind = in.u32(at + 38) >> 16 & 0170000U;
    if (kind != 0 && kind != 0100000U)  // whatever system it says it is from: unzip believes several of them
      return fail("zip", e.name + " is no file: a link or a folder");
    if (!names.insert(to_lower(e.name)).second) return fail("zip", e.name + " is there twice");
    if (e.size > most.file || (all += e.size) > most.all) return fail("zip", "unpacked it is larger than it may be");
    if (const auto same = beside_the_list(in, e, list); !same) return std::unexpected(same.error());
    out.push_back(std::move(e));
    at = next;
  }
  if (at != end) return none();
  // One after the other, nothing between them.
  std::ranges::sort(out, {}, &Entry::start);
  std::size_t last = 0;
  for (const auto& e : out) {
    if (e.start != last) return fail("zip", "the archive has something in it that its list does not name");
    last = e.end;
  }
  if (last != list) return fail("zip", "the archive has something in it that its list does not name");
  return out;
}

}  // namespace

Result<std::map<std::string, std::string>> read_zip(std::string_view archive, const UnzipMost& most) {
  const Bytes in(archive);
  const auto entries = listed(in, most);
  if (!entries) return std::unexpected(entries.error());
  std::map<std::string, std::string> out;
  for (const auto& e : *entries) {
    const auto data = in.cut(e.data, e.packed);
    auto text = e.method == 0 ? std::optional(std::string(data)) : inflate(data, e.size);
    if (!text || text->size() != e.size || crc32(0, *text) != e.crc) return fail("zip", e.name + " is damaged");
    out[e.name] = std::move(*text);
  }
  return out;
}

}  // namespace kk::base
