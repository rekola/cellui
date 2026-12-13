#pragma once

#include <string>
#include <string_view>

#ifndef _WIN32
#include <iconv.h>
#endif

namespace cellui {

// The character set a locale names: what follows the dot of the first of LC_ALL, LC_CTYPE and LANG that is
// set, without a modifier ("fi_FI.ISO-8859-1@euro" is "ISO-8859-1"). "" when it names none ("C", "POSIX",
// "fi_FI"), which is plain ASCII to a terminal program.
std::string localeCharset(const char * lc_all, const char * lc_ctype, const char * lang);
std::string environmentCharset();

#ifndef _WIN32
// Text between a terminal's character set and UTF-8, through the C library's iconv (no library of ours). The line
// platform's terminal may speak ISO-8859-1 or KOI8 or EUC-JP, and everything inside cellui is UTF-8: what the
// terminal sends is turned into UTF-8 before it is read as keys, and what is written to it is turned back.
class CharsetConverter {
 public:
  // False when iconv does not know `charset`.
  explicit CharsetConverter(const std::string & charset);
  ~CharsetConverter();
  CharsetConverter(const CharsetConverter &) = delete;
  CharsetConverter & operator=(const CharsetConverter &) = delete;
  bool ok() const { return in_ != kNone && out_ != kNone; }

  // Bytes from the terminal as UTF-8. A character that arrives in two reads is kept until the rest comes; a byte
  // that is no character of the set is dropped.
  std::string toUtf8(std::string_view bytes);
  // UTF-8 text in the terminal's set. What has no equivalent is written as its nearest (é as e) where iconv has
  // one, else as '?'.
  std::string fromUtf8(std::string_view text);

 private:
  static const iconv_t kNone;
  iconv_t in_;   // charset to UTF-8
  iconv_t out_;  // UTF-8 to charset
  std::string carry_;
};
#endif

}  // namespace cellui
