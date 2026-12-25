#include "kk/base/zip.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <chrono>
#include <ctime>
#include <fstream>
#include <string_view>
#include <system_error>
#include <utility>

#include "deflate.hpp"
#include "kk/base/platform.hpp"
#include "kk/base/text.hpp"

namespace kk::base {

namespace fs = std::filesystem;

namespace {

constexpr std::uint64_t kMost32 = 0xFFFFFFFF;
constexpr std::uint16_t kUtf8Names = 0x0800;

// Numbers, the lowest byte first.
struct Record {
  std::string text;
  Record& u16(std::uint64_t v) { return put(v, 2); }
  Record& u32(std::uint64_t v) { return put(v, 4); }
  Record& u64(std::uint64_t v) { return put(v, 8); }
  Record& put(std::uint64_t v, int bytes) {
    for (int i = 0; i < bytes; ++i) text.push_back(static_cast<char>(v >> (8 * i) & 0xFF));
    return *this;
  }
};

struct Written {
  std::string name;
  std::uint64_t offset = 0, packed = 0, size = 0;
  std::uint32_t crc = 0, mode = 0;
  std::uint16_t date = 0, time = 0, method = 0;
};

// The time of the file as DOS kept it: local, from 1980, every second one.
void set_time(Written& w, const fs::path& from) {
  std::error_code ec;
  auto at = std::chrono::system_clock::now();
  if (const auto t = fs::last_write_time(from, ec); !ec) at += std::chrono::duration_cast<std::chrono::system_clock::duration>(t - fs::file_time_type::clock::now());
  const auto tm = local_tm(std::chrono::system_clock::to_time_t(at));
  const int year = std::clamp(tm.tm_year + 1900, 1980, 2107);
  w.date = static_cast<std::uint16_t>((year - 1980) << 9 | (tm.tm_mon + 1) << 5 | tm.tm_mday);
  w.time = static_cast<std::uint16_t>(tm.tm_hour << 11 | tm.tm_min << 5 | tm.tm_sec / 2);
}

bool stays_inside(std::string_view name) {
  return !name.empty() && std::ranges::none_of(split(name, '/', false), [](const auto& p) { return p.empty() || p == ".."; });
}

class Writer {
 public:
  explicit Writer(const fs::path& part) : out_(part, std::ios::binary | std::ios::trunc) {}

  VoidResult add(const ZipEntry& e) {
    if (!stays_inside(e.name)) return fail("zip", "no name for a file in an archive: " + e.name);
    std::error_code ec;
    const auto kind = fs::symlink_status(e.from, ec);
    Written w;
    w.name = e.name;
    w.offset = at_;
    set_time(w, e.from);
    if (e.from.empty()) {
      w.mode = 0100644;
      as_it_is(w, e.text);
    } else if (kind.type() == fs::file_type::symlink) {
      const auto to = fs::read_symlink(e.from, ec).generic_string();
      if (ec) return fail("zip", fmt::format("cannot read {}: {}", e.from.string(), ec.message()));
      w.mode = 0120777;
      as_it_is(w, to);
    } else if (kind.type() == fs::file_type::regular) {
      w.mode = 0100000U | (static_cast<std::uint32_t>(kind.permissions()) & 0777U);
      w.method = 8;
      if (auto r = pack(w, e.from); !r) return r;
    } else {
      return fail("zip", "not a file: " + e.from.string());
    }
    all_.push_back(std::move(w));
    if (!out_) return fail("zip", "cannot write the archive: is the disk full?");
    return {};
  }

  // The list of what is in it, at the end of every archive.
  Result<std::uint64_t> close() {
    const auto start = at_;
    for (const auto& w : all_) {
      Record far;
      const auto small = [&](std::uint64_t v) {
        if (v < kMost32) return v;
        far.u64(v);
        return kMost32;
      };
      const auto size = small(w.size), packed = small(w.packed), offset = small(w.offset);
      Record r;
      r.u32(0x02014B50).u16(3 << 8 | 45).u16(far.text.empty() ? 20 : 45).u16(kUtf8Names).u16(w.method).u16(w.time).u16(w.date).u32(w.crc).u32(packed).u32(size);
      r.u16(w.name.size()).u16(far.text.empty() ? 0 : far.text.size() + 4).u16(0).u16(0).u16(0).u32(static_cast<std::uint64_t>(w.mode) << 16).u32(offset);
      r.text += w.name;
      if (!far.text.empty()) r.u16(1).u16(far.text.size()).text += far.text;
      write(r.text);
    }
    const auto end = at_, n = static_cast<std::uint64_t>(all_.size());
    Record r;
    if (n >= 0xFFFF || start >= kMost32 || end - start >= kMost32) {
      r.u32(0x06064B50).u64(44).u16(3 << 8 | 45).u16(45).u32(0).u32(0).u64(n).u64(n).u64(end - start).u64(start);
      r.u32(0x07064B50).u32(0).u64(end).u32(1);
    }
    const auto count = std::min<std::uint64_t>(n, 0xFFFF);
    r.u32(0x06054B50).u16(0).u16(0).u16(count).u16(count).u32(std::min(end - start, kMost32)).u32(std::min(start, kMost32)).u16(0);
    write(r.text);
    out_.close();
    if (!out_) return fail("zip", "cannot write the archive: is the disk full?");
    return at_;
  }

