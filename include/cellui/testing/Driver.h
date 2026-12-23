#pragma once

// An opt-in test driver: the real application on a synthetic display, found and operated by what its controls mean
// (role and name), not by cells or widget pointers. Link `cellui::testing`. It is the way a test of a program built on
// cellui drives it; it is not a backend and shows nothing.
//
// A Target is a value: where the control was found and what it was called. Every use resolves it afresh, so a control
// that has gone, been renamed or replaced is reported (Unavailable / an empty read), never a dangling pointer.

#include <cellui/Application.h>
#include <cellui/Input.h>
#include <cellui/Semantics.h>
#include <cellui/UiClock.h>

#include <chrono>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace cellui::testing {

struct Options {
  int rows = 24, cols = 80;
  DisplayInfo display;  // the keyboard and visual profile the test wants
};

// Where a control was found: the sibling indices from the root, and the role and name it had then.
struct Target {
  std::vector<int> path;
  Role role = Role::None;
  std::string name;
  // For a part of a composite control (a table row, a tree item): its id within the control; empty for the control.
  std::string part;
  bool valid() const { return !name.empty() || role != Role::None; }
};

class Driver {
 public:
  explicit Driver(Options options = {}, ApplicationOptions application = {});
  ~Driver();
  Driver(const Driver &) = delete;
  Driver & operator=(const Driver &) = delete;

  // The real application: build the program's widgets and commands on it as production does.
  Application & app() { return *app_; }

  // The one control of `role` named `name` (inside `within`, if given). Zero or several is reported through
  // `error()` and gives an invalid Target, so the test fails with the reason, not with a crash.
  Target find(Role role, std::string_view name, const Target * within = nullptr);
  // Every control of `role` (inside `within`), in tree order.
  std::vector<Target> findAll(Role role, const Target * within = nullptr);
  // The dialog that has the input now (the innermost one: Role::Dialog, Menu...), or an invalid Target when there is none. A dialog is a
  // control in the tree like any other, so find(Role::Dialog, title) reaches it too, and an outer one reads as disabled while another is up.
  Target modal();
  // The parts of a composite control, read from its model now (nested: a row's cells are its children); the parts of a
  // part are its children, so a row scopes its cells.
  std::vector<SemanticPart> parts(const Target & control) const;
  // The one part of `role` named `name` (at any depth) of a composite control; reported through `error()` like find().
  Target findPart(const Target & control, Role role, std::string_view name);
  // What the control says now; a control that is gone reads as Role::None.
  SemanticInfo read(const Target & target) const;
  // The same route an accessibility client takes.
  ActionResult act(const Target & target, Action action, Value argument = {});
  ActionResult press(const Target & target) { return act(target, Action::Press); }

  // Input through the display, as a person gives it: the focused widget and the keymap see it as in production.
  void type(std::string_view text);
  void sendKeys(std::span<const Input> keys);
  void key(int key, unsigned modifiers = 0);
  // A command by name, as the keymap or the palette runs it.
  bool command(const std::string & name) { return app_->execute(name); }

  // Time moves only here. `advance` steps the manual clock and takes turns; `settle` takes turns until nothing is
  // left to do (bounded: it reports false if the bound was reached).
  void advance(std::chrono::milliseconds by);
  bool settle(int max_turns = 100);
  // Runs `fn` in the next turn of the loop (also inside a modal's own loop), for a dialog that is shown by a call that
  // returns when it closes. The turns are bounded.
  void nextTurn(std::function<void()> fn);

  // The reason the last find() failed, empty when it did not.
  const std::string & error() const { return error_; }

  // Visual extension: the last frame's cells as text, and a resize. Not for finding controls.
  std::string frameText() const;
  void resize(int rows, int cols);

 private:
  struct Impl;
  std::unique_ptr<Application> app_;
  std::unique_ptr<Impl> impl_;
  std::string error_;
};

}  // namespace cellui::testing
