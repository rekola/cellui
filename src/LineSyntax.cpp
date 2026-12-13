#include <cellui/LineSyntax.h>

#include <cellui/StyleProvider.h>

#include <algorithm>
#include <cctype>

namespace cellui {

namespace {

bool isSpace(char c) { return std::isspace(static_cast<unsigned char>(c)) != 0; }

char closerOf(char c) {
  switch (c) {
    case '(': return ')';
    case '[': return ']';
    case '{': return '}';
    default: return 0;
  }
}
bool isCloser(char c) { return c == ')' || c == ']' || c == '}'; }

bool lowerEquals(std::string_view a, std::string_view b) {
  if (a.size() != b.size()) return false;
  for (size_t i = 0; i < a.size(); i++) {
    if (std::tolower(static_cast<unsigned char>(a[i])) != std::tolower(static_cast<unsigned char>(b[i]))) return false;
  }
  return true;
}

// Whether `word` names a command as LineShell reads it: exactly, or as the start of a name.
bool namesCommand(std::string_view word, const std::vector<std::string> & commands) {
  for (const std::string & name : commands) {
    if (name.size() >= word.size() && lowerEquals(word, std::string_view(name).substr(0, word.size()))) return true;
  }
  return false;
}

bool isNumber(std::string_view word) {
  if (!word.empty() && (word.front() == '-' || word.front() == '+')) word.remove_prefix(1);
  if (word.empty()) return false;
  // A decimal comma is a decimal point, as the forms read it.
  bool digit = false, point = false;
  for (char c : word) {
    if (c >= '0' && c <= '9') {
      digit = true;
    } else if ((c == '.' || c == ',') && !point) {
      point = true;
    } else {
      return false;
    }
  }
  return digit;
}

void add(std::vector<LineSpan> & spans, size_t begin, size_t end, LineRole role) {
  if (begin < end) spans.push_back({begin, end, role});
}

}  // namespace

std::vector<LineSpan> analyzeLine(std::string_view text, size_t cursor, const std::vector<std::string> * commands) {
  std::vector<LineSpan> spans;
  struct Bracket {
    size_t at;
    char closer;
  };
  std::vector<Bracket> open;
  // Each bracket's partner, npos while it has none.
  std::vector<std::pair<size_t, size_t>> pairs;
  std::vector<size_t> unmatched;

  size_t i = 0;
  bool first_word = true;
  while (i < text.size()) {
    char c = text[i];
    if (isSpace(c)) {
      i++;
      continue;
    }
    if (c == '"') {
      size_t j = i + 1;
      while (j < text.size() && text[j] != '"') j += (text[j] == '\\' && j + 1 < text.size()) ? size_t{2} : size_t{1};
      if (j < text.size()) j++;  // the closing quote
      add(spans, i, j, LineRole::STRING);
      first_word = false;
      i = j;
      continue;
    }
    if (closerOf(c)) {
      open.push_back({i, closerOf(c)});
      i++;
      first_word = false;
      continue;
    }
    if (isCloser(c)) {
      if (!open.empty() && open.back().closer == c) {
        pairs.emplace_back(open.back().at, i);
        open.pop_back();
      } else {
        unmatched.push_back(i);
      }
      i++;
      first_word = false;
      continue;
    }
    // A word runs to a space, a quote or a bracket.
    size_t j = i;
    while (j < text.size() && !isSpace(text[j]) && text[j] != '"' && !closerOf(text[j]) && !isCloser(text[j])) j++;
    std::string_view word = text.substr(i, j - i);
    if (first_word) {
      if (commands && !commands->empty()) add(spans, i, j, namesCommand(word, *commands) ? LineRole::COMMAND : LineRole::UNKNOWN_COMMAND);
    } else if (isNumber(word)) {
      add(spans, i, j, LineRole::NUMBER);
    }
    first_word = false;
    i = j;
  }
  for (const Bracket & b : open) unmatched.push_back(b.at);

  // The bracket just before the cursor, else the one under it, and its partner.
  auto partnerOf = [&](size_t at) -> size_t {
    for (auto & p : pairs) {
      if (p.first == at) return p.second;
      if (p.second == at) return p.first;
    }
    return std::string_view::npos;
  };
  auto isBracket = [&](size_t at) { return at < text.size() && (closerOf(text[at]) || isCloser(text[at])); };
  size_t here = std::string_view::npos;
  if (cursor > 0 && cursor <= text.size() && isBracket(cursor - 1) && partnerOf(cursor - 1) != std::string_view::npos) here = cursor - 1;
  else if (isBracket(cursor) && partnerOf(cursor) != std::string_view::npos) here = cursor;
  if (here != std::string_view::npos) {
    add(spans, here, here + 1, LineRole::BRACKET_MATCH);
    size_t there = partnerOf(here);
    add(spans, there, there + 1, LineRole::BRACKET_MATCH);
  }
  for (size_t at : unmatched) add(spans, at, at + 1, LineRole::BRACKET_UNMATCHED);

  std::sort(spans.begin(), spans.end(), [](const LineSpan & a, const LineSpan & b) { return a.begin < b.begin; });
  // A bracket is never inside a string, so the spans cannot overlap; a match mark simply replaces nothing.
  return spans;
}

LineLook lineLook(LineRole role, const StyleProvider & styles) {
  LineLook look;
  switch (role) {
    case LineRole::PLAIN: break;
    case LineRole::COMMAND:
      look.bold = true;
      look.has_fg = true;
      look.fg = styles.window_accent_fg_color;
      break;
    case LineRole::UNKNOWN_COMMAND: look.underline = true; break;
    case LineRole::STRING:
      look.has_fg = true;
      look.fg = styles.emphasis_color;
      break;
    case LineRole::NUMBER:
      look.has_fg = true;
      look.fg = styles.window_accent_fg_color;
      break;
    case LineRole::BRACKET_MATCH:
      look.bold = true;
      look.has_fg = true;
      look.fg = styles.highlight_fg_color;
      look.has_bg = true;
      look.bg = styles.highlight_bg_color;
      break;
    case LineRole::BRACKET_UNMATCHED:
      look.underline = true;
      look.has_fg = true;
      look.fg = styles.emphasis_color;
      break;
  }
  return look;
}

}  // namespace cellui
