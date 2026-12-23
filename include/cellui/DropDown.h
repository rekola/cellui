#pragma once

#include <cellui/InputEvents.h>
#include <cellui/Signal.h>
#include <cellui/Widget.h>

#include <string>
#include <vector>

namespace cellui {

// One of a few options, on one row: the chosen one with a ▾ after it. Space, Enter or a click opens the list
// (a PopupMenu under it); the arrows, Home and End choose without opening it. It is as wide as its widest option.
// `changed` is emitted when another option is chosen, by the user or with select().
class DropDown : public Widget {
 public:
  // `name` is what it is called to a screen reader or a test; it draws no caption. The first option is chosen.
  DropDown(Plane & parent, std::string name, std::vector<std::string> options);
  DropDown(ChildOf parent, std::string name, std::vector<std::string> options);

  // The index of the chosen option (0 where there are none) and its text.
  int selected() const { return selected_; }
  std::string text() const;
  // Does nothing for an index there is no option at.
  void select(int index);

  Signal<> changed;

  SemanticInfo semantics() const override;
  ActionResult perform(const ActionRequest & request) override;
  void render();

 protected:
  void onResize() override { render(); }
  void enabledChanged() override { render(); }

 private:
  void init(std::string name);
  void open();

  std::vector<std::string> options_;
  int selected_ = 0;
  bool focused_ = false;
};

}  // namespace cellui
