#pragma once

#include "DialogSelection.h"

#include <cellui/PlaneInfo.h>
#include <cellui/scene/VisualTypes.h>

#include <chrono>
#include <optional>
#include <string>
#include <utility>

namespace cellui {

// What a frame needs of the application besides the nodes: a value that goes with a frame step's commit.
struct FrameNotes {
  // The cell text is taken at, where what has the input says so itself. Without one the composed caret says it.
  std::optional<std::pair<int, int>> text_at;
  // A palette or a dialog has the keys: a hidden caret is a field's below it, and not where text goes.
  bool covered = false;
  // While text is selected from dialogs.
  std::optional<SelectionState> selection;
  // For a backend that wants them (Backend::wantsFrameInfo()).
  std::string focus;
  PlaneInfo planes;

  bool sameInput(const FrameNotes & o) const { return text_at == o.text_at && covered == o.covered && selection == o.selection && focus == o.focus; }
};

}  // namespace cellui