 private:
  void write(std::string_view text) {
    out_.write(text.data(), static_cast<std::streamsize>(text.size()));
    at_ += text.size();
  }

  void head(const Written& w, bool far) {
    Record r;
    r.u32(0x04034B50).u16(far ? 45 : 20).u16(kUtf8Names).u16(w.method).u16(w.time).u16(w.date).u32(w.crc).u32(far ? kMost32 : w.packed).u32(far ? kMost32 : w.size);
    r.u16(w.name.size()).u16(far ? 20 : 0);
    r.text += w.name;
    if (far) r.u16(1).u16(16).u64(w.size).u64(w.packed);
    write(r.text);
  }

  void as_it_is(Written& w, std::string_view text) {
    w.crc = crc32(0, text);
    w.size = w.packed = text.size();
    head(w, false);
    write(text);
  }

  // Its sizes are known at the end only: the head is written once more then.
  VoidResult pack(Written& w, const fs::path& from) {
    std::error_code ec;
    const bool far = fs::file_size(from, ec) >= 0xF0000000U;
    std::ifstream in(from, std::ios::binary);
    if (!in) return fail("zip", "cannot read " + from.string());
    head(w, far);
    std::string piece(std::size_t{1} << 20, '\0'), packed;
    Deflate d(packed);
    while (in) {
      in.read(piece.data(), static_cast<std::streamsize>(piece.size()));
      const std::string_view got(piece.data(), static_cast<std::size_t>(in.gcount()));
      w.crc = crc32(w.crc, got);
      w.size += got.size();
      d.add(got);
      if (!in) d.finish();
      w.packed += packed.size();
      write(packed);
      packed.clear();
    }
    if (in.bad()) return fail("zip", "cannot read " + from.string());
    if (!far && std::max(w.size, w.packed) >= kMost32) return fail("zip", from.string() + " grew while it was read");
    const auto end = at_;
    out_.seekp(static_cast<std::streamoff>(w.offset));
    head(w, far);
    out_.seekp(static_cast<std::streamoff>(end));
    at_ = end;
    return {};
  }

  std::ofstream out_;
  std::uint64_t at_ = 0;
  std::vector<Written> all_;
};

}  // namespace

std::string zip_text(const std::map<std::string, std::string>& files) {
  std::string parts, list;
  for (const auto& [name, text] : files) {
    std::string packed;
    Deflate d(packed);
    d.add(text);
    d.finish();
    const bool smaller = packed.size() < text.size();
    const std::string& data = smaller ? packed : text;
    Record both;  // in front of the file and in the list; 1980-01-01, the first day there is
    both.u16(kUtf8Names).u16(smaller ? 8 : 0).u16(0).u16(0x21).u32(crc32(0, text)).u32(data.size()).u32(text.size()).u16(name.size()).u16(0);
    list += Record().u32(0x02014B50).u16(3 << 8 | 20).u16(20).text + both.text + Record().u16(0).u16(0).u16(0).u32(std::uint64_t{0100644} << 16).u32(parts.size()).text + name;
    parts += Record().u32(0x04034B50).u16(20).text + both.text + name + data;
  }
  const auto end = Record().u32(0x06054B50).u16(0).u16(0).u16(files.size()).u16(files.size()).u32(list.size()).u32(parts.size()).u16(0).text;
  return parts + list + end;
}

Result<Zipped> write_zip(const fs::path& file, const std::vector<ZipEntry>& entries, const ZipStep& step) {
  std::error_code ec;
  if (fs::exists(fs::symlink_status(file, ec))) return fail("zip", file.string() + " is there already");
  fs::create_directories(file.parent_path(), ec);
  auto part = file;
  part += ".part";
  const auto work = [&]() -> Result<Zipped> {
    Writer w(part);
    for (std::size_t i = 0; i < entries.size(); ++i) {
      if (step && !step(i)) return fail("stopped", "stopped");
      if (auto r = w.add(entries[i]); !r) return std::unexpected(r.error());
    }
    const auto bytes = w.close();
    if (!bytes) return std::unexpected(bytes.error());
    return Zipped{.files = entries.size(), .bytes = *bytes};
  };
  auto done = work();
  if (done) {
    fs::rename(part, file, ec);
    if (!ec) return done;
    done = fail("zip", fmt::format("cannot write {}: {}", file.string(), ec.message()));
  }
  fs::remove(part, ec);
  return done;
}

}  // namespace kk::base
