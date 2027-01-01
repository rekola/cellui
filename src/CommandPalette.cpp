#include <cellui/CommandPalette.h>

#include <cellui/Completion.h>
#include <cellui/FuzzyMatch.h>
#include <cellui/Scrollbar.h>
#include <cellui/Utf8.h>

#include <algorithm>
#include <cctype>

namespace cellui {

using namespace std;

namespace {

constexpr int kMaxListRows = 12;
constexpr const char * kHint = "Tab: complete  Esc: cancel";
// The description and the query row, below the list.
constexpr int kChromeRows = 2;

}  // namespace

void CommandPalette::open(vector<PaletteEntry> entries) {
  entries_ = std::move(entries);
  query_.setText("");
  pressing_ = false;
  open_ = true;
  refilter();
}

void CommandPalette::close() {
  plane_.reset();
  list_plane_.reset();
  entries_.clear();
  shown_.clear();
  query_.setText("");
  text_cursor_.reset();
  open_ = false;
}

// Emacs-style completion: the query becomes the longest prefix shared by
// every name that starts with it. It never runs anything, and when there is
// nothing to add it only says why.
void CommandPalette::complete() {
  std::vector<std::string> names;
  for (auto & entry : entries_) names.push_back(entry.name);
  const Completion done = completeName(query_.text(), names);
  if (done.text != query_.text()) {
    query_.setText(done.text);
    refilter();
  } else {
    note_ = done.note;
  }
}

void CommandPalette::refilter() {
  note_.clear();
  struct Scored {
    int score;
    size_t entry;
    vector<int> positions;
  };
  vector<Scored> scored;
  for (size_t i = 0; i < entries_.size(); i++) {
    if (auto m = fuzzyMatch(query_.text(), entries_[i].name)) scored.push_back({m->score, i, std::move(m->positions)});
  }
  stable_sort(scored.begin(), scored.end(), [&](const Scored & a, const Scored & b) {
    if (a.score != b.score) return a.score > b.score;
    return entries_[a.entry].name < entries_[b.entry].name;
  });
  shown_.clear();
  for (auto & s : scored) shown_.push_back({s.entry, std::move(s.positions)});
  list_.reset(static_cast<int>(shown_.size()), 0);
  scroll_.rowsChanged();
}

const PaletteEntry * CommandPalette::chosen() const {
  if (shown_.empty()) return nullptr;
  return &entries_[shown_[static_cast<size_t>(list_.selected())].entry];
}

vector<string> CommandPalette::shownNames() const {
  vector<string> names;
  for (auto & s : shown_) names.push_back(entries_[s.entry].name);
  return names;
}

void CommandPalette::show(Plane & parent, int screen_rows, int screen_cols) {
  if (!open_) return;

  // As many list rows as there are matches (one for the "no match" note), up
  // to a limit, and always leaving a row of the screen above.
  int count = static_cast<int>(shown_.size());
  int list_rows = max(1, min({count, kMaxListRows, screen_rows - kChromeRows - 1}));
  width_ = max(20, screen_cols);
  rows_ = list_rows + kChromeRows;

  if (!plane_) {
    plane_ = parent.createChild();
    plane_->setElevation(plane_->getStyles().theme.elevation.overlay);
    plane_->setMouseCursor(MouseCursor::DEFAULT);
    // Left alone, the two rows below the list show the display's own
    // background, like the status line they replace.
    plane_->makeTransparent();
  }
  plane_->resize(rows_, width_);
  auto & styles = plane_->getStyles();

  auto bg = styles.picker_bg_color, fg = styles.window_fg_color, strong = styles.window_accent_fg_color;
  auto quiet = styles.theme.text_secondary;
  auto cursor_fg = styles.highlight_fg_color, cursor_bg = styles.highlight_bg_color;
  auto set = [&](const Color & foreground, const Color & background) {
    plane_->clearFrosted();
    plane_->setFgColor(foreground);
    plane_->setBgColor(background);
  };
  // The list's panel is glass where the display blurs pixels, else `background`.
  auto glass = [&](const Color & foreground, const Color & background) { plane_->setInkOnGlass(foreground, background); };

  // Text on the display's own background, for the description and the query.
  auto plain = [&](const Color & foreground) {
    plane_->clearFrosted();
    plane_->setBgDefault();
    plane_->setFgColor(foreground);
  };

  glass(fg, bg);
  plane_->setUnderline(false);
  // The list is a raised panel; the description and the query are not.
  for (int row = 0; row < list_rows; row++) plane_->putstr(row, 0, string(static_cast<size_t>(width_), ' '));
  plain(fg);
  for (int row = list_rows; row < rows_; row++) plane_->putstr(row, 0, string(static_cast<size_t>(width_), ' '));
  int inner = width_ - 2;

  // The list follows its scroll position with an animation where the display scrolls smoothly.
  list_.setSmooth(parent.smoothScroll() && !styles.reducedMotion());
  list_.firstVisible(visibleRows());
  if (count == 0) {
    glass(quiet, bg);
    plane_->putstr(0, 1, "No matching command");
  }
  y_ = screen_rows - rows_;
  x_ = 0;
  if (!list_plane_) {
    list_plane_ = parent.createChild();
    list_plane_->setMouseCursor(MouseCursor::POINTER);
    // Over the panel, at its height.
    list_plane_->setElevation(plane_->elevation());
    list_plane_->setCastsShadow(false);
    list_plane_->setCoversBorders(false);
  }
  list_plane_->move(y_, x_);
  list_plane_->resize(visibleRows(), width_ - 1);
  const auto drawn = scroll_.place(*list_plane_, list_.axis());
  list_plane_->erase();
  Plane & body = *list_plane_;
  // Over the glass panel the unselected rows have no background of their own; the selected and pressed rows are opaque.
  auto set_body = [&](const Color & foreground, const Color & background) {
    if (background == bg) {
      body.setInkOverGlass(foreground, background);
      return;
    }
    body.setSeeThrough(false);
    body.setFgColor(foreground);
    body.setBgColor(background);
  };
  // The bindings share one column, as wide as the longest, so the names end where it starts.
  int binding_col = 0;
  for (auto & entry : entries_) binding_col = max(binding_col, utf8::displayWidth(entry.binding));
  int name_room = inner - 1 - (binding_col > 0 ? binding_col + 2 : 0);
  const TextStyle name_style{TextFont::PROPORTIONAL, TextOverflow::ELLIPSIS, kPlainFace, TextAlign::LEFT};
  const TextStyle binding_style{TextFont::PROPORTIONAL, TextOverflow::ELLIPSIS, kPlainFace, TextAlign::RIGHT};
  for (int i = 0; i < drawn.count && drawn.first + i < count; i++) {
    int index = drawn.first + i;
    bool selected = index == list_.selected();
    bool pressed = index == list_.pressed();
    auto & row = shown_[static_cast<size_t>(index)];
    auto & entry = entries_[row.entry];
    // The pressed row takes the look of a pressed row, over the selection's.
    auto name_fg = pressed ? strong : selected ? cursor_fg : fg;
    auto row_bg = pressed ? styles.row_pressed_bg_color : selected ? cursor_bg : bg;
    auto binding_fg = pressed ? strong : selected ? cursor_fg : quiet;
    set_body(name_fg, row_bg);
    body.putstr(i, 0, string(static_cast<size_t>(width_ - 1), ' '));
    // The characters the query matched are bold in a colour of their own, as byte ranges so that the text can be
    // set in any face.
    TextEmphasis emphasis{{}, pressed || !selected ? strong : cursor_fg};
    for (int p : row.positions) {
      if (!emphasis.ranges.empty() && emphasis.ranges.back().second == p) emphasis.ranges.back().second = p + 1;
      else emphasis.ranges.emplace_back(p, p + 1);
    }
    body.putEmphasisedText(i, 1, name_room, entry.name, name_style, emphasis);
    if (binding_col > 0 && !entry.binding.empty()) {
      set_body(binding_fg, row_bg);
      body.putText(i, width_ - 2 - binding_col, binding_col, entry.binding, binding_style);
    }
  }
  // The scrollbar rides the right margin, beside the list.
  glass(quiet, bg);
  drawScrollbar(*plane_, 0, width_ - 1, visibleRows(), count, visibleRows(), list_.shown(), bg, quiet, strong, plane_->frostedPopups());

  // The selected command's description, or what the last Tab had to say.
  // Quiet and italic on the display's background, so it is not taken for a
  // command.
  plain(quiet);
  const TextStyle description_style{TextFont::PROPORTIONAL, TextOverflow::ELLIPSIS, kItalicFace, TextAlign::LEFT};
  if (!note_.empty()) plane_->putText(rows_ - 2, 1, inner, note_, description_style);
  else if (auto * entry = chosen()) plane_->putText(rows_ - 2, 1, inner, entry->description, description_style);

  // The query on the last row, with a block where the next character goes
  // and the keys that matter at the right when there is room.
  string prompt = plane_->uiContext()->keymapProfile() == KeymapProfile::TERMINAL ? "M-x " : "> ";
  int prompt_width = utf8::displayWidth(prompt);
  plain(strong);
  plane_->putstr(rows_ - 1, 1, prompt, kBoldFace);
  plain(fg);
  const TextField::Drawn query_drawn = query_.draw(*plane_, rows_ - 1, 1 + prompt_width, inner - prompt_width - 1);
  int query_width = utf8::displayWidth(query_drawn.text);
  // The cursor is a block on the character it is before, a space at the end.
  set(cursor_fg, cursor_bg);
  plane_->setUnderline(query_drawn.composedAt(query_drawn.cursor_column));
  plane_->putstr(rows_ - 1, 1 + prompt_width + query_drawn.cursor_column, TextField::cellUnder(query_drawn));
  plane_->setUnderline(false);
  text_cursor_ = {y_ + rows_ - 1, x_ + 1 + prompt_width + query_drawn.cursor_column};
  int hint_width = utf8::displayWidth(kHint);
  if (1 + prompt_width + query_width + 1 + hint_width + 2 <= width_) {
    plain(quiet);
    plane_->putstr(rows_ - 1, width_ - 1 - hint_width, kHint);
  }

  plane_->move(y_, x_);
  plane_->moveToTop();
  list_plane_->moveToTop();
}

int CommandPalette::indexAt(int y, int x) {
  int row = y - y_, col = x - x_;
  list_.firstVisible(visibleRows());
  int index = list_plane_ ? scroll_.indexAt(*list_plane_, list_.axis(), row).value_or(-1) : list_.indexAt(row);
  bool on_list = row >= 0 && row < visibleRows() && col >= 0 && col < width_;
  return on_list && index < static_cast<int>(shown_.size()) ? index : -1;
}

bool CommandPalette::inPanel(int y, int x) const { return y >= y_ && y < y_ + rows_ && x - x_ >= 0 && x - x_ < width_; }

// The scrollbar's column, beside the list (nothing where every command fits).
bool CommandPalette::onScrollbar(int y, int x) const {
  int row = y - y_;
  return x - x_ == width_ - 1 && row >= 0 && row < visibleRows() && list_.count() > visibleRows();
}

CommandPalette::Result CommandPalette::press(int y, int x) {
  if (!open_) return Result::CANCELLED;
  pressing_ = true;
  if (onScrollbar(y, x) && list_.beginThumbDrag(visibleRows(), y - y_)) {
    started_on_command_ = started_outside_ = false;
    return Result::NONE;
  }
  if (list_plane_) scroll_.pressAt(*list_plane_, list_.axis(), y - y_);
  int index = indexAt(y, x);
  started_on_command_ = index >= 0;
  started_outside_ = !inPanel(y, x);
  list_.setPressed(index);
  return Result::NONE;
}

CommandPalette::Result CommandPalette::drag(int y, int x) {
  if (list_.thumbDragging()) {
    list_.dragThumb(visibleRows(), y - y_);
    return Result::NONE;
  }
  if (!open_ || !pressing_ || !started_on_command_) return Result::NONE;
  list_.setPressed(indexAt(y, x));
  return Result::NONE;
}

CommandPalette::Result CommandPalette::click(int y, int x) {
  if (!open_) return Result::CANCELLED;
  if (list_.thumbDragging()) {
    list_.dragThumb(visibleRows(), y - y_);
    list_.endThumbDrag();
    pressing_ = false;
    return Result::NONE;
  }
  int index = indexAt(y, x);
  bool on_command = pressing_ ? started_on_command_ : index >= 0;
  bool outside = pressing_ ? started_outside_ : !inPanel(y, x);
  pressing_ = false;
  list_.setPressed(-1);
  if (on_command && index >= 0) {
    list_.select(index);
    return Result::CHOSEN;
  }
  return outside && !inPanel(y, x) ? Result::CANCELLED : Result::NONE;
}

CommandPalette::Result CommandPalette::wheel(bool up) {
  if (!open_) return Result::CANCELLED;
  list_.scroll(up ? -1 : 1, visibleRows());
  return Result::NONE;
}

CommandPalette::Result CommandPalette::key(const KeyDown & e) {
  if (!open_) return Result::CANCELLED;
  auto id = e.key;
  bool ctrl = e.mods.ctrl;
  if (id == Key::Enter) return chosen() ? Result::CHOSEN : Result::NONE;
  if (id == Key::Escape || (ctrl && id == 'g')) return Result::CANCELLED;

  int page = max(1, visibleRows() - 1);
  if (id == Key::Up || (ctrl && id == 'p'))
    list_.move(-1);
  else if (id == Key::Down || (ctrl && id == 'n'))
    list_.move(1);
  else if (id == Key::PageUp)
    list_.move(-page);
  else if (id == Key::PageDown)
    list_.move(page);
  else if (id == Key::Tab)
    complete();
  else if (query_.key(e))
    refilter();
  return Result::NONE;
}

CommandPalette::Result CommandPalette::paste(const std::string & text) {
  if (!open_) return Result::CANCELLED;
  query_.paste(text);
  refilter();
  return Result::NONE;
}

}  // namespace cellui

