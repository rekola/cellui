#include <cellui/MenuBar.h>

#include <cellui/Fade.h>
#include <cellui/Scrollbar.h>
#include <cellui/Utf8.h>

#include <algorithm>
#include <cstdlib>

namespace cellui {

namespace {

// Columns of padding each side of an item's label in the open panel.
constexpr int kPad = 1;
// Columns between the widest label and the widest shortcut.
constexpr int kGap = 3;

int lower(int c) { return c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c; }

}  // namespace

void MenuBar::setSections(std::vector<Section> sections) {
  sections_ = std::move(sections);
  activated_.reset();
  open_ = -1;
  selected_ = -1;
  grow_ = Grow::NONE;
  growing_section_ = -1;
  progress_ = 1.0;
  draw();
}

int MenuBar::sectionColumn(int section) const {
  int x = 2;
  for (int i = 0; i < section && i < static_cast<int>(sections_.size()); i++) {
    x += utf8::displayWidth(sections_[static_cast<size_t>(i)].name) + 2;
  }
  return x;
}

void MenuBar::layout(int parent_cols) {
  cols_ = parent_cols;
  plane_.move(0, 0);
  draw();
}

void MenuBar::draw() {
  // The header row while closed, so what lies below keeps its pointer events. Open, as tall as the longest section, so
  // the panel on its child plane is never cut off; below the header the cells stay transparent.
  size_t longest = 0;
  for (const Section & s : sections_) longest = std::max(longest, s.items.size());
  plane_.resize(open_ >= 0 ? 1 + static_cast<int>(longest) + 1 : 1, std::max(1, cols_));
  plane_.erase();
  if (cols_ <= 0) return;
  auto ink = [&](const Color & fg, const Color & bg) {
    plane_.setFgColor(fg);
    plane_.setBgColor(bg);
  };

  // The header row, filled across, each name with its mnemonic marked.
  ink(colors_.header_fg, colors_.header_bg);
  plane_.putstr(0, 0, std::string(static_cast<size_t>(cols_), ' '));
  for (size_t i = 0; i < sections_.size(); i++) {
    const Section & s = sections_[i];
    bool any_enabled = std::any_of(s.items.begin(), s.items.end(), [](const Item & it) { return !it.separator && it.enabled; });
    ink(any_enabled ? colors_.header_fg : colors_.disabled_fg, colors_.header_bg);
    int x = sectionColumn(static_cast<int>(i));
    // The name in the display's proportional face, the mnemonic letter bold.
    TextEmphasis mnemonic{{}, colors_.header_fg};
    if (s.mnemonic) {
      for (size_t k = 0; k < s.name.size(); k++) {
        if (lower(static_cast<unsigned char>(s.name[k])) == lower(s.mnemonic)) {
          mnemonic.ranges.emplace_back(static_cast<int>(k), static_cast<int>(k) + 1);
          break;
        }
      }
    }
    plane_.putEmphasisedText(0, x, utf8::displayWidth(s.name), s.name, TextStyle{TextFont::PROPORTIONAL, TextOverflow::CLIP, kPlainFace, TextAlign::LEFT}, mnemonic);
  }
  // The section that shows: the open one, or the one still shrinking into its name.
  visible_window_.reset();
  const int section = open_ >= 0 ? open_ : growing_section_;
  if (section < 0 || section >= static_cast<int>(sections_.size()) || (open_ < 0 && grow_ != Grow::CLOSING)) {
    panel_.reset();
    return;
  }

  // The open section: an opaque panel under the header, no border, a column
  // of padding each side of the labels and a row below them. The bar's
  // plane is at its parent's top-left corner, so the panel's place is the
  // same whether a child is placed in the parent's coordinates or the
  // screen's.
  const Section & s = sections_[static_cast<size_t>(section)];
  std::vector<std::string> shortcuts;
  int label_width = 0, shortcut_width = 0;
  for (const Item & item : s.items) {
    shortcuts.push_back(item.separator ? std::string{} : context_->bindingFor(item.command));
    label_width = std::max(label_width, utf8::displayWidth(item.label));
    shortcut_width = std::max(shortcut_width, utf8::displayWidth(shortcuts.back()));
  }
  int body = shortcut_width ? label_width + kGap + shortcut_width : label_width;
  int width = body + 2 * kPad;
  int x0 = std::min(sectionColumn(section), std::max(0, cols_ - width));
  const int count = static_cast<int>(s.items.size());
  // What the parent has room for under the header; the row below the items goes first.
  const int room = plane_.parentDim().first > 0 ? std::max(1, plane_.parentDim().first - 1) : count + 1;
  const int rows = std::min(count, room);
  const int height = std::min(rows + 1, room);
  list_.setExtent(count, rows);
  if (!panel_) {
    panel_ = plane_.createChild();
    panel_->setDebugLabel("menu-section");
    panel_->setMouseCursor(MouseCursor::POINTER);
    panel_->setElevation(panel_->getStyles().theme.elevation.overlay);
  }
  plane_.placeChild(*panel_, 1, x0);
  panel_->resize(height, width);
  panel_->erase();
  Plane & panel = *panel_;
  auto panelInk = [&](const Color & fg, const Color & bg) {
    panel.setFgColor(fg);
    // Glass where the display blurs; the highlighted item stays opaque.
    if (bg == colors_.section_bg && panel.setFrosted(bg)) return;
    panel.clearFrosted();
    panel.setBgColor(bg);
  };
  panelInk(colors_.section_fg, colors_.section_bg);
  for (int y = 0; y < height; y++) panel.putstr(y, 0, std::string(static_cast<size_t>(width), ' '));
  for (int row = 0; row < rows; row++) {
    const int i = list_.offset() + row;
    int y = 1 + row;
    const Item & item = s.items[static_cast<size_t>(i)];
    if (item.separator) {
      std::string rule;
      for (int k = 0; k < body; k++) rule += "─";
      panelInk(colors_.disabled_fg, colors_.section_bg);
      panel.putstr(y - 1, kPad, rule);
      continue;
    }
    if (open_ >= 0 && i == selected_) {
      // The highlighted item, across the panel.
      panelInk(colors_.selected_fg, colors_.selected_bg);
    } else {
      panelInk(item.enabled ? colors_.section_fg : colors_.disabled_fg, colors_.section_bg);
    }
    panel.putstr(y - 1, 0, std::string(static_cast<size_t>(width), ' '));
    const std::string & shortcut_text = shortcuts[static_cast<size_t>(i)];
    const int shortcut = utf8::displayWidth(shortcut_text);
    panel.putText(y - 1, kPad, shortcut ? body - shortcut - kGap : body, item.label, TextStyle{TextFont::PROPORTIONAL, TextOverflow::ELLIPSIS, kPlainFace, TextAlign::LEFT});
    if (shortcut) panel.putText(y - 1, kPad + body - shortcut, shortcut, shortcut_text, TextStyle{TextFont::PROPORTIONAL, TextOverflow::CLIP, kPlainFace, TextAlign::RIGHT});
  }
  if (rows < count) {
    panelInk(colors_.section_fg, colors_.section_bg);
    drawScrollbar(panel, 0, width - 1, rows, count, rows, list_.shown(), colors_.section_bg, colors_.disabled_fg, colors_.section_fg,
                  panel.frostedPopups());
  }
  // Opening or closing: the panel is cut to a window that runs between its section's name and its whole size.
  if (grow_ != Grow::NONE && section == growing_section_) {
    const CellRect name{0, sectionColumn(section), 1, std::max(1, utf8::displayWidth(s.name))};
    const CellRect box{1, x0, height, width};
    const GrowFrame frame = growFrame(name, box, Fades::ease(static_cast<float>(progress_)), 0.0, 0.0);
    visible_window_ = frame.window;
    plane_.placeChild(panel, box.row + frame.shift_row, box.col + frame.shift_col);
    panel.setClipRect(CellRect{frame.window.row - (box.row + frame.shift_row), frame.window.col - (box.col + frame.shift_col), frame.window.rows, frame.window.cols});
  } else {
    panel.clearClipRect();
  }
}

void MenuBar::startGrow(Grow direction) {
  if (plane_.getStyles().reducedMotion() || grow_duration_.count() <= 0) {
    grow_ = Grow::NONE;
    growing_section_ = -1;
    return;
  }
  // A closing one that is opened again turns round from where it is.
  if (direction == Grow::OPENING) {
    if (!(grow_ == Grow::CLOSING && growing_section_ == open_)) progress_ = 0.0;
    growing_section_ = open_;
  }
  grow_ = direction;
  last_tick_ = context_->now();
}

void MenuBar::tick(std::chrono::steady_clock::time_point now) {
  if (grow_ == Grow::NONE) return;
  if (plane_.getStyles().reducedMotion() || grow_duration_.count() <= 0) {
    grow_ = Grow::NONE;
    growing_section_ = -1;
    draw();
    return;
  }
  const double step = std::max(0.0, std::chrono::duration<double>(now - last_tick_).count()) / std::chrono::duration<double>(grow_duration_).count();
  last_tick_ = now;
  if (grow_ == Grow::OPENING) {
    progress_ = std::min(1.0, progress_ + step);
    if (progress_ >= 1.0) grow_ = Grow::NONE;
  } else {
    progress_ = std::max(0.0, progress_ - step);
    if (progress_ <= 0.0) {
      grow_ = Grow::NONE;
      growing_section_ = -1;
    }
  }
  draw();
}

bool MenuBar::selectable(int section, int item) const {
  const auto & items = sections_[static_cast<size_t>(section)].items;
  return item >= 0 && item < static_cast<int>(items.size()) && !items[static_cast<size_t>(item)].separator &&
         items[static_cast<size_t>(item)].enabled;
}

void MenuBar::open(int section) {
  if (section < 0 || section >= static_cast<int>(sections_.size())) return;
  const bool was_open = open_ >= 0;
  open_ = section;
  selected_ = -1;
  list_ = ScrollAxis();
  // One that was already open stays whole; a section opened from closed grows out of its name.
  if (was_open) {
    grow_ = Grow::NONE;
    growing_section_ = -1;
    progress_ = 1.0;
  } else {
    startGrow(Grow::OPENING);
  }
  draw();
}

void MenuBar::close() {
  const int was = open_;
  open_ = -1;
  selected_ = -1;
  if (was >= 0) {
    // It shrinks back from as far as it had grown.
    if (grow_ == Grow::NONE) progress_ = 1.0;
    growing_section_ = was;
    startGrow(Grow::CLOSING);
  }
  draw();
}

void MenuBar::step(int delta) {
  int n = static_cast<int>(sections_[static_cast<size_t>(open_)].items.size());
  if (n == 0) return;
  int i = selected_ < 0 ? (delta > 0 ? -1 : 0) : selected_;
  for (int k = 0; k < n; k++) {
    i = ((i + delta) % n + n) % n;
    if (selectable(open_, i)) {
      select(i);
      return;
    }
  }
  draw();
}

void MenuBar::select(int item) {
  selected_ = item;
  list_.reveal(item);
  draw();
}

void MenuBar::stepSection(int delta) {
  int n = static_cast<int>(sections_.size());
  open(((open_ + delta) % n + n) % n);
}

void MenuBar::activate(int section, int item) {
  const Command command = sections_[static_cast<size_t>(section)].items[static_cast<size_t>(item)].command;
  activated_.reset();
  if (command.empty()) activated_ = std::pair(section, item);
  close();
  // Run only when the menu is closed; the command may replace its sections or destroy the menu.
  if (!command.empty()) context_->invokeCommand(command);
}

std::optional<std::pair<int, int>> MenuBar::takeActivated() {
  auto a = activated_;
  activated_.reset();
  return a;
}

bool MenuBar::mouseUp(int screen_y, int screen_x) {
  auto [py, px] = plane_.screenPosition();
  int y = screen_y - py, x = screen_x - px;
  if (y == 0) {
    for (size_t i = 0; i < sections_.size(); i++) {
      int start = sectionColumn(static_cast<int>(i));
      if (x >= start && x < start + utf8::displayWidth(sections_[i].name)) {
        if (open_ == static_cast<int>(i)) close();
        else open(static_cast<int>(i));
        return true;
      }
    }
    if (open_ >= 0) close();
    return false;
  }
  if (open_ >= 0 && panel_) {
    if (visible_window_) {
      const auto & clip = *visible_window_;
      if (y < clip.row || y >= clip.row + clip.rows || x < clip.col || x >= clip.col + clip.cols) return false;
    }
    auto [panel_y, panel_x] = panel_->screenPosition();
    const int row = screen_y - panel_y;
    const int item = list_.offset() + row;
    if (row >= 0 && row < list_.view() && screen_x >= panel_x && screen_x < panel_x + panel_->getDim().second && selectable(open_, item)) {
      activate(open_, item);
      return true;
    }
  }
  return false;
}

bool MenuBar::wheel(bool up) {
  if (open_ < 0) return false;
  if (list_.maxOffset() > 0) {
    list_.scrollBy(up ? -1 : 1);
    draw();
  }
  return true;
}

bool MenuBar::keyDown(const KeyDown & e) {
  int id = e.key;
  if (e.mods.alt && !e.mods.ctrl) {
    for (size_t i = 0; i < sections_.size(); i++) {
      if (sections_[i].mnemonic && lower(sections_[i].mnemonic) == lower(id)) {
        open(static_cast<int>(i));
        return true;
      }
    }
  }
  if (open_ < 0) return false;
  if (id == Key::Left) stepSection(-1);
  else if (id == Key::Right) stepSection(1);
  else if (id == Key::Up) step(-1);
  else if (id == Key::Down) step(1);
  else if (id == Key::Escape) close();
  else if (id == Key::Enter) {
    // A highlight scrolled out of view is shown first: what cannot be seen is not chosen.
    if (selected_ < 0) close();
    else if (list_.shows(selected_)) activate(open_, selected_);
    else select(selected_);
  } else {
    return false;
  }
  return true;
}

}  // namespace cellui

