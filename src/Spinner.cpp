#include <cellui/Spinner.h>

#include <cellui/Digit.h>
#include <cellui/TextStyle.h>
#include <cellui/Utf8.h>

#include <algorithm>
#include <cmath>

namespace cellui {

namespace {

constexpr float kSlideSeconds = 0.16f;

// Ivory on a dark theme, ebony on a light one; the rim darkens (`turned`) towards the sides as the surface turns away.
struct Palette {
  Color face, turned, lit, ink, wrong;
};

Palette paletteFor(const StyleProvider & styles) {
  const bool light = styles.theme.surface_base.luminance() > styles.theme.text_primary.luminance();
  if (light) return {Color("#3a332c"), Color("#5f554a"), Color("#17130f"), Color("#f1ead6"), Color(0xff, 0x8a, 0x80)};
  return {Color("#f4eed8"), Color("#b8ad8c"), Color("#fffaf0"), Color("#3b3325"), Color(0xb0, 0x20, 0x20)};
}

}  // namespace

Spinner::Spinner(Plane & parent, Form form, std::string label, int min_value, int max_value, std::function<int()> get_value,
                 std::function<void(int)> set_value, Color bg_color, Color fg_color)
    : Widget(parent), form_(form), label_(std::move(label)), min_value_(min_value), max_value_(max_value), numeric_(true),
      get_value_(std::move(get_value)), set_value_(std::move(set_value)), bg_color_(bg_color), fg_color_(fg_color) {
  // The mouse arrives as events; keys while editing come from the app's key layers.
  connections_.push_back(on<MouseDown>([this](const MouseDown & e, EventContext &) { return e.button == 1 && press(e.row, e.col) ? Handled::yes : Handled::no; }));
  // A drag with the button held follows the pointer on or off an arrow.
  connections_.push_back(on<MouseMove>([this](const MouseMove & e, EventContext &) { return (e.buttons & 1) && press(e.row, e.col) ? Handled::yes : Handled::no; }));
  connections_.push_back(on<MouseUp>([this](const MouseUp & e, EventContext &) { return e.button == 1 && release(e.row, e.col) ? Handled::yes : Handled::no; }));
  connections_.push_back(on<Paste>([this](const Paste & e, EventContext &) { return paste(e.text) ? Handled::yes : Handled::no; }));
  connections_.push_back(on<Wheel>([this](const Wheel & e, EventContext &) { return e.dy != 0 && wheel(e.dy > 0) ? Handled::yes : Handled::no; }));
}

Spinner::Spinner(Plane & parent, Form form, std::string label, std::vector<std::string> options, std::function<int()> get_value,
                 std::function<void(int)> set_value, Color bg_color, Color fg_color)
    : Spinner(parent, form, std::move(label), 0, std::max(0, static_cast<int>(options.size()) - 1), std::move(get_value), std::move(set_value),
              bg_color, fg_color) {
  options_ = std::move(options);
  numeric_ = false;
}

void Spinner::setOptions(std::vector<std::string> options) {
  options_ = std::move(options);
  max_value_ = std::max(0, static_cast<int>(options_.size()) - 1);
}

std::string Spinner::textOf(int value) const {
  if (!numeric_) return value >= 0 && value < static_cast<int>(options_.size()) ? options_[static_cast<size_t>(value)] : std::string();
  return std::to_string(value);
}

int Spinner::valueWidth() const {
  if (!numeric_) {
    int widest = 1;
    for (const std::string & o : options_) widest = std::max(widest, utf8::displayWidth(o));
    return widest;
  }
  auto w = static_cast<int>(std::to_string(max_value_).size());
  if (min_value_ < 0) w = std::max(w, static_cast<int>(std::to_string(min_value_).size()));
  return std::max(w, 1);
}

int Spinner::wheelStart() const {
  const auto label_width = utf8::displayWidth(label_);
  return label_width + (label_width > 0 ? 1 : 0);  // 1-column gap after a non-empty label
}

// A COMPACT wheel is its arrows and the widest value with a column of room each side; a WIDE one fills the plane it is given.
int Spinner::wheelWidth() const {
  if (form_ == Form::COMPACT) return 2 + valueWidth() + 2;
  return std::max(2 * 2 + 3, getDim().second - wheelStart());
}

int Spinner::preferredWidth() const { return wheelStart() + (form_ == Form::COMPACT ? wheelWidth() + 1 : 2 * 2 + valueWidth() + 2); }  // +1: blank column right of the wheel

// Where the slots of the wheel lie in `width` cells: one slot's width, how many each side of the middle, and the first slot's
// column (the arrows take the first and last cell or two).
Spinner::Slots Spinner::slots(int width) const {
  if (form_ == Form::COMPACT) return {1, std::max(1, width - 2), 0, 1};  // the one slot is the whole rim
  const int arrow = 2;
  const int inner = std::max(1, width - 2 * arrow);
  const int slot = std::clamp(valueWidth() + 2, 3, std::max(3, inner));
  const int sides = std::min(2, std::max(0, (inner / slot - 1) / 2));
  return {arrow, slot, sides, arrow + (inner - (2 * sides + 1) * slot) / 2};
}

Spinner::Where Spinner::hitAt(int col) const {
  col -= wheelStart();
  const int width = wheelWidth();
  const Slots s = slots(width);
  if (col < 0 || col >= width) return {};
  if (col < s.arrow) return {Hit::PREVIOUS, 0};
  if (col >= width - s.arrow) return {Hit::NEXT, 0};
  if (col >= s.first && col < s.first + (2 * s.sides + 1) * s.slot) return {Hit::ITEM, (col - s.first) / s.slot - s.sides};
  return {};
}

bool Spinner::valueAt(int offset, int & out) const {
  const int n = count();
  if (n <= 0) return false;
  const int base = get_value_() - min_value_;
  if (numeric_) {
    const int k = base + offset;
    out = min_value_ + k;
    return k >= 0 && k < n;
  }
  if (n <= std::min(std::abs(offset), 2) * 2) return false;  // fewer values than places: the rest stays bare
  out = ((base + offset) % n + n) % n + min_value_;
  return true;
}

void Spinner::turnFrom(int from, int to) {
  const int n = count();
  if (!animated_ || form_ == Form::COMPACT || n <= 0 || from == to) return;
  int d = numeric_ ? to - from : ((to - from) % n + n) % n;
  if (!numeric_ && d > n / 2) d -= n;
  from_ = static_cast<float>(std::clamp(d, -2, 2));
  start_ = std::chrono::steady_clock::now();
  active_ = true;
}

void Spinner::step(int delta) {
  const int n = count();
  if (n <= 0) return;
  const int now = get_value_();
  if (numeric_) set_value_(std::clamp(now + delta, min_value_, max_value_));
  else set_value_((now - min_value_ + (delta < 0 ? n - 1 : 1)) % n + min_value_);
}

void Spinner::turnTo(int offset) {
  int target = 0;
  if (offset == 0 || !valueAt(offset, target)) return;
  set_value_(target);
}

bool Spinner::hitsArrow(int screen_y, int screen_x) const {
  auto [pos_y, pos_x] = screenPosition();
  if (screen_y - pos_y != 0) return false;
  const Hit hit = hitAt(screen_x - pos_x).hit;
  return hit == Hit::PREVIOUS || hit == Hit::NEXT;
}

bool Spinner::press(int screen_y, int screen_x) {
  arrow_press_ = hitsArrow(screen_y, screen_x);
  return true;
}

bool Spinner::release(int screen_y, int screen_x) {
  arrow_press_ = false;
  auto [pos_y, pos_x] = screenPosition();
  auto [rows, cols] = getDim();
  auto y = screen_y - pos_y, x = screen_x - pos_x;
  if (y < 0 || y >= rows || x < 0 || x >= cols) return true;  // shouldn't happen - only reached while this is the click's own target
  const Where where = y == 0 ? hitAt(x) : Where{};
  if (where.hit == Hit::PREVIOUS || where.hit == Hit::NEXT) {
    cancelEditing();
    step(where.hit == Hit::PREVIOUS ? -1 : 1);
  } else if (where.hit == Hit::ITEM && where.offset != 0) {
    cancelEditing();
    turnTo(where.offset);
  } else if (where.hit == Hit::ITEM && numeric_) {
    editing_ = true;
    edit_buffer_.clear();
  } else {
    cancelEditing();
  }
  return true;
}

bool Spinner::wheel(bool up) {
  cancelEditing();
  step(up ? 1 : -1);
  return true;
}

bool Spinner::key(const KeyDown & e) {
  if (!editing_) return false;
  if (e.key == Key::Enter) {
    commitEdit();
  } else if (e.key == Key::Escape) {
    cancelEditing();
  } else if (e.key == Key::Backspace) {
    if (!edit_buffer_.empty()) edit_buffer_.pop_back();
  } else if (auto d = digit(e.key, 10); d >= 0 && !e.mods.ctrl && !e.mods.alt && !e.mods.meta) {
    typeDigit(d);
  } else {
    cancelEditing();
    return false;
  }
  return true;
}

bool Spinner::paste(const std::string & text) {
  if (!editing_) return false;
  for (char c : text) {
    if (!editing_) break;
    if (c >= '0' && c <= '9') typeDigit(c - '0');
  }
  return true;
}

void Spinner::typeDigit(int d) {
  edit_buffer_ += static_cast<char>('0' + d);
  if (parsedBuffer() * 10 > max_value_ || static_cast<int>(edit_buffer_.size()) >= valueWidth()) commitEdit();  // no further digit could apply
}

int Spinner::parsedBuffer() const {
  int parsed = 0;
  for (char ch : edit_buffer_) parsed = parsed * 10 + (ch - '0');
  return parsed;
}

void Spinner::commitEdit() {
  if (!edit_buffer_.empty()) set_value_(std::clamp(parsedBuffer(), min_value_, max_value_));
  cancelEditing();
}

std::string Spinner::fieldText() const {
  if (editing_ && !edit_buffer_.empty()) return edit_buffer_;
  return textOf(get_value_());
}

bool Spinner::render(const StyleProvider & styles, bool refresh) {
  const int value = get_value_();
  if (shown_ && value != current_value_) turnFrom(current_value_, value);
  if (!refresh && !active_ && shown_ && value == current_value_ && editing_ == current_editing_ && edit_buffer_ == current_edit_buffer_ &&
      focused_ == current_focused_ && wrong_ == current_wrong_)
    return false;
  draw(styles);
  shown_ = true;
  current_value_ = value;
  current_editing_ = editing_;
  current_edit_buffer_ = edit_buffer_;
  current_focused_ = focused_;
  current_wrong_ = wrong_;
  return true;
}

void Spinner::draw(const StyleProvider & styles) {
  Plane & plane = getPlane();
  const Palette look = paletteFor(plane.getStyles());
  const Color &ivory = look.face, &turned = look.turned, &lit = look.lit, &ink = look.ink;
  const bool wide = form_ == Form::WIDE;
  const int cols = getDim().second;
  // Blank the whole row first in the ambient colors - otherwise the gap after the label would show through as whatever a
  // freshly created plane's own base cell defaults to (see Plane::createChild()), not a blend-in blank.
  plane.clearFrosted();
  plane.setFgColor(fg_color_);
  plane.setBgColor(bg_color_);
  plane.putstr(0, 0, std::string(static_cast<size_t>(std::max(0, cols)), ' '));
  if (!label_.empty()) plane.putstr(0, 0, label_);

  const int x = wheelStart(), width = wheelWidth();
  const Slots w = slots(width);
  const int shown = 2 * w.sides + 1;
  // The slide: eased out over a moment, in whole cells.
  float shift = 0;
  if (active_) {
    const float t = std::chrono::duration<float>(std::chrono::steady_clock::now() - start_).count() / kSlideSeconds;
    if (t >= 1) active_ = false;
    else shift = from_ * (1 - t) * (1 - t);
  }
  const int cells = static_cast<int>(std::lround(shift * static_cast<float>(w.slot)));
  auto shade = [&](int distance) { return (focused_ && distance == 0 ? lit : ivory).blend(0.28f * static_cast<float>(distance), turned); };
  const int hi = width - w.arrow;  // the rim between the arrows
  plane.setFgColor(ink.blend(0.4f, turned));
  plane.setBgColor(turned.blend(0.5f, ivory));
  plane.putstr(0, x, std::string(static_cast<size_t>(width), ' '));
  const TextStyle arrow{TextFont::PROPORTIONAL, TextOverflow::CLIP, kPlainFace, TextAlign::CENTER};
  plane.putText(0, x, w.arrow, wide ? "◁" : "◂", arrow);
  plane.putText(0, x + width - w.arrow, w.arrow, wide ? "▷" : "▸", arrow);
  // One slot more either side while it slides, cut off at the arrows. A compact wheel's one slot spans its whole rim.
  for (int i = -1; i <= shown; i++) {
    const int offset = i - w.sides, distance = std::abs(offset);
    const int left = wide ? w.first + i * w.slot + cells : w.arrow, right = wide ? left + w.slot : hi;
    const int from = std::max(left, w.arrow), to = std::min(right, hi);
    if (to <= from) continue;
    if ((i < 0 || i >= shown) && cells == 0) continue;
    if (!wide && offset != 0) continue;
    const bool typing = editing_ && offset == 0 && cells == 0;
    Color background = shade(std::min(distance, 2));
    Color foreground = wrong_ && distance == 0 ? look.wrong : ink.blend(distance == 0 ? 0.0f : distance == 1 ? 0.45f : 0.7f, background);
    if (typing) {
      background = styles.highlight_bg_color;
      foreground = styles.highlight_fg_color;
    }
    plane.setBgColor(background);
    plane.setFgColor(foreground);
    plane.putstr(0, x + from, std::string(static_cast<size_t>(to - from), ' '));
    int value = 0;
    if (!valueAt(offset, value) && !typing) continue;
    TextFace face = distance == 0 ? kBoldFace : kPlainFace;
    if (distance == 0 && wide) face.zoom = 30;
    // A slot cut off at an arrow keeps its text against the cut-off side.
    const TextAlign align = (to - from == w.slot || !wide) ? TextAlign::CENTER : from > left ? TextAlign::RIGHT : TextAlign::LEFT;
    plane.putText(0, x + from, to - from, typing ? fieldText() : textOf(value), TextStyle{TextFont::PROPORTIONAL, TextOverflow::CLIP, face, align});
  }
}

}  // namespace cellui
