#include <cellui/Charset.h>

#include <cerrno>
#include <cstdlib>

namespace cellui {

std::string localeCharset(const char * lc_all, const char * lc_ctype, const char * lang) {
  const char * name = nullptr;
  for (const char * candidate : {lc_all, lc_ctype, lang}) {
    if (candidate && *candidate) {
      name = candidate;
      break;
    }
  }
  if (!name) return "";
  std::string text(name);
  const size_t dot = text.find('.');
  if (dot == std::string::npos) return "";
  std::string charset = text.substr(dot + 1);
  if (const size_t at = charset.find('@'); at != std::string::npos) charset.resize(at);
  return charset;
}

std::string environmentCharset() { return localeCharset(std::getenv("LC_ALL"), std::getenv("LC_CTYPE"), std::getenv("LANG")); }

#ifndef _WIN32

const iconv_t CharsetConverter::kNone = reinterpret_cast<iconv_t>(-1);

CharsetConverter::CharsetConverter(const std::string & charset) {
  in_ = iconv_open("UTF-8", charset.c_str());
  // Transliteration is a suffix some C libraries lack: without it what has no equivalent is '?'.
  out_ = iconv_open((charset + "//TRANSLIT").c_str(), "UTF-8");
  if (out_ == kNone) out_ = iconv_open(charset.c_str(), "UTF-8");
}

CharsetConverter::~CharsetConverter() {
  if (in_ != kNone) iconv_close(in_);
  if (out_ != kNone) iconv_close(out_);
}

std::string CharsetConverter::toUtf8(std::string_view bytes) {
  if (!ok()) return std::string(bytes);
  std::string input = carry_ + std::string(bytes);
  carry_.clear();
  std::string out;
  char * in = input.data();
  size_t left = input.size();
  while (left > 0) {
    char buffer[1024];
    char * put = buffer;
    size_t room = sizeof buffer;
    const size_t result = iconv(in_, &in, &left, &put, &room);
    out.append(buffer, static_cast<size_t>(put - buffer));
    if (result != static_cast<size_t>(-1)) break;
    if (errno == E2BIG) continue;
    if (errno == EINVAL) {  // the start of a character: its end comes with the next read
      carry_.assign(in, left);
      break;
    }
    // Not a character of the set: drop the byte.
    in++;
    left--;
  }
  return out;
}

std::string CharsetConverter::fromUtf8(std::string_view text) {
  if (!ok()) return std::string(text);
  std::string input(text);
  std::string out;
  char * in = input.data();
  size_t left = input.size();
  while (left > 0) {
    char buffer[1024];
    char * put = buffer;
    size_t room = sizeof buffer;
    const size_t result = iconv(out_, &in, &left, &put, &room);
    out.append(buffer, static_cast<size_t>(put - buffer));
    if (result != static_cast<size_t>(-1)) break;
    if (errno == E2BIG) continue;
    // A character with no equivalent (or a broken one): '?', and on past all its bytes.
    out += '?';
    do {
      in++;
      left--;
    } while (left > 0 && (static_cast<unsigned char>(*in) & 0xC0) == 0x80);
  }
  iconv(out_, nullptr, nullptr, nullptr, nullptr);
  return out;
}

#endif

}  // namespace cellui
