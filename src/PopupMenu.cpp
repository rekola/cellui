#include <cellui/PopupMenu.h>

#include <cellui/Utf8.h>

#include <algorithm>
#include <cstdlib>

namespace cellui {

PopupMenu::PopupMenu(Widget & root, Plane & screen, EventLoop & loop, std::vector<Item> items)
    : ModalDialog(root, screen, loop), items_(std::move(items)) {
  init();
}

PopupMenu::PopupMenu(Widget & root, Plane & screen, EventLoop & loop, const std::vector<std::string> & labels)
    : ModalDialog(root, screen, loop) {
  for (const std::string & label : labels) items_.push_back({label, false, true, {}});
  init();
}

void PopupMenu::init() { selected_ = step(-1, 1); }

SemanticInfo PopupMenu::semantics() const {
  SemanticInfo info;
  info.role = Role::Menu;
  return info;
}

std::vector<SemanticPart> PopupMenu::semanticParts() const {
  std::vector<SemanticPart> parts;
  for (size_t i = 0; i < items_.size(); i++) {
    const Item & item = items_[i];
    if (item.separator) continue;
    SemanticPart part;
    part.id = std::to_string(i);
    part.role = Role::MenuItem;
    part.name = item.label;
    part.state.enabled = item.enabled;
    part.state.selected = static_cast<int>(i) == selected_;
    if (!item.command.empty()) part.value = item.command.name;
    if (item.enabled) part.actions = {Action::Select, Action::Press};
    parts.push_back(std::move(part));
  }
  return parts;
}

ActionResult PopupMenu::performPart(const std::string & id, const ActionRequest & request) {
  const int i = std::atoi(id.c_str());
  if (!choosable(i)) return ActionResult::Unavailable;
  if (request.action == Action::Select) {
    select(i);
    return ActionResult::Applied;
  }
  if (request.action == Action::Press) {
    done(i);
    return ActionResult::Applied;
  }
  return ActionResult::Unsupported;
}

void PopupMenu::finished(int result) {
  if (!choosable(result)) return;
  const Command command = items_[static_cast<size_t>(result)].command;
  if (!command.empty()) invokeCommand(command);
}

int PopupMenu::step(int from, int delta) const {
  const int count = static_cast<int>(items_.size());
  for (int n = 1; n <= count; n++) {
    const int i = ((from + delta * n) % count + count) % count;
    if (choosable(i)) return i;
  }
  return -1;
}

int PopupMenu::indexAt(int row, int col) const {
  if (!inside(row, col)) return -1;
  const int i = list_.offset() + row - y_;
  return i < static_cast<int>(items_.size()) ? i : -1;
}

void PopupMenu::select(int i) {
  const bool hidden = i >= 0 && !list_.shows(i);
  if (i == selected_ && !hidden) return;
  selected_ = i;
  if (i >= 0) list_.reveal(i);
  relayout();
}

void PopupMenu::layout(Plane & screen, int screen_rows, int screen_cols) {
  int widest = 0, shortcut_width = 0;
  std::vector<std::string> shortcuts;
  for (const Item & item : items_) {
    widest = std::max(widest, utf8::displayWidth(item.label));
    shortcuts.push_back(item.separator ? std::string{} : screen.uiContext()->bindingFor(item.command));
    shortcut_width = std::max(shortcut_width, utf8::displayWidth(shortcuts.back()));
  }
  constexpr int gap = 3;
  if (shortcut_width) widest += gap + shortcut_width;
  rows_ = std::min(static_cast<int>(items_.size()), std::max(1, screen_rows));
  width_ = std::min(widest + 4, screen_cols);  // a cell of margin and a cell of breathing room either side
  if (anchor_row_ < 0) {
    y_ = 0;
    x_ = 0;
  } else {
    y_ = anchor_row_ + 1 + rows_ <= screen_rows ? anchor_row_ + 1 : std::max(0, anchor_row_ - rows_);
    x_ = std::clamp(anchor_col_ + 1 - width_, 0, std::max(0, screen_cols - width_));
  }
  list_.setExtent(static_cast<int>(items_.size()), rows_);
  if (!plane_) {
    if (selected_ >= 0) list_.reveal(selected_);
    plane_ = screen.createChild();
    plane_->setMouseCursor(MouseCursor::DEFAULT);
    plane_->setElevation(elevation_ >= 0 ? elevation_ : plane_->getStyles().theme.elevation.overlay);
    plane_->setCornerRadius(plane_->getStyles().theme.dialog_radius_px / 2);
  }
  plane_->resize(rows_, width_);
  const StyleProvider & styles = plane_->getStyles();
  plane_->setPanelBorder();
  for (int i = 0; i < rows_; i++) {
    const int index = list_.offset() + i;
    const Item & item = items_[static_cast<size_t>(index)];
    const bool on = index == selected_;
    plane_->setFgColor(on ? styles.highlight_fg_color : item.enabled ? styles.window_fg_color : styles.theme.text_secondary);
    // Glass where the display blurs, else the opaque picker colour; the selected row is opaque either way.
    if (on || !plane_->setFrosted(styles.picker_bg_color)) {
      plane_->clearFrosted();
      plane_->setBgColor(on ? styles.highlight_bg_color : styles.picker_bg_color);
    }
    plane_->putstr(i, 0, std::string(static_cast<size_t>(width_), ' '));
    if (item.separator) {
      plane_->setFgColor(styles.theme.text_secondary);
      std::string line;
      for (int c = 1; c < width_ - 1; c++) line += "\xE2\x94\x80";  // a light horizontal line
      plane_->putstr(i, 1, line);
    } else {
      const std::string & shortcut = shortcuts[static_cast<size_t>(index)];
      const int available = std::max(0, width_ - 4);
      const int shortcut_cols = utf8::displayWidth(shortcut);
      const bool show_shortcut = shortcut_cols > 0 && shortcut_cols + gap < available;
      const int label_cols = show_shortcut ? available - gap - shortcut_cols : available;
      plane_->putText(i, 2, label_cols, item.label, TextStyle{TextFont::PROPORTIONAL, TextOverflow::ELLIPSIS, kPlainFace, TextAlign::LEFT});
      if (show_shortcut) plane_->putText(i, width_ - 2 - shortcut_cols, shortcut_cols, shortcut,
                                        TextStyle{TextFont::PROPORTIONAL, TextOverflow::CLIP, kPlainFace, TextAlign::RIGHT});
    }
  }
  if (overflows()) {
    // In the right margin of the menu, beside the items.
    const bool glass = plane_->setFrosted(styles.picker_bg_color);
    drawScrollbar(*plane_, 0, width_ - 1, rows_, static_cast<int>(items_.size()), rows_, list_.shown(), styles.picker_bg_color,
                  styles.theme.text_secondary, styles.window_fg_color, glass);
  }
  screen.placeChild(*plane_, y_, x_);
  plane_->moveToTop();
}

std::pair<double, double> PopupMenu::growAnchor() const {
  if (anchor_row_ < 0) return {0.0, 0.0};
  return {y_ > anchor_row_ ? 0.0 : 1.0, std::clamp(static_cast<double>(anchor_col_ - x_ + 1) / std::max(1, width_), 0.0, 1.0)};
}

void PopupMenu::keyDown(const KeyDown & e) {
  const bool ctrl = e.mods.ctrl;
  const int id = e.key;
  if (id == Key::Escape || id == 'q' || (ctrl && id == 'g')) {
    done(kClosed);
  } else if ((id == Key::Enter || id == ' ') && !ctrl) {
    // A highlight scrolled out of view is shown first: what cannot be seen is not chosen.
    if (choosable(selected_)) {
      if (list_.shows(selected_)) done(selected_);
      else select(selected_);
    }
  } else if (id == Key::Up || (ctrl && id == 'p')) {
    select(step(selected_ < 0 ? 0 : selected_, -1));
  } else if (id == Key::Down || (ctrl && id == 'n')) {
    select(step(selected_ < 0 ? -1 : selected_, 1));
  } else if (id == Key::Home) {
    select(step(-1, 1));
  } else if (id == Key::End) {
    select(step(static_cast<int>(items_.size()), -1));
  }
}

void PopupMenu::mouseDown(const MouseDown & e) {
  pressed_inside_ = inside(e.row, e.col);
  if (!pressed_inside_) done(kClosed);  // a click away closes it, and goes no further
  else if (overflows() && e.col == x_ + width_ - 1) {
    const auto jump = drag_.begin(rows_, static_cast<int>(items_.size()), rows_, list_.shown(), e.row - y_);
    if (jump) scrollTo(*jump, e.row, e.col);
  } else if (const int i = indexAt(e.row, e.col); choosable(i)) select(i);
}

void PopupMenu::mouseMove(const MouseMove & e) {
  if (drag_.active()) {
    scrollTo(drag_.offset(rows_, static_cast<int>(items_.size()), rows_, e.row - y_), e.row, e.col);
    return;
  }
  if (const int i = indexAt(e.row, e.col); choosable(i)) select(i);
}

void PopupMenu::mouseUp(const MouseUp & e) {
  if (e.button != 1) return;
  if (drag_.active()) {
    drag_.end();
    return;
  }
  // The release over an item chooses it, whether or not the press was on it (the menu may have opened under the press that made it).
  if (const int i = indexAt(e.row, e.col); choosable(i)) done(i);
  else if (!inside(e.row, e.col) && pressed_inside_) pressed_inside_ = false;
}

void PopupMenu::scrollTo(int offset, int row, int col) {
  list_.scrollTo(offset);
  if (const int i = indexAt(row, col); choosable(i)) selected_ = i;
  relayout();
}

void PopupMenu::wheel(const Wheel & e) {
  if (e.dy != 0 && overflows()) scrollTo(list_.offset() + (e.dy > 0 ? -1 : 1), e.row, e.col);
}

}  // namespace cellui
