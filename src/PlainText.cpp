#include <cellui/PlainText.h>
#include <cellui/Utf8.h>

#include <cellui/Terminfo.h>

#include <cstdint>
#include <cctype>
#include <cstdlib>
#include <string_view>

namespace cellui {

namespace {

// The plain form of the Latin-1 letters U+00C0..U+00FF.
const char * const kLatin1[64] = {
    "A", "A", "A", "A", "A", "A", "AE", "C", "E", "E", "E", "E", "I", "I", "I", "I",   // C0
    "D", "N", "O", "O", "O", "O", "O", "x", "O", "U", "U", "U", "U", "Y", "Th", "ss",  // D0
    "a", "a", "a", "a", "a", "a", "ae", "c", "e", "e", "e", "e", "i", "i", "i", "i",   // E0
    "d", "n", "o", "o", "o", "o", "o", "/", "o", "u", "u", "u", "u", "y", "th", "y",   // F0
};

// The plain form of the Latin Extended-A letters U+0100..U+017F (macrons, carons, ogoneks, ...), nullptr where there is none.
const char * const kLatinExtendedA[128] = {
    "A", "a", "A", "a", "A", "a", "C", "c",
    "C", "c", "C", "c", "C", "c", "D", "d",
    "D", "d", "E", "e", "E", "e", "E", "e",
    "E", "e", "E", "e", "G", "g", "G", "g",
    "G", "g", "G", "g", "H", "h", "H", "h",
    "I", "i", "I", "i", "I", "i", "I", "i",
    "I", nullptr, "IJ", "ij", "J", "j", "K", "k",
    "k", "L", "l", "L", "l", "L", "l", "L",
    "l", "L", "l", "N", "n", "N", "n", "N",
    "n", "'n", "N", "n", "O", "o", "O", "o",
    "O", "o", "OE", "oe", "R", "r", "R", "r",
    "R", "r", "S", "s", "S", "s", "S", "s",
    "S", "s", "T", "t", "T", "t", "T", "t",
    "U", "u", "U", "u", "U", "u", "U", "u",
    "U", "u", "U", "u", "W", "w", "Y", "y",
    "Y", "Z", "z", "Z", "z", "Z", "z", "s",
};

// The same for Latin Extended Additional, U+1E00..U+1EFF (dots below, breves below, tildes, ...).
const char * const kLatinExtendedAdditional[256] = {
    "A", "a", "B", "b", "B", "b", "B", "b",
    "C", "c", "D", "d", "D", "d", "D", "d",
    "D", "d", "D", "d", "E", "e", "E", "e",
    "E", "e", "E", "e", "E", "e", "F", "f",
    "G", "g", "H", "h", "H", "h", "H", "h",
    "H", "h", "H", "h", "I", "i", "I", "i",
    "K", "k", "K", "k", "K", "k", "L", "l",
    "L", "l", "L", "l", "L", "l", "M", "m",
    "M", "m", "M", "m", "N", "n", "N", "n",
    "N", "n", "N", "n", "O", "o", "O", "o",
    "O", "o", "O", "o", "P", "p", "P", "p",
    "R", "r", "R", "r", "R", "r", "R", "r",
    "S", "s", "S", "s", "S", "s", "S", "s",
    "S", "s", "T", "t", "T", "t", "T", "t",
    "T", "t", "U", "u", "U", "u", "U", "u",
    "U", "u", "U", "u", "V", "v", "V", "v",
    "W", "w", "W", "w", "W", "w", "W", "w",
    "W", "w", "X", "x", "X", "x", "Y", "y",
    "Z", "z", "Z", "z", "Z", "z", "h", "t",
    "w", "y", nullptr, "s", nullptr, nullptr, "SS", nullptr,
    "A", "a", "A", "a", "A", "a", "A", "a",
    "A", "a", "A", "a", "A", "a", "A", "a",
    "A", "a", "A", "a", "A", "a", "A", "a",
    "E", "e", "E", "e", "E", "e", "E", "e",
    "E", "e", "E", "e", "E", "e", "E", "e",
    "I", "i", "I", "i", "O", "o", "O", "o",
    "O", "o", "O", "o", "O", "o", "O", "o",
    "O", "o", "O", "o", "O", "o", "O", "o",
    "O", "o", "O", "o", "U", "u", "U", "u",
    "U", "u", "U", "u", "U", "u", "U", "u",
    "U", "u", "Y", "y", "Y", "y", "Y", "y",
    "Y", "y", nullptr, nullptr, nullptr, nullptr, nullptr, nullptr,
};

// The plain form of a code point, "" for one that is dropped and nullptr for one with none.
const char * plain(uint32_t c) {
  if (c >= 0xC0 && c <= 0xFF) return kLatin1[c - 0xC0];
  if (c >= 0x100 && c <= 0x17F && kLatinExtendedA[c - 0x100]) return kLatinExtendedA[c - 0x100];
  if (c >= 0x1E00 && c <= 0x1EFF && kLatinExtendedAdditional[c - 0x1E00]) return kLatinExtendedAdditional[c - 0x1E00];
  if (c == 0x2BE || c == 0x2BF) return "'";  // the transliteration's ayin and alef
  switch (c) {
    case 0xA0: return " ";
    case 0xA2: return "c";
    case 0xA3: return "GBP";
    case 0xA5: return "JPY";
    case 0xA7: return "S.";
    case 0xA9: return "(c)";
    case 0xAB: return "<<";
    case 0xAD: return "-";
    case 0xAE: return "(R)";
    case 0xB0: return "deg";
    case 0xB1: return "+/-";
    case 0xB5: return "u";
    case 0xBB: return ">>";
    case 0xBC: return "1/4";
    case 0xBD: return "1/2";
    case 0xBE: return "3/4";
    case 0x2010: case 0x2011: case 0x2012: case 0x2013: case 0x2212: return "-";
    case 0x2014: case 0x2015: return "--";
    case 0x2018: case 0x2019: case 0x201A: case 0x2032: return "'";
    case 0x201C: case 0x201D: case 0x201E: case 0x2033: return "\"";
    case 0x2022: case 0x2023: case 0x25CF: return "*";
    case 0x2026: return "...";
    case 0x2030: return "o/oo";
    case 0x20AC: return "EUR";
    case 0x2122: return "(TM)";
    case 0x2190: return "<-";
    case 0x2191: return "^";
    case 0x2192: return "->";
    case 0x2193: return "v";
    case 0x2194: return "<->";
    case 0x2264: return "<=";
    case 0x2265: return ">=";
    case 0x2260: return "!=";
    case 0x2248: return "~";
    case 0x25B2: return "^";
    case 0x25BC: return "v";
    case 0x25B6: case 0x25BA: return ">";
    case 0x25C0: case 0x25C4: return "<";
    case 0x1F6C8: return "(i)";
    default: break;
  }
  if (c >= 0x2500 && c <= 0x257F) {  // box drawing
    bool vertical = c == 0x2502 || c == 0x2503 || c == 0x2551 || c == 0x254E || c == 0x254F || c == 0x2506 || c == 0x2507 || c == 0x250A || c == 0x250B;
    bool horizontal = c == 0x2500 || c == 0x2501 || c == 0x2504 || c == 0x2505 || c == 0x2508 || c == 0x2509 || c == 0x254C || c == 0x254D;
    if (c == 0x2550) return "=";
    if (horizontal) return "-";
    if (vertical) return "|";
    return "+";
  }
  if (c >= 0x2580 && c <= 0x259F) return "#";  // blocks
  if (c >= 0x2800 && c <= 0x28FF) return c == 0x2800 ? " " : ".";  // braille
  if ((c >= 0x300 && c <= 0x36F) || (c >= 0x200B && c <= 0x200F) || c == 0x2060 || c == 0xFEFF || (c >= 0xFE00 && c <= 0xFE0F)) return "";
  return nullptr;
}

// Reads the code point at `i`, moving `i` past it; 0xFFFD for a bad sequence.
uint32_t decode(std::string_view s, size_t & i) {
  auto byte = [&](size_t k) { return static_cast<uint8_t>(s[k]); };
  uint8_t lead = byte(i);
  size_t length = lead < 0x80 ? 1 : (lead >> 5) == 6 ? 2 : (lead >> 4) == 14 ? 3 : (lead >> 3) == 30 ? 4 : 0;
  if (length == 0 || i + length > s.size()) {
    i++;
    return 0xFFFD;
  }
  uint32_t c = length == 1 ? lead : static_cast<uint32_t>(lead & (0xFF >> (length + 1)));
  for (size_t k = 1; k < length; k++) {
    if ((byte(i + k) & 0xC0) != 0x80) {
      i++;
      return 0xFFFD;
    }
    c = (c << 6) | (byte(i + k) & 0x3F);
  }
  i += length;
  return c;
}

}  // namespace

std::string toAscii(std::string_view text) {
  std::string out;
  out.reserve(text.size());
  for (size_t i = 0; i < text.size();) {
    uint32_t c = decode(text, i);
    if (c < 0x80) {
      if (c == '\n') out += '\n';
      else if (c == '\t') out += ' ';
      else if (c >= 0x20 && c != 0x7F) out += static_cast<char>(c);
      continue;  // every other control character, ESC and CR included, is dropped
    }
    if (c >= 0x80 && c < 0xA0) continue;  // C1 controls: some terminals take them as escape sequences
    const char * replacement = plain(c);
    out += replacement ? replacement : "?";
  }
  return out;
}

std::string toPrintable(std::string_view text) {
  std::string out;
  out.reserve(text.size());
  for (size_t i = 0; i < text.size();) {
    size_t start = i;
    bool bad = static_cast<uint8_t>(text[i]) >= 0x80;
    uint32_t c = decode(text, i);
    if (c < 0x80) {
      if (c == '\n') out += '\n';
      else if (c == '\t') out += ' ';
      else if (c >= 0x20 && c != 0x7F) out += static_cast<char>(c);
      continue;
    }
    if (c >= 0x80 && c < 0xA0) continue;  // C1 controls
    // A real character is copied as it came; a bad byte (decode() gives U+FFFD for it) becomes one.
    if (c == 0xFFFD && bad && i - start == 1) out += "\xEF\xBF\xBD";
    else out.append(text.substr(start, i - start));
  }
  return out;
}

std::vector<std::string> wrapPlain(std::string_view text, int width) {
  if (width < 1) width = 1;
  std::vector<std::string> lines;
  size_t start = 0;
  while (start <= text.size()) {
    size_t end = text.find('\n', start);
    if (end == std::string_view::npos) end = text.size();
    std::string_view line = text.substr(start, end - start);
    start = end + 1;
    size_t indent = 0;
    while (indent < line.size() && line[indent] == ' ') indent++;
    if (indent >= static_cast<size_t>(width)) indent = 0;
    std::string pad(indent, ' ');
    std::string current;  // the words on the line so far, without the indent
    auto flush = [&] {
      lines.push_back(pad + current);
      current.clear();
    };
    size_t room = static_cast<size_t>(width) - indent;
    size_t i = indent;
    bool any = false;
    while (i < line.size()) {
      while (i < line.size() && line[i] == ' ') i++;
      size_t word_end = line.find(' ', i);
      if (word_end == std::string_view::npos) word_end = line.size();
      std::string_view word = line.substr(i, word_end - i);
      i = word_end;
      if (word.empty()) continue;
      any = true;
      if (!current.empty() && current.size() + 1 + word.size() > room) flush();
      while (word.size() > room) {  // a word longer than the line
        if (!current.empty()) flush();
        current = std::string(word.substr(0, room));
        word.remove_prefix(room);
        flush();
      }
      if (!word.empty()) current += (current.empty() ? "" : " ") + std::string(word);
    }
    if (!current.empty() || !any) {
      lines.push_back(any ? pad + current : std::string());
    }
    if (end == text.size()) break;
  }
  return lines;
}

std::vector<std::string> wrapDisplay(std::string_view text, int width) {
  if (width < 1) width = 1;
  std::vector<std::string> lines;
  size_t start = 0;
  while (start <= text.size()) {
    size_t end = text.find('\n', start);
    if (end == std::string_view::npos) end = text.size();
    std::string_view line = text.substr(start, end - start);
    start = end + 1;
    size_t indent = 0;
    while (indent < line.size() && line[indent] == ' ') indent++;
    if (indent >= static_cast<size_t>(width)) indent = 0;
    const std::string pad(indent, ' ');
    const int room = width - static_cast<int>(indent);
    std::string current;
    int used = 0;
    auto flush = [&] {
      lines.push_back(pad + current);
      current.clear();
      used = 0;
    };
    size_t i = indent;
    bool any = false;
    while (i < line.size()) {
      while (i < line.size() && line[i] == ' ') i++;
      size_t word_end = line.find(' ', i);
      if (word_end == std::string_view::npos) word_end = line.size();
      std::string word(line.substr(i, word_end - i));
      i = word_end;
      if (word.empty()) continue;
      any = true;
      int word_width = utf8::displayWidth(word);
      if (!current.empty() && used + 1 + word_width > room) flush();
      while (word_width > room) {  // a word longer than the line: as many clusters as fit
        if (!current.empty()) flush();
        std::string piece;
        int piece_width = 0;
        size_t taken = 0;
        for (const std::string & cluster : utf8::clusters(word)) {
          const int w = utf8::displayWidth(cluster);
          if (piece_width + w > room && !piece.empty()) break;
          piece += cluster;
          piece_width += w;
          taken += cluster.size();
        }
        current = piece;
        used = piece_width;
        flush();
        word.erase(0, taken);
        word_width = utf8::displayWidth(word);
      }
      if (!word.empty()) {
        if (!current.empty()) {
          current += ' ';
          used++;
        }
        current += word;
        used += word_width;
      }
    }
    if (!current.empty() || !any) lines.push_back(any ? pad + current : std::string());
    if (end == text.size()) break;
  }
  return lines;
}

bool localeIsUtf8(const char * lc_all, const char * lc_ctype, const char * lang) {
  const char * name = nullptr;
  for (const char * candidate : {lc_all, lc_ctype, lang}) {
    if (candidate && *candidate) {
      name = candidate;
      break;
    }
  }
  if (!name) return false;
  std::string lower;
  for (const char * c = name; *c; c++) lower += static_cast<char>(std::tolower(static_cast<unsigned char>(*c)));
  return lower.find("utf-8") != std::string::npos || lower.find("utf8") != std::string::npos;
}

bool environmentIsUtf8() { return localeIsUtf8(std::getenv("LC_ALL"), std::getenv("LC_CTYPE"), std::getenv("LANG")); }

OutputWidth outputWidth() {
  OutputWidth width;
  if (const char * columns = std::getenv("COLUMNS"); columns && *columns) {
    char * end = nullptr;
    long value = std::strtol(columns, &end, 10);
    if (end && *end == '\0' && value > 0 && value < 10000) {
      width.columns = static_cast<int>(value);
      width.source = "COLUMNS";
      return width;
    }
  }
  if (const char * term = std::getenv("TERM"); term && *term) {
    TerminfoEntry entry = lookupTerminfo(term);
    if (entry.found && entry.columns > 0) {
      width.columns = entry.columns;
      width.source = "terminfo";
      return width;
    }
  }
  return width;
}

}  // namespace cellui
