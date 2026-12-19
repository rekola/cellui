#pragma once

#include <string>

namespace cellui {

// A named application action. An empty command has no action.
struct Command {
  std::string name;

  bool empty() const { return name.empty(); }
  bool operator==(const Command &) const = default;
};

}  // namespace cellui
