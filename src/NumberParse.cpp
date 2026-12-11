#include <cellui/NumberParse.h>

#include <charconv>

namespace cellui {

namespace {

template <typename T>
ParseResult standard(const char * first, const char * last, T & out) {
  // Some libraries store inf or 0 when the value is out of range.
  T value = out;
  std::from_chars_result r = std::from_chars(first, last, value, std::chars_format::general);
  if (r.ec == std::errc()) out = value;
  return {r.ptr, r.ec};
}

}  // namespace

ParseResult parseFloat(const char * first, const char * last, double & out) { return standard(first, last, out); }
ParseResult parseFloat(const char * first, const char * last, float & out) { return standard(first, last, out); }

}  // namespace cellui
