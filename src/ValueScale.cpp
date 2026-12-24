#include <cellui/FormModal.h>
#include <cellui/ValueScale.h>

#include <algorithm>
#include <cmath>
#include <format>

namespace cellui {

namespace {

// Without a "-0", and as many decimals as say something.
std::string decimals(float value, int count) {
  auto text = std::format("{:.{}f}", static_cast<double>(value), count);
  if (text.find_first_not_of("-0.") == std::string::npos && text.starts_with('-')) text.erase(0, 1);
  return text;
}

// The number at the start of `text`, thousands with a "k" after it.
std::optional<float> readNumber(const std::string & text) {
  const size_t from = text.find_first_not_of(' ');
  if (from == std::string::npos) return std::nullopt;
  const size_t end = std::min(text.size(), text.find_first_not_of("0123456789.,+-", from));
  const auto number = parseFormNumber(text.substr(from, end - from));
  if (!number) return std::nullopt;
  const size_t unit = text.find_first_not_of(' ', end);
  const bool thousands = unit != std::string::npos && (text[unit] == 'k' || text[unit] == 'K');
  return static_cast<float>(*number) * (thousands ? 1000.0f : 1.0f);
}

float toDb(float gain) { return 20.0f * std::log10(std::max(gain, 1e-9f)); }

}  // namespace

ValueScale ValueScale::number(float min, float max, int count, std::string unit, Taper taper) {
  ValueScale scale{.min = min, .max = max, .taper = taper};
  if (min < 0.0f && max > 0.0f) scale.origin = 0.0f;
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
    auto value = readNumber(text);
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
    auto value = readNumber(text);
    if (value && text.find("ms") != std::string::npos) return *value / 1000.0f;
    return value;
  };
  return scale;
}

ValueScale ValueScale::hertz(float min, float max) {
  auto scale = number(min, max, 0, {}, Taper::LOG);
  scale.format = [](float value) {
    if (value >= 1000.0f) return decimals(value / 1000.0f, value < 10000.0f ? 2 : 1) + " kHz";
    return decimals(value, value < 10.0f ? 2 : value < 100.0f ? 1 : 0) + " Hz";
  };
  return scale;
}

ValueScale ValueScale::decibels(float min, float max) { return number(min, max, 1, " dB"); }

ValueScale ValueScale::gain(float max_db, float min_db) {
  ValueScale scale{.min = min_db, .max = max_db};
  scale.gain_db = true;
  scale.format = [min_db](float value) { return value <= 0.0f || toDb(value) < min_db - 0.05f ? std::string("off") : decimals(toDb(value), 1) + " dB"; };
  scale.parse = [](const std::string & text) -> std::optional<float> {
    if (text == "off" || text == "-inf") return 0.0f;
    auto value = readNumber(text);
    if (!value) return std::nullopt;
    return std::pow(10.0f, *value / 20.0f);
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
