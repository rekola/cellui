#pragma once

#include <cellui/FormModal.h>
#include <cellui/TextInput.h>

#include <chrono>
#include <format>
#include <optional>
#include <string>
#include <utility>

namespace cellui {

// A TextInput that holds a calendar date written YYYY-MM-DD (parseFormDate()). Text that is no such date, the empty
// text included, marks the field invalid from the first change on.
class DateInput : public TextInput {
 public:
  // `name` is what the field is called to a screen reader or a test; it draws no caption.
  DateInput(Plane & parent, std::string name, int width = 14) : TextInput(parent, width) { init(std::move(name)); }
  DateInput(ChildOf parent, std::string name, int width = 14) : TextInput(parent, width) { init(std::move(name)); }

  std::optional<std::chrono::year_month_day> value() const {
    const auto date = parseFormDate(text());
    if (!date) return {};
    return std::chrono::year_month_day(std::chrono::year(date->year), std::chrono::month(static_cast<unsigned>(date->month)),
                                       std::chrono::day(static_cast<unsigned>(date->day)));
  }

  // Emits no `edited`.
  void setValue(std::chrono::year_month_day date) {
    if (date.ok())
      setText(std::format("{:04}-{:02}-{:02}", static_cast<int>(date.year()), static_cast<unsigned>(date.month()), static_cast<unsigned>(date.day())));
  }

 private:
  void init(std::string name) {
    setAccessibleName(std::move(name));
    setHint("YYYY-MM-DD");
    // Connected first, so a program's handlers find the field already marked.
    check_ = changed.connect([this] { setInvalid(!value()); });
  }

  Connection check_;
};

}  // namespace cellui
