#pragma once

#include <cellui/ControlSkin.h>
#include <cellui/Widget.h>

#include <string>

namespace cellui {

// A level that is only read, on one row: a name, a bar in eighths of a cell and what the level is in words. It grows from the
// left, or from the right for what is taken away (a compressor's gain reduction).
class LevelBar : public Widget {
 public:
  LevelBar(ChildOf parent, std::string caption, bool from_right = false);
  LevelBar(Plane & parent, std::string caption, bool from_right = false);

  // `level` 0 to 1. Draws only where the bar or the words change.
  void setLevel(float level, std::string text);
  void setSkin(ControlSkin skin);

  SemanticInfo semantics() const override;
  void render();

 protected:
  void onResize() override { render(); }
  void enabledChanged() override { render(); }

 private:
  void init();
  int steps() const;

  std::string caption_, text_;
  ControlSkin skin_;
  bool from_right_ = false;
  float level_ = 0.0f;
};

}  // namespace cellui
