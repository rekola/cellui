#include <cellui/Terminfo.h>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <vector>

namespace cellui {

namespace {

constexpr int kHardCopyBool = 7;   // hc
constexpr int kColumnsNumber = 0;  // cols
constexpr int kCursorAddress = 10; // cup

int16_t le16(std::string_view b, size_t at) {
  return static_cast<int16_t>(static_cast<uint8_t>(b[at]) | (static_cast<uint8_t>(b[at + 1]) << 8));
}

int32_t le32(std::string_view b, size_t at) {
  return static_cast<int32_t>(static_cast<uint32_t>(static_cast<uint8_t>(b[at])) | (static_cast<uint32_t>(static_cast<uint8_t>(b[at + 1])) << 8) |
                              (static_cast<uint32_t>(static_cast<uint8_t>(b[at + 2])) << 16) |
                              (static_cast<uint32_t>(static_cast<uint8_t>(b[at + 3])) << 24));
}

}  // namespace

TerminfoEntry parseTerminfo(std::string_view b) {
  TerminfoEntry entry;
  if (b.size() < 12) return entry;
  int magic = le16(b, 0);
  size_t number_size;
  if (magic == 0x11a) number_size = 2;
  else if (magic == 0x21e) number_size = 4;
  else return entry;
  size_t names = static_cast<size_t>(le16(b, 2));
  size_t bools = static_cast<size_t>(le16(b, 4));
  size_t numbers = static_cast<size_t>(le16(b, 6));
  size_t strings = static_cast<size_t>(le16(b, 8));
  size_t at = 12 + names;
  size_t bool_at = at;
  at += bools;
  if (at % 2) at++;  // the numbers are aligned to an even offset
  size_t number_at = at;
  at += numbers * number_size;
  size_t string_at = at;
  if (string_at + strings * 2 > b.size()) return entry;
  entry.found = true;
  if (bools > static_cast<size_t>(kHardCopyBool)) entry.hardcopy = b[bool_at + kHardCopyBool] == 1;
  if (numbers > static_cast<size_t>(kColumnsNumber)) {
    int columns = number_size == 2 ? le16(b, number_at) : le32(b, number_at);
    entry.columns = columns > 0 ? columns : 0;
  }
  if (strings > static_cast<size_t>(kCursorAddress)) {
    int offset = le16(b, string_at + static_cast<size_t>(kCursorAddress) * 2);
    entry.has_cup = offset >= 0;  // -1 (absent) and -2 (cancelled) are negative
  }
  return entry;
}

TerminfoEntry lookupTerminfo(const std::string & term) {
#ifdef _WIN32
  (void)term;
  return {};
#else
  if (term.empty() || term.find('/') != std::string::npos) return {};
  std::vector<std::string> dirs;
  if (const char * own = std::getenv("TERMINFO"); own && *own) dirs.emplace_back(own);
  if (const char * home = std::getenv("HOME"); home && *home) dirs.push_back(std::string(home) + "/.terminfo");
  if (const char * list = std::getenv("TERMINFO_DIRS"); list && *list) {
    std::stringstream in(list);
    std::string dir;
    while (std::getline(in, dir, ':')) dirs.push_back(dir.empty() ? "/usr/share/terminfo" : dir);
  }
  for (const char * dir : {"/etc/terminfo", "/lib/terminfo", "/usr/lib/terminfo", "/usr/share/terminfo", "/usr/local/share/terminfo"}) dirs.emplace_back(dir);
  char hex[3];
  std::snprintf(hex, sizeof hex, "%02x", static_cast<unsigned char>(term[0]));
  for (const std::string & dir : dirs) {
    // The letter directory, or the hex one some systems use.
    for (const std::string & sub : {std::string(1, term[0]), std::string(hex)}) {
      std::ifstream file(dir + "/" + sub + "/" + term, std::ios::binary);
      if (!file) continue;
      std::string bytes((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
      TerminfoEntry entry = parseTerminfo(bytes);
      if (entry.found) return entry;
    }
  }
  return {};
#endif
}

}  // namespace cellui
