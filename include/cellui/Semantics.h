#pragma once

#include <cellui/Command.h>

#include <cstdint>
#include <optional>
#include <string>
#include <variant>
#include <vector>

namespace cellui {

// Live UI-thread values, not a second tree or a published snapshot.
enum class Role { None, Group, Button, CheckBox, Text, TextInput, SpinButton, Status, TabList, Table, Row, ColumnHeader, Cell, Tree, TreeItem, Dialog, List, ListItem, Menu, MenuItem, Card, Graph, GraphNode };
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

// A part of a composite control (a table's row, a tree's item), made from the control's own model when asked: not a
// widget and not kept. `id` names it within the control and stays the same while the item is in the model (a row key
// where the model has one, else its place), never its name or where it is drawn.
struct SemanticPart {
  std::string id;
  Role role = Role::None;
  std::string name;
  Value value;
  SemanticState state;
  std::vector<Action> actions;
  std::vector<SemanticPart> children;
};

struct ActionRequest {
  Action action;
  Value argument = {};
};

// What a dialog says about itself and its items, as a Widget does. A dialog is not a widget (a modal is made on the stack for the
// length of a nested loop, the command palette is the application's own), so a DialogNode, a widget with no plane that the dialog
// attaches to the root while it is up, puts it in the tree. Read and acted on the UI thread.
class SemanticDialog {
 public:
  virtual ~SemanticDialog() = default;
  virtual SemanticInfo semantics() const { return {}; }
  virtual std::vector<SemanticPart> semanticParts() const { return {}; }
  virtual ActionResult performPart(const std::string & /*id*/, const ActionRequest & /*request*/) { return ActionResult::Unsupported; }
};

// A control with interactive actions must have a meaningful name, even
// when it only displays an icon. Layout-only routing nodes are exempt.
inline bool hasRequiredSemanticName(const SemanticInfo & info) {
  return info.role == Role::None || info.actions.empty() ||
         info.name.find_first_not_of(" \t\r\n") != std::string::npos;
}

}  // namespace cellui
