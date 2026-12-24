#pragma once

#include <cellui/TextInput.h>

#include <charconv>
#include <cmath>
#include <format>
#include <optional>
#include <string>
#include <system_error>
#include <utility>

namespace cellui {

// A TextInput that holds a number. value() reads the text whatever the locale: a decimal point, an optional sign and
// exponent, spaces around it allowed, and nothing for any other text (also "inf", "nan" and a number too large for a
// double). Anything can be typed; a program acts on `edited` when value() says there is a number.
class NumberInput : public TextInput {
 public:
  // `name` is what the field is called to a screen reader or a test; it draws no caption.
  NumberInput(Plane & parent, std::string name, int width) : TextInput(parent, width) { setAccessibleName(std::move(name)); }
  NumberInput(ChildOf parent, std::string name, int width) : TextInput(parent, width) { setAccessibleName(std::move(name)); }

  std::optional<double> value() const {
    const std::string typed = text();
    const size_t first = typed.find_first_not_of(' ');
    if (first == std::string::npos) return {};
    const char * at = typed.data() + first;
    const char * end = typed.data() + typed.find_last_not_of(' ') + 1;
    if (*at == '+' && end - at > 1 && at[1] != '-') at++;  // from_chars takes no plus
    double number = 0;
    const auto [stop, error] = std::from_chars(at, end, number);
    if (error != std::errc() || stop != end || !std::isfinite(number)) return {};
    return number;
  }

  // Shows `number` to ten significant digits; one that is not finite leaves the text as it was. Emits no `edited`.
  void setValue(double number) {
    if (std::isfinite(number)) setText(std::format("{:.10g}", number));
  }
};

}  // namespace cellui
