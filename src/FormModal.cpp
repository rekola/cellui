#include <cellui/FormModal.h>

#include <cellui/PopupMenu.h>
#include <cellui/DialogPanel.h>
#include <cellui/Input.h>
#include <cellui/Utf8.h>

#include <charconv>
#include <algorithm>
#include <cctype>
#include <cmath>

namespace cellui {

namespace {

constexpr int kMinWidth = 60;  // an error and a summary are a line each: room for a sentence
constexpr int kMaxWidth = 80;
constexpr int kFieldWidth = 30;
constexpr const char * kOk = " OK ";
constexpr const char * kCancel = " Cancel ";
constexpr const char * kHint = "Tab: next  Enter: OK  Esc: cancel";

std::string trimmed(const std::string & s) {
  size_t a = 0, b = s.size();
  while (a < b && s[a] == ' ') a++;
  while (b > a && s[b - 1] == ' ') b--;
  return s.substr(a, b - a);
}

bool digits(const std::string & s, size_t from, size_t count) {
  if (from + count > s.size()) return false;
  for (size_t i = from; i < from + count; i++)
    if (s[i] < '0' || s[i] > '9') return false;
  return true;
}

int daysIn(int year, int month) {
  static const int days[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
  const bool leap = (year % 4 == 0 && year % 100 != 0) || year % 400 == 0;
  return days[month - 1] + (month == 2 && leap ? 1 : 0);
}

}  // namespace

std::optional<double> parseFormNumber(const std::string & text) {
  std::string s = trimmed(text);
  if (s.empty()) return std::nullopt;
  // A comma is a decimal point where there is no point (a Finnish "4,20"); two separators are no number.
  const size_t comma = s.find(',');
  if (comma != std::string::npos) {
    if (s.find('.') != std::string::npos || s.find(',', comma + 1) != std::string::npos) return std::nullopt;
    s[comma] = '.';
  }
  size_t start = 0;
  if (s[0] == '+') start = 1;  // from_chars takes a minus but not a plus
  if (start >= s.size() || (start && s[start] == '-')) return std::nullopt;
  double v = 0;
  const auto result = std::from_chars(s.data() + start, s.data() + s.size(), v);
  if (result.ec != std::errc() || result.ptr != s.data() + s.size() || !std::isfinite(v)) return std::nullopt;
  return v;
}

std::optional<FormDate> parseFormDate(const std::string & text) {
  const std::string s = trimmed(text);
  if (s.size() != 10 || !digits(s, 0, 4) || s[4] != '-' || !digits(s, 5, 2) || s[7] != '-' || !digits(s, 8, 2)) return std::nullopt;
  FormDate d;
  d.year = std::stoi(s.substr(0, 4));
  d.month = std::stoi(s.substr(5, 2));
  d.day = std::stoi(s.substr(8, 2));
  if (d.year < 1 || d.month < 1 || d.month > 12 || d.day < 1 || d.day > daysIn(d.year, d.month)) return std::nullopt;
  return d;
}

FormModal::FormModal(Widget & root, Plane & screen, EventLoop & loop, std::string title, std::vector<FormField> fields)
    : ModalDialog(root, screen, loop), owner_root_(root), owner_screen_(screen), owner_loop_(loop), title_(std::move(title)), fields_(std::move(fields)) {
  editors_.resize(fields_.size());
  chosen_.assign(fields_.size(), 0);
  for (size_t i = 0; i < fields_.size(); i++) {
    if (!listed(i)) {
      editors_[i].setText(fields_[i].initial);
      continue;
    }
    if (fields_[i].kind == FieldKind::CHECKBOX) fields_[i].options = {"0", "1"};
    const auto & options = fields_[i].options;
    const auto found = std::find(options.begin(), options.end(), fields_[i].initial);
    if (found != options.end()) chosen_[i] = static_cast<size_t>(found - options.begin());
  }
  field_spots_.resize(fields_.size());
  spinners_.resize(fields_.size());
}

void FormModal::setSummary(std::function<std::string(const std::vector<std::string> &)> summary) {
  summary_fn_ = std::move(summary);
  changed();
}

void FormModal::setCheck(std::function<std::string(const std::vector<std::string> &)> check) {
  check_fn_ = std::move(check);
  changed();
}

std::string FormModal::text(size_t field) const {
  if (field >= editors_.size()) return {};
  if (listed(field)) return chosen_[field] < fields_[field].options.size() ? fields_[field].options[chosen_[field]] : std::string();
  return editors_[field].text();
}

void FormModal::pick(size_t field, size_t option) {
  if (option >= fields_[field].options.size() || option == chosen_[field]) return;
  chosen_[field] = option;
  changed();
}

void FormModal::step(size_t field, int delta) {
  const size_t n = fields_[field].options.size();
  if (n == 0) return;
  pick(field, (chosen_[field] + (delta < 0 ? n - 1 : 1)) % n);
}

void FormModal::dropDown(size_t field) {
  const auto & options = fields_[field].options;
  if (options.empty()) return;
  int chosen;
  {
    // A menu under the field, with the option held highlighted: it opens in place and leaves the form as it is.
    PopupMenu menu(owner_root_, owner_screen_, owner_loop_, options);
    menu.setElevation(plane_->getStyles().theme.elevation.modal + plane_->getStyles().theme.elevation.overlay);
    menu.setSelected(static_cast<int>(chosen_[field]));
    const Spot & at = field_spots_[field];
    menu.setAnchor(top_ + at.row, left_ + at.col + at.width - 1);
    chosen = menu.showModal();
  }
  if (chosen >= 0) pick(field, static_cast<size_t>(chosen));
  else relayout();
}

void FormModal::setOptions(size_t field, std::vector<std::string> options) {
  if (field >= fields_.size() || !listed(field)) return;
  const std::string held = text(field);
  fields_[field].options = std::move(options);
  if (spinners_[field]) spinners_[field]->setOptions(fields_[field].options);
  const auto & now = fields_[field].options;
  const auto found = std::find(now.begin(), now.end(), held);
  chosen_[field] = found == now.end() ? 0 : static_cast<size_t>(found - now.begin());
}

void FormModal::setText(size_t field, const std::string & text) {
  if (field >= editors_.size()) return;
  if (listed(field)) {
    const auto & options = fields_[field].options;
    const auto found = std::find(options.begin(), options.end(), text);
    if (found != options.end()) pick(field, static_cast<size_t>(found - options.begin()));
    return;
  }
  editors_[field].setText(text);
  changed();
}

std::vector<std::string> FormModal::texts() const {
  std::vector<std::string> out;
  for (size_t i = 0; i < editors_.size(); i++) out.push_back(text(i));
  return out;
}

std::optional<double> FormModal::number(size_t field) const {
  if (field >= fields_.size() || fields_[field].kind != FieldKind::NUMBER) return std::nullopt;
  return parseFormNumber(text(field));
}

std::optional<FormDate> FormModal::date(size_t field) const {
  if (field >= fields_.size() || fields_[field].kind != FieldKind::DATE) return std::nullopt;
  return parseFormDate(text(field));
}

void FormModal::setFocus(size_t focus) {
  focus_ = std::min(focus, fields_.size() + 1);
  changed();
}

std::string FormModal::fieldError(size_t i) const {
  if (i >= fields_.size()) return {};
  const FormField & f = fields_[i];
  const std::string t = text(i);
  if (trimmed(t).empty()) return f.required ? f.label + " is required" : std::string();
  if (f.kind == FieldKind::NUMBER && !parseFormNumber(t)) return f.label + " is not a number";
  if (f.kind == FieldKind::DATE && !parseFormDate(t)) return f.label + " is not a date (YYYY-MM-DD)";
  return f.check ? f.check(t) : std::string();
}

std::string FormModal::formError() const {
  for (size_t i = 0; i < fields_.size(); i++)
    if (!fieldError(i).empty()) return {};  // the fields' own errors come first
  return check_fn_ ? check_fn_(texts()) : std::string();
}

bool FormModal::valid() const {
  for (size_t i = 0; i < fields_.size(); i++)
    if (!fieldError(i).empty()) return false;
  return formError().empty();
}

// The error line: the form's own error (live), the focused field's while it has text that is wrong, and after a refused Enter the
// first wrong field's.
void FormModal::changed() {
  summary_ = summary_fn_ ? summary_fn_(texts()) : std::string();
  error_.clear();
  if (focus_ < fields_.size() && !trimmed(text(focus_)).empty()) error_ = fieldError(focus_);
  if (error_.empty() && attempted_)
    for (size_t i = 0; i < fields_.size() && error_.empty(); i++) error_ = fieldError(i);
  if (error_.empty()) error_ = formError();
  relayout();
}

void FormModal::accept() {
  attempted_ = true;
  for (size_t i = 0; i < fields_.size(); i++)
    if (!fieldError(i).empty()) {
      focus_ = i;  // the first wrong one, with its error
      changed();
      return;
    }
  if (!formError().empty()) {
    changed();
    return;
  }
  done(0);
}

void FormModal::layout(Plane & screen, int rows, int cols) {
  int label_width = 0;
  for (const FormField & f : fields_) label_width = std::max(label_width, utf8::displayWidth(f.label));
  const int n = static_cast<int>(fields_.size());
  int field_rows = 0;
  for (const FormField & f : fields_) field_rows += rowsOf(f);
  // Padding, title, a gap, the fields, a gap, the error, the summary, a gap, the buttons, the hint, padding.
  const int height = std::min(rows, field_rows + 10);
  const int width = std::min(std::max(20, cols - 2), std::min(kMaxWidth, std::max(kMinWidth, label_width + kFieldWidth + 6)));
  const int field_width = std::max(8, width - label_width - 6);

  if (!plane_) {
    plane_ = dialog::create(screen, screen.getStyles().theme.elevation.modal);
  }
  plane_->resize(height, width);
  dialog::style(*plane_);
  const StyleProvider & styles = plane_->getStyles();
  const Color bg = styles.picker_bg_color, fg = styles.window_fg_color, strong = styles.window_accent_fg_color, quiet = styles.theme.text_secondary;
  const Color wrong = styles.error_color;
  auto paint = [&](const Color & foreground, const Color & background) {
    plane_->clearFrosted();
    plane_->setFgColor(foreground);
    plane_->setBgColor(background);
  };
  // The dialog's own panel is glass where the display blurs pixels; the fields and buttons stay opaque.
  auto panel = [&](const Color & foreground) { dialog::ink(*plane_, foreground); };
  panel(fg);
  for (int y = 0; y < height; y++) plane_->putstr(y, 0, std::string(static_cast<size_t>(width), ' '));
  const int inner = width - 2;
  const TextStyle plain{TextFont::PROPORTIONAL, TextOverflow::ELLIPSIS, kPlainFace, TextAlign::LEFT};

  panel(strong);
  plane_->putText(1, 1, inner, title_, TextStyle{TextFont::PROPORTIONAL, TextOverflow::ELLIPSIS, kBoldFace, TextAlign::LEFT});

  int next_row = 3;
  text_cursor_.reset();
  for (int i = 0; i < n; i++) {
    const int y = next_row, x = 1 + label_width + 2;
    next_row += rowsOf(fields_[static_cast<size_t>(i)]);
    const bool here = focus_ == static_cast<size_t>(i);
    const bool bad = !fieldError(static_cast<size_t>(i)).empty() && (attempted_ || !trimmed(text(static_cast<size_t>(i))).empty());
    panel(here ? strong : quiet);
    plane_->putText(y, 1, label_width, fields_[static_cast<size_t>(i)].label, plain);
    field_spots_[static_cast<size_t>(i)] = {y, x, field_width, rowsOf(fields_[static_cast<size_t>(i)])};
    if (fields_[static_cast<size_t>(i)].kind == FieldKind::CHECKBOX) {
      paint(bad ? wrong : strong, here ? styles.window_bg_color.blend(0.3f, styles.highlight_bg_color) : styles.window_bg_color);
      plane_->putstr(y, x, std::string(static_cast<size_t>(field_width), ' '));
      plane_->putText(y, x, 2, chosen_[static_cast<size_t>(i)] == 1 ? "\u2611" : "\u2610", TextStyle{TextFont::PROPORTIONAL, TextOverflow::CLIP, kPlainFace, TextAlign::CENTER});
      continue;
    }
    if (fields_[static_cast<size_t>(i)].kind == FieldKind::SPINNER) {
      const auto k = static_cast<size_t>(i);
      if (!spinners_[k]) {
        spinners_[k] = std::make_unique<Spinner>(
            *plane_, Spinner::Form::WIDE, "", fields_[k].options, [this, k] { return static_cast<int>(chosen_[k]); },
            [this, k](int v) { pick(k, static_cast<size_t>(v)); }, bg, fg);
        spinners_[k]->setAnimated(animated_);
      }
      Spinner & spinner = *spinners_[k];
      spinner.resize(1, field_width);
      spinner.placeIn(*plane_, y, x);
      spinner.setFocused(here);
      spinner.setWrong(bad);
      spinner.render(styles, true);
      continue;
    }
    paint(bad ? wrong : strong, here ? styles.window_bg_color.blend(0.3f, styles.highlight_bg_color) : styles.window_bg_color);
    plane_->putstr(y, x, std::string(static_cast<size_t>(field_width), ' '));
    if (fields_[static_cast<size_t>(i)].kind == FieldKind::CHOICE) {
      plane_->putText(y, x, field_width - 2, text(static_cast<size_t>(i)), TextStyle{TextFont::PROPORTIONAL, TextOverflow::ELLIPSIS, kPlainFace, TextAlign::LEFT});
      plane_->putText(y, x + field_width - 2, 2, "\u25BE", TextStyle{TextFont::PROPORTIONAL, TextOverflow::CLIP, kPlainFace, TextAlign::CENTER});
      continue;
    }
    TextField & field = editors_[static_cast<size_t>(i)];
    const TextField::Drawn view = field.draw(*plane_, y, x, field_width - 1);
    if (view.text.empty() && !here && !fields_[static_cast<size_t>(i)].hint.empty()) {
      paint(quiet, styles.window_bg_color);
      plane_->putstr(y, x, utf8::truncateToWidth(fields_[static_cast<size_t>(i)].hint, field_width));
    } else {
      if (here) {
        text_cursor_ = {y, x + view.cursor_column};
        // The cell the cursor is on, in the cursor's colours, with the character that is there.
        const std::string under = TextField::cellUnder(view);
        paint(styles.highlight_fg_color, styles.highlight_bg_color);
        plane_->setUnderline(view.composedAt(view.cursor_column));
        plane_->putstr(y, x + view.cursor_column, under);
        plane_->setUnderline(false);
      }
    }
  }

  const int error_row = next_row + 1, summary_row = error_row + 1, button_row = summary_row + 2, hint_row = button_row + 1;
  panel(wrong);
  plane_->putText(error_row, 1, inner, error_, plain);
  panel(strong);
  plane_->putText(summary_row, 1, inner, summary_, plain);

  // OK and Cancel at the right, side by side; the focused one has the highlight, the pressed one the pressed look.
  const int ok_w = utf8::displayWidth(kOk), cancel_w = utf8::displayWidth(kCancel);
  const int cancel_x = width - 1 - cancel_w, ok_x = cancel_x - 2 - ok_w;
  auto button = [&](int x, const char * label, size_t which, int pressed_index) {
    const bool focused = focus_ == which;
    const bool pressed = pressed_ == pressed_index && over_;
    paint(focused ? styles.highlight_fg_color : strong, pressed ? styles.button_pressed_bg_color : focused ? styles.highlight_bg_color : styles.button_bg_color);
    plane_->putstr(button_row, x, label);
  };
  button(ok_x, kOk, fields_.size(), static_cast<int>(fields_.size()));
  button(cancel_x, kCancel, fields_.size() + 1, static_cast<int>(fields_.size()) + 1);
  ok_ = {button_row, ok_x, ok_w};
  cancel_ = {button_row, cancel_x, cancel_w};
  panel(quiet);
  plane_->putText(hint_row, 1, inner, kHint, plain);

  top_ = (rows - height) / 2;
  left_ = (cols - width) / 2;
  plane_->move(top_, left_);
  plane_->moveToTop();
}

std::optional<std::pair<int, int>> FormModal::textCursor() const {
  if (!text_cursor_) return std::nullopt;
  return std::pair(top_ + text_cursor_->first, left_ + text_cursor_->second);
}

int FormModal::targetAt(int screen_row, int screen_col) const {
  const int row = screen_row - top_, col = screen_col - left_;
  for (size_t i = 0; i < field_spots_.size(); i++) {
    const Spot & s = field_spots_[i];
    if (row >= s.row && row < s.row + s.rows && col >= s.col && col < s.col + s.width) return static_cast<int>(i);
  }
  const int n = static_cast<int>(fields_.size());
  if (row == ok_.row && col >= ok_.col && col < ok_.col + ok_.width) return n;
  if (row == cancel_.row && col >= cancel_.col && col < cancel_.col + cancel_.width) return n + 1;
  return -1;
}

void FormModal::keyDown(const KeyDown & e) {
  const size_t n = fields_.size();
  const bool plain = !e.mods.ctrl && !e.mods.alt && !e.mods.meta;
  if (e.key == Key::Escape || (e.mods.ctrl && e.key == 'g')) {
    done(kClosed);
    return;
  }
  if (e.key == Key::Tab || (plain && (e.key == Key::Down || e.key == Key::Up))) {
    const bool back = (e.key == Key::Tab && e.mods.shift) || e.key == Key::Up;
    focus_ = (focus_ + (back ? n + 1 : 1)) % (n + 2);
    changed();
    return;
  }
  if (e.key == Key::Enter) {
    if (focus_ == n + 1) done(kClosed);
    else accept();
    return;
  }
  if (focus_ >= n) {  // on a button
    if (e.key == ' ' && plain) {
      if (focus_ == n) accept();
      else done(kClosed);
    }
    return;
  }
  if (fields_[focus_].kind == FieldKind::CHECKBOX) {
    if (e.key == ' ' && plain) step(focus_, 1);
    return;
  }
  if (listed(focus_)) {
    const auto & options = fields_[focus_].options;
    if (!plain && !e.mods.shift) return;
    if (e.key == Key::Left) step(focus_, -1);
    else if (e.key == Key::Right) step(focus_, 1);
    else if (e.key == ' ' && fields_[focus_].kind == FieldKind::CHOICE) dropDown(focus_);
    else if (e.key == Key::Home && !options.empty()) pick(focus_, 0);
    else if (e.key == Key::End && !options.empty()) pick(focus_, options.size() - 1);
    else if (e.key > ' ' && e.key < 127 && plain) {
      // The next option that begins with the letter, round from the one held.
      const int typed = std::tolower(e.key);
      for (size_t k = 1; k <= options.size(); k++) {
        const size_t at = (chosen_[focus_] + k) % options.size();
        if (!options[at].empty() && std::tolower(static_cast<unsigned char>(options[at][0])) == typed) {
          pick(focus_, at);
          break;
        }
      }
    }
    return;
  }
  if (editors_[focus_].key(e)) changed();
}

void FormModal::paste(const Paste & e) {
  if (focus_ >= fields_.size() || listed(focus_)) return;
  editors_[focus_].paste(e.text);
  changed();
}

void FormModal::compose(const Composition & e) {
  if (e.text.empty()) {
    for (TextField & field : editors_) field.editor().compose("", 0, 0);
  } else if (focus_ < fields_.size() && !listed(focus_) && fields_[focus_].kind != FieldKind::CHECKBOX) {
    editors_[focus_].editor().compose(e.text, e.start, e.length);
  } else {
    return;
  }
  relayout();
}

void FormModal::mouseDown(const MouseDown & e) {
  if (e.button != 1) return;
  const int target = targetAt(e.row, e.col);
  const int n = static_cast<int>(fields_.size());
  if (target >= 0 && target < n) {
    focus_ = static_cast<size_t>(target);
    pressed_ = -1;
    changed();
    if (fields_[focus_].kind == FieldKind::CHOICE) dropDown(focus_);
    if (fields_[focus_].kind == FieldKind::CHECKBOX) step(focus_, 1);
    // A click on an arrow or on a neighbour on the wheel turns it to there.
    if (fields_[focus_].kind == FieldKind::SPINNER) {
      const Spot & at = field_spots_[focus_];
      const int col = (e.col - left_) - at.col;
      if (spinners_[focus_]) {
        const Spinner::Where hit = spinners_[focus_]->hitAt(col);
        if (hit.hit == Spinner::Hit::PREVIOUS) step(focus_, -1);
        else if (hit.hit == Spinner::Hit::NEXT) step(focus_, 1);
        else if (hit.hit == Spinner::Hit::ITEM) spinners_[focus_]->turnTo(hit.offset);
      }
    }
  } else if (target >= n) {
    pressed_ = target;
    over_ = true;
    relayout();
  }
}

void FormModal::wheel(const Wheel & e) {
  const int target = targetAt(e.row, e.col);
  if (target < 0 || target >= static_cast<int>(fields_.size()) || fields_[static_cast<size_t>(target)].kind != FieldKind::SPINNER) return;
  focus_ = static_cast<size_t>(target);
  if (e.dy > 0) step(focus_, -1);
  else if (e.dy < 0) step(focus_, 1);
  else changed();
}

void FormModal::mouseMove(const MouseMove & e) {
  if (pressed_ < 0 || !(e.buttons & 1u)) return;
  // The pressed look follows the pointer: off the button, nothing is pressed.
  const bool over = targetAt(e.row, e.col) == pressed_;
  if (over == over_) return;
  over_ = over;
  relayout();
}

void FormModal::mouseUp(const MouseUp & e) {
  if (e.button != 1 || pressed_ < 0) return;
  const int pressed = pressed_;
  pressed_ = -1;
  if (targetAt(e.row, e.col) == pressed) {
    if (pressed == static_cast<int>(fields_.size())) {
      accept();
      return;
    }
    done(kClosed);
    return;
  }
  relayout();
}

}  // namespace cellui

namespace cellui {

namespace {
std::string fieldId(size_t i) { return "f" + std::to_string(i); }
}  // namespace

SemanticInfo FormModal::semantics() const {
  SemanticInfo info;
  info.role = Role::Dialog;
  info.name = title_;
  info.description = error_.empty() ? summary_ : error_;
  return info;
}

std::vector<SemanticPart> FormModal::semanticParts() const {
  std::vector<SemanticPart> parts;
  for (size_t i = 0; i < fields_.size(); i++) {
    const FormField & f = fields_[i];
    SemanticPart part;
    part.id = fieldId(i);
    part.name = f.label;
    part.state.focusable = true;
    part.state.focused = focus_ == i;
    part.state.invalid = !fieldError(i).empty();
    part.actions = {Action::Focus, Action::SetValue};
    switch (f.kind) {
      case FieldKind::CHECKBOX:
        part.role = Role::CheckBox;
        part.state.checked = text(i) == "1";
        part.actions.push_back(Action::Toggle);
        break;
      case FieldKind::CHOICE:
      case FieldKind::SPINNER:
        part.role = Role::SpinButton;
        part.value = text(i);
        break;
      default:
        part.role = Role::TextInput;
        if (auto n = number(i)) part.value = *n;
        else part.value = text(i);
        break;
    }
    parts.push_back(std::move(part));
  }
  for (const char * id : {"ok", "cancel"}) {
    SemanticPart button;
    button.id = id;
    button.role = Role::Button;
    button.name = id == std::string("ok") ? "OK" : "Cancel";
    button.state.focusable = true;
    button.state.focused = focus_ == fields_.size() + (id == std::string("ok") ? 0 : 1);
    button.actions = {Action::Press};
    parts.push_back(std::move(button));
  }
  return parts;
}

ActionResult FormModal::performPart(const std::string & id, const ActionRequest & request) {
  if (id == "cancel") {
    if (request.action != Action::Press) return ActionResult::Unsupported;
    done(kClosed);
    return ActionResult::Applied;
  }
  if (id == "ok") {
    if (request.action != Action::Press) return ActionResult::Unsupported;
    accept();  // shows what is wrong, or ends the form
    return valid() ? ActionResult::Applied : ActionResult::Unavailable;
  }
  for (size_t i = 0; i < fields_.size(); i++) {
    if (id != fieldId(i)) continue;
    const FieldKind kind = fields_[i].kind;
    switch (request.action) {
      case Action::Focus:
        setFocus(i);
        return ActionResult::Applied;
      case Action::Toggle:
        if (kind != FieldKind::CHECKBOX) return ActionResult::Unsupported;
        pick(i, 1 - chosen_[i]);
        return ActionResult::Applied;
      case Action::SetValue: {
        if (kind == FieldKind::CHECKBOX) {
          const bool * on = std::get_if<bool>(&request.argument);
          if (!on) return ActionResult::InvalidArgument;
          pick(i, *on ? 1 : 0);
          return ActionResult::Applied;
        }
        const std::string * value = std::get_if<std::string>(&request.argument);
        if (!value) return ActionResult::InvalidArgument;
        if (listed(i)) {
          const auto & options = fields_[i].options;
          if (std::find(options.begin(), options.end(), *value) == options.end()) return ActionResult::InvalidArgument;
        }
        setText(i, *value);
        return ActionResult::Applied;
      }
      default:
        return ActionResult::Unsupported;
    }
  }
  return ActionResult::Unavailable;
}

}  // namespace cellui