namespace cellui {

SemanticInfo CommandPalette::semantics() const {
  SemanticInfo info;
  info.role = open_ ? Role::Dialog : Role::None;
  info.name = "Command palette";
  return info;
}

std::vector<SemanticPart> CommandPalette::semanticParts() const {
  std::vector<SemanticPart> parts;
  SemanticPart query;
  query.id = "query";
  query.role = Role::TextInput;
  query.name = "Command";
  query.value = query_.text();
  query.state.focused = true;
  query.actions = {Action::SetValue};
  parts.push_back(std::move(query));
  for (size_t i = 0; i < shown_.size(); i++) {
    const PaletteEntry & entry = entries_[shown_[i].entry];
    SemanticPart item;
    item.id = "c" + entry.name;
    item.role = Role::ListItem;
    item.name = entry.name;
    item.value = entry.binding;
    item.state.selected = static_cast<int>(i) == list_.selected();
    item.actions = {Action::Select, Action::Press};
    parts.push_back(std::move(item));
  }
  return parts;
}

ActionResult CommandPalette::performPart(const std::string & id, const ActionRequest & request) {
  if (!open_) return ActionResult::Unavailable;
  if (id == "query") {
    if (request.action != Action::SetValue) return ActionResult::Unsupported;
    const auto * text = std::get_if<std::string>(&request.argument);
    if (!text) return ActionResult::Unsupported;
    query_.setText(*text);
    refilter();
    return ActionResult::Applied;
  }
  for (size_t i = 0; i < shown_.size(); i++) {
    if (id != "c" + entries_[shown_[i].entry].name) continue;
    if (request.action == Action::Select) {
      list_.select(static_cast<int>(i));
      return ActionResult::Applied;
    }
    if (request.action == Action::Press) {
      list_.select(static_cast<int>(i));
      chosen_by_part_ = true;
      return ActionResult::Applied;
    }
    return ActionResult::Unsupported;
  }
  return ActionResult::Unavailable;
}

}  // namespace cellui
