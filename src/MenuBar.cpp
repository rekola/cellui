#include <cellui/MenuBar.h>

#include <cellui/Fade.h>
#include <cellui/Utf8.h>

#include <algorithm>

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

int MenuBar::bodyWidth(int section) const {
  int label = 0, shortcut = 0;
  for (const Item & item : sections_[static_cast<size_t>(section)].items) {
    label = std::max(label, utf8::displayWidth(item.label));
    shortcut = std::max(shortcut, utf8::displayWidth(item.shortcut));
  }
  return shortcut ? label + kGap + shortcut : label;
}

int MenuBar::boxColumn(int section) const {
  int x = sectionColumn(section);
  int width = bodyWidth(section) + 2 * kPad;
  if (x + width > cols_) x = std::max(0, cols_ - width);
  return x;
}

void MenuBar::layout(int parent_cols) {
  cols_ = parent_cols;
  size_t longest = 0;
  for (const Section & s : sections_) longest = std::max(longest, s.items.size());
  // As tall as the longest section, so the panel on its child plane is never
  // cut off by it; below the header its cells stay transparent.
  plane_.move(0, 0);
  plane_.resize(1 + static_cast<int>(longest) + 1, std::max(1, cols_));
  draw();
}

void MenuBar::draw() {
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
  int body = bodyWidth(section);
  int width = body + 2 * kPad;
  int x0 = boxColumn(section);
  int rows = static_cast<int>(s.items.size());
  if (!panel_) {
    panel_ = plane_.createChild();
    panel_->setName("menu-section");
    panel_->setMouseCursor(MouseCursor::POINTER);
    panel_->setElevation(panel_->getStyles().theme.elevation.overlay);
  }
  plane_.placeChild(*panel_, 1, x0);
  panel_->resize(rows + 1, width);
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
  for (int y = 0; y <= rows; y++) panel.putstr(y, 0, std::string(static_cast<size_t>(width), ' '));
  for (int i = 0; i < rows; i++) {
    int y = 1 + i;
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
    const int shortcut = utf8::displayWidth(item.shortcut);
    panel.putText(y - 1, kPad, shortcut ? body - shortcut - kGap : body, item.label, TextStyle{TextFont::PROPORTIONAL, TextOverflow::ELLIPSIS, kPlainFace, TextAlign::LEFT});
    if (shortcut) panel.putText(y - 1, kPad + body - shortcut, shortcut, item.shortcut, TextStyle{TextFont::PROPORTIONAL, TextOverflow::CLIP, kPlainFace, TextAlign::RIGHT});
  }
  // Opening or closing: the panel is cut to a window that runs between its section's name and its whole size.
  if (grow_ != Grow::NONE && section == growing_section_) {
    const CellRect name{0, sectionColumn(section), 1, std::max(1, utf8::displayWidth(sections_[static_cast<size_t>(section)].name))};
    const CellRect box{1, x0, rows + 1, width};
    const GrowFrame frame = growFrame(name, box, Fades::ease(static_cast<float>(progress_)), 0.0, 0.0);
    plane_.placeChild(panel, box.row + frame.shift_row, box.col + frame.shift_col);
    panel.setClipRect(CellRect{frame.window.row - (box.row + frame.shift_row), frame.window.col - (box.col + frame.shift_col), frame.window.rows, frame.window.cols});
  } else {
    panel.clearClipRect();
  }
}

void MenuBar::startGrow(Grow direction) {
  if (plane_.getStyles().reduced_motion || grow_duration_.count() <= 0) {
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
  last_tick_ = std::chrono::steady_clock::now();
}

void MenuBar::tick(std::chrono::steady_clock::time_point now) {
  if (grow_ == Grow::NONE) return;
  const double step = std::chrono::duration<double>(now - last_tick_).count() / std::chrono::duration<double>(grow_duration_).count();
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
      selected_ = i;
      break;
    }
  }
  draw();
}

void MenuBar::stepSection(int delta) {
  int n = static_cast<int>(sections_.size());
  open(((open_ + delta) % n + n) % n);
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
  if (open_ >= 0) {
    int item = y - 1, x0 = boxColumn(open_);
    if (x >= x0 && x < x0 + bodyWidth(open_) + 2 * kPad && selectable(open_, item)) {
      activated_ = std::pair(open_, item);
      close();
      return true;
    }
  }
  return false;
}

bool MenuBar::wheel(bool up) {
  if (open_ < 0) return false;
  step(up ? -1 : 1);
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
    if (selected_ >= 0) activated_ = std::pair(open_, selected_);
    close();
  } else {
    return false;
  }
  return true;
}

}  // namespace cellui
