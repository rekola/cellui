#pragma once

#include <cellui/ControlSkin.h>
#include <cellui/Signal.h>
#include <cellui/Widget.h>

#include <string>
#include <vector>

namespace cellui {

// One of a few options, all of them in sight on one row with the chosen one lit. Where they do not fit it shows the chosen
// one alone, and a click or Enter opens the list. Up and Down, Home and End, and the wheel choose; so does a click on one.
class SegmentedControl : public Widget {
 public:
  SegmentedControl(ChildOf parent, std::string name, std::vector<std::string> options);
  SegmentedControl(Plane & parent, std::string name, std::vector<std::string> options);

  int selected() const { return selected_; }
  // Shows another option, saying nothing; any index there is no option at shows none.
  void setSelected(int index);
  void setOptions(std::vector<std::string> options);
  void setSkin(ControlSkin skin);
  int preferredWidth() const;

  Signal<int> changed;

  SemanticInfo semantics() const override;
  ActionResult perform(const ActionRequest & request) override;
  void render();

 protected:
  void onResize() override { render(); }
  void enabledChanged() override { render(); }

 private:
  void init(std::string name);
  void choose(int index);
  void open();
  bool fits() const { return preferredWidth() <= getDim().second; }
  // The option at a column, -1 for none, and the column and width of an option.
  int optionAt(int col) const;
  std::pair<int, int> optionPlace(int option) const;

  std::vector<std::string> options_;
  ControlSkin skin_;
  int selected_ = 0;
  bool focused_ = false;
};

}  // namespace cellui