namespace cellui {

std::vector<SemanticPart> MenuBar::semanticParts() const {
  std::vector<SemanticPart> parts;
  for (size_t s = 0; s < sections_.size(); s++) {
    SemanticPart section;
    section.id = "s" + std::to_string(s);
    section.role = Role::Menu;
    section.name = sections_[s].name;
    const bool open = open_ == static_cast<int>(s);
    section.state.expanded = open;
    section.actions = {open ? Action::Collapse : Action::Expand};
    for (size_t i = 0; i < sections_[s].items.size(); i++) {
      const Item & item = sections_[s].items[i];
      if (item.separator) continue;
      SemanticPart part;
      part.id = section.id + "/" + std::to_string(i);
      part.role = Role::MenuItem;
      part.name = item.label;
      part.state.enabled = item.enabled;
      part.state.selected = open && selected_ == static_cast<int>(i);
      if (!item.command.empty()) part.value = item.command.name;
      if (item.enabled) part.actions = {Action::Select, Action::Press};
      section.children.push_back(std::move(part));
    }
    parts.push_back(std::move(section));
  }
  return parts;
}

ActionResult MenuBar::performPart(const std::string & id, const ActionRequest & request) {
  if (id.size() < 2 || id[0] != 's') return ActionResult::Unavailable;
  const size_t slash = id.find('/');
  const int section = std::atoi(id.c_str() + 1);
  if (section < 0 || section >= static_cast<int>(sections_.size())) return ActionResult::Unavailable;
  if (slash == std::string::npos) {
    if (request.action == Action::Expand) open(section);
    else if (request.action == Action::Collapse) close();
    else return ActionResult::Unsupported;
    return ActionResult::Applied;
  }
  const int item = std::atoi(id.c_str() + slash + 1);
  if (!selectable(section, item)) return ActionResult::Unavailable;
  if (request.action != Action::Select && request.action != Action::Press) return ActionResult::Unsupported;
  if (open_ != section) open(section);
  select(item);
  if (request.action == Action::Press) activate(section, item);
  return ActionResult::Applied;
}

}  // namespace cellui
