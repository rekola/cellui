#pragma once

#include <cellui/Command.h>

#include <cstdint>
#include <optional>
#include <string>
#include <variant>
#include <vector>

namespace cellui {

// Live UI-thread values, not a second tree or a published snapshot.
enum class Role { None, Group, Button, CheckBox, Text, TextInput, SpinButton, Status, TabList };
enum class Action { Press, Toggle, Focus, SetValue, Select, Expand, Collapse };
enum class ActionResult { Applied, Unsupported, Unavailable, InvalidArgument };
enum class SemanticChange { Properties, Value, State, Focus, Children, Model };

struct RangeValue {
  double value, minimum, maximum;
  std::optional<double> step;
};
using Value = std::variant<std::monostate, bool, int64_t, double, std::string, RangeValue>;

struct SemanticState {
  bool visible = true, enabled = true, focusable = false, focused = false;
  bool selected = false, pressed = false, read_only = false, invalid = false;
  std::optional<bool> expanded, checked;
};

struct SemanticInfo {
  Role role = Role::None;
  std::string name, description;
  Value value;
  SemanticState state;
  std::vector<Action> actions;
  std::optional<Command> command;
};

struct ActionRequest {
  Action action;
  Value argument = {};
};

// A control with interactive actions must have a meaningful name, even
// when it only displays an icon. Layout-only routing nodes are exempt.
inline bool hasRequiredSemanticName(const SemanticInfo & info) {
  return info.role == Role::None || info.actions.empty() ||
         info.name.find_first_not_of(" \t\r\n") != std::string::npos;
}

}  // namespace cellui
