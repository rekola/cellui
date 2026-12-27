#include <cellui/FormModal.h>
#include <cellui/ValueScale.h>

#include <algorithm>
#include <cmath>
#include <format>
#include <string_view>

namespace cellui {

namespace {

// Without a "-0", and as many decimals as say something.
std::string decimals(float value, int count) {
  auto text = std::format("{:.{}f}", static_cast<double>(value), count);
  if (text.find_first_not_of("-0.") == std::string::npos && text.starts_with('-')) text.erase(0, 1);
  return text;
}

std::string_view trim(std::string_view text) {
  constexpr std::string_view whitespace = " \t\r\n";
  const auto from = text.find_first_not_of(whitespace);
  if (from == std::string_view::npos) return {};
  return text.substr(from, text.find_last_not_of(whitespace) - from + 1);
}

// Strip only a known suffix; use the same strict number parser as forms,
// including decimal commas and scientific notation.
std::optional<float> readNumber(std::string_view text, std::string_view unit = {}) {
  text = trim(text);
  unit = trim(unit);
  if (!unit.empty() && text.ends_with(unit)) text = trim(text.substr(0, text.size() - unit.size()));
  const auto number = parseFormNumber(std::string(text));
  if (!number) return std::nullopt;
  const float value = static_cast<float>(*number);
  return std::isfinite(value) ? std::optional<float>(value) : std::nullopt;
}

float toDb(float gain) { return 20.0f * std::log10(std::max(gain, 1e-9f)); }

}  // namespace

ValueScale ValueScale::number(float min, float max, int count, std::string unit, Taper taper) {
  ValueScale scale{.min = min, .max = max, .taper = taper};
  if (min < 0.0f && max > 0.0f) scale.origin = 0.0f;
  scale.parse = [unit](const std::string & text) { return readNumber(text, unit); };
  scale.format = [count, unit = std::move(unit)](float value) { return decimals(value, count) + unit; };
  return scale;
}

ValueScale ValueScale::whole(int min, int max) {
  auto scale = number(static_cast<float>(min), static_cast<float>(max), 0);
  scale.step = 1.0f;
  return scale;
}

ValueScale ValueScale::percent(float min, float max) {
  auto scale = number(min, max);
  scale.format = [](float value) { return decimals(value * 100.0f, 0) + " %"; };
  scale.parse = [](const std::string & text) -> std::optional<float> {
    auto value = readNumber(text, "%");
    if (!value) return std::nullopt;
    return *value / 100.0f;
  };
  return scale;
}

ValueScale ValueScale::seconds(float min, float max, Taper taper) {
  auto scale = number(min, max, 2, {}, taper);
  scale.format = [](float value) {
    const float size = std::fabs(value);
    if (size < 1.0f) return decimals(value * 1000.0f, size < 0.01f ? 1 : 0) + " ms";
    return decimals(value, size < 10.0f ? 2 : 1) + " s";
  };
  scale.parse = [](const std::string & text) -> std::optional<float> {
    const auto input = trim(text);
    if (input.ends_with("ms")) {
      auto value = readNumber(input, "ms");
      return value ? std::optional<float>(*value / 1000.0f) : std::nullopt;
    }
    return readNumber(input, "s");
  };
  return scale;
}

ValueScale ValueScale::hertz(float min, float max) {
  auto scale = number(min, max, 0, {}, Taper::LOG);
  scale.format = [](float value) {
    if (value >= 1000.0f) return decimals(value / 1000.0f, value < 10000.0f ? 2 : 1) + " kHz";
    return decimals(value, value < 10.0f ? 2 : value < 100.0f ? 1 : 0) + " Hz";
  };
  scale.parse = [](const std::string & text) -> std::optional<float> {
    const auto input = trim(text);
    for (std::string_view suffix : {"kHz", "KHz", "k", "K"}) {
      if (!input.ends_with(suffix)) continue;
      auto value = readNumber(input, suffix);
      if (!value) return std::nullopt;
      const float hz = *value * 1000.0f;
      return std::isfinite(hz) ? std::optional<float>(hz) : std::nullopt;
    }
    return readNumber(input, "Hz");
  };
  return scale;
}

ValueScale ValueScale::decibels(float min, float max) { return number(min, max, 1, " dB"); }

ValueScale ValueScale::gain(float max_db, float min_db) {
  ValueScale scale{.min = min_db, .max = max_db};
  scale.gain_db = true;
  scale.format = [min_db](float value) { return value <= 0.0f || toDb(value) < min_db - 0.05f ? std::string("off") : decimals(toDb(value), 1) + " dB"; };
  scale.parse = [](const std::string & text) -> std::optional<float> {
    const auto input = trim(text);
    if (input == "off" || input == "-inf") return 0.0f;
    auto value = readNumber(input, "dB");
    if (!value) return std::nullopt;
    const float gain = std::pow(10.0f, *value / 20.0f);
    return std::isfinite(gain) ? std::optional<float>(gain) : std::nullopt;
  };
  return scale;
}

float ValueScale::fraction(float value) const {
  float at = 0.0f;
  if (gain_db) at = value <= 0.0f ? 0.0f : (toDb(value) - min) / (max - min);
  else if (taper == Taper::LOG && min > 0.0f) at = value <= min ? 0.0f : std::log(value / min) / std::log(max / min);
  else at = max > min ? (value - min) / (max - min) : 0.0f;
  at = std::clamp(at, 0.0f, 1.0f);
  if (!(at >= 0.0f)) return 0.0f;  // not a number
  return taper == Taper::SQUARE ? std::sqrt(at) : at;
}

float ValueScale::value(float at) const {
  at = std::clamp(at, 0.0f, 1.0f);
  if (gain_db) return at <= 0.0f ? 0.0f : std::pow(10.0f, (min + (max - min) * at) / 20.0f);
  if (taper == Taper::LOG && min > 0.0f) return at >= 1.0f ? max : min * std::pow(max / min, at);
  if (taper == Taper::SQUARE) at *= at;
  return min + (max - min) * at;
}

float ValueScale::snap(float value) const {
  if (gain_db) return this->value(fraction(value));
  value = std::clamp(value, min, max);
  if (step <= 0.0f) return value;
  return std::min(max, min + std::round((value - min) / step) * step);
}

float ValueScale::stepped(float value, int direction, bool fine) const {
  if (!stops.empty() && !fine) {
    const float close = 1e-4f * std::max(1.0f, std::fabs(value));
    if (direction > 0) {
      for (float stop : stops) if (stop > value + close) return stop;
      return stops.back();
    }
    for (auto stop = stops.rbegin(); stop != stops.rend(); ++stop) if (*stop < value - close) return *stop;
    return stops.front();
  }
  const auto way = static_cast<float>(direction);
  if (step > 0.0f) return snap(std::clamp(value, min, max) + way * step);
  return this->value(fraction(value) + way * (fine ? 0.004f : 0.03f));
}

std::string ValueScale::text(float value) const { return format ? format(value) : std::format("{:.6g}", static_cast<double>(value)); }

std::optional<float> ValueScale::read(const std::string & text) const {
  const auto value = parse ? parse(text) : readNumber(text);
  if (!value || !std::isfinite(*value)) return std::nullopt;
  return gain_db ? std::clamp(*value, 0.0f, this->value(1.0f)) : snap(*value);
}

}  // namespace cellui
