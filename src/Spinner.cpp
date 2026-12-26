#include <cellui/Spinner.h>
#include <cellui/StageStats.h>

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
  handle<MouseDown>([this](const MouseDown & e, EventContext &) { return e.button == 1 && press(e.row, e.col) ? Handled::yes : Handled::no; });
  // A drag with the button held follows the pointer on or off an arrow.
  handle<MouseMove>([this](const MouseMove & e, EventContext &) { return (e.buttons & 1) && press(e.row, e.col) ? Handled::yes : Handled::no; });
  handle<MouseUp>([this](const MouseUp & e, EventContext &) { return e.button == 1 && release(e.row, e.col) ? Handled::yes : Handled::no; });
  handle<Paste>([this](const Paste & e, EventContext &) { return paste(e.text) ? Handled::yes : Handled::no; });
  handle<Wheel>([this](const Wheel & e, EventContext &) { return e.dy != 0 && wheel(e.dy > 0) ? Handled::yes : Handled::no; });
}

Spinner::Spinner(Plane & parent, Form form, std::string label, std::vector<std::string> options, std::function<int()> get_value,
                 std::function<void(int)> set_value, Color bg_color, Color fg_color)
    : Spinner(parent, form, std::move(label), 0, std::max(0, static_cast<int>(options.size()) - 1), std::move(get_value), std::move(set_value),
              bg_color, fg_color) {
  options_ = std::move(options);
  numeric_ = false;
}

SemanticInfo Spinner::semantics() const {
  auto info = semanticInfo(Role::SpinButton, label_);
  const int value = get_value_();
  if (numeric_) info.value = RangeValue{static_cast<double>(value), static_cast<double>(min_value_), static_cast<double>(max_value_), 1};
  else info.value = textOf(value);
  info.state.invalid = wrong_;
  info.state.focused = info.state.visible && info.state.enabled && focused_;
  info.actions.push_back(numeric_ ? Action::SetValue : Action::Select);
  return info;
}

ActionResult Spinner::perform(const ActionRequest & request) {
  if (request.action != (numeric_ ? Action::SetValue : Action::Select)) return Widget::perform(request);
  if (!semanticActionAvailable()) return ActionResult::Unavailable;
  auto value = std::get_if<int64_t>(&request.argument);
  if (!value || *value < min_value_ || *value > max_value_ || (!numeric_ && options_.empty())) return ActionResult::InvalidArgument;
  cancelEditing();
  changeValue(static_cast<int>(*value));
  return ActionResult::Applied;
}

void Spinner::changeValue(int value) {
  auto alive = life();
  auto set = set_value_;
  set(value);
  if (!alive.expired()) semanticsChanged(SemanticChange::Value);
}

void Spinner::setOptions(std::vector<std::string> options) {
  options_ = std::move(options);
  max_value_ = std::max(0, static_cast<int>(options_.size()) - 1);
  semanticsChanged(SemanticChange::Model);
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
  if (!animated_ || n <= 0 || from == to) return;
  int d = numeric_ ? to - from : ((to - from) % n + n) % n;
  if (!numeric_ && d > n / 2) d -= n;
  from_ = static_cast<float>(std::clamp(d, -2, 2));
  start_ = uiNow();
  active_ = true;
}

void Spinner::step(int delta) {
  const int n = count();
  if (n <= 0) return;
  const int now = get_value_();
  if (numeric_) changeValue(std::clamp(now + delta, min_value_, max_value_));
  else changeValue((now - min_value_ + (delta < 0 ? n - 1 : 1)) % n + min_value_);
}

void Spinner::turnTo(int offset) {
  int target = 0;
  if (offset == 0 || !valueAt(offset, target)) return;
  changeValue(target);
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
  const bool commit = !edit_buffer_.empty();
  const int value = commit ? std::clamp(parsedBuffer(), min_value_, max_value_) : 0;
  cancelEditing();
  if (commit) changeValue(value);
}

std::string Spinner::fieldText() const {
  if (editing_ && !edit_buffer_.empty()) return edit_buffer_;
  return textOf(get_value_());
}

bool Spinner::render(const StyleProvider & styles, bool refresh) {
  const int value = get_value_();
  if (styles.reducedMotion()) {
    refresh |= active_;  // repaint the resting value when a slide is stopped
    active_ = false;
  } else if (shown_ && value != current_value_) turnFrom(current_value_, value);
  if (!refresh && !active_ && shown_ && value == current_value_ && editing_ == current_editing_ && edit_buffer_ == current_edit_buffer_ &&
      focused_ == current_focused_ && wrong_ == current_wrong_)
    return false;
  StageTimer animation(Stage::DECORATIVE_ANIMATION, active_ && !refresh && shown_ && value == current_value_ &&
      editing_ == current_editing_ && edit_buffer_ == current_edit_buffer_ && focused_ == current_focused_ && wrong_ == current_wrong_);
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
  // The slide: eased out over a moment. Where the display scrolls smoothly the rim is a plane of its own shifted by the
  // fraction of a cell; elsewhere the slots move by whole cells.
  float shift = 0;
  if (active_) {
    const float t = std::chrono::duration<float>(uiNow() - start_).count() / kSlideSeconds;
    if (t >= 1) active_ = false;
    else shift = from_ * (1 - t) * (1 - t);
  }
  const bool smooth = plane.smoothScroll();
  const float moved = shift * static_cast<float>(w.slot);  // in cells, to the right of the resting place
  const int cells = smooth ? static_cast<int>(std::ceil(moved)) : static_cast<int>(std::lround(moved));
  const int rim = width - 2 * w.arrow;  // the cells between the arrows
  // The look follows how far a slot is from the middle (in slots, not whole places), so a slot's colours, weight and size change
  // with the slide and not when it reaches a place.
  auto shade = [&](float distance) {
    const Color base = focused_ ? lit.blend(std::min(distance, 1.0f), ivory) : ivory;
    return base.blend(0.28f * std::min(distance, 2.0f), turned);
  };
  auto dimming = [](float distance) { return distance <= 1 ? 0.45f * distance : 0.45f + 0.25f * (std::min(distance, 2.0f) - 1); };
  plane.setFgColor(ink.blend(0.4f, turned));
  plane.setBgColor(turned.blend(0.5f, ivory));
  plane.putstr(0, x, std::string(static_cast<size_t>(width), ' '));
  const TextStyle arrow{TextFont::PROPORTIONAL, TextOverflow::CLIP, kPlainFace, TextAlign::CENTER};
  plane.putText(0, x, w.arrow, wide ? "◁" : "◂", arrow);
  plane.putText(0, x + width - w.arrow, w.arrow, wide ? "▷" : "▸", arrow);

  // The slots go on the rim plane (columns counted from the first cell between the arrows) or straight on this one.
  Plane * target = &plane;
  int origin = x + w.arrow;
  int room = rim;
  if (smooth) {
    if (!rim_plane_) rim_plane_ = plane.createChild();
    rim_plane_->setVisible(true);
    plane.placeChild(*rim_plane_, 0, origin);
    room = rim + 1;  // the plane keeps one column beyond its size, to shift into view
    rim_plane_->resize(1, rim);
    rim_plane_->setScrollOffset(0.0, static_cast<double>(cells) - static_cast<double>(moved));
    rim_plane_->erase();
    // A plane starts out dark: lay the rim's own colour over all of it, since the slots do not reach everywhere.
    rim_plane_->setFgColor(ink.blend(0.4f, turned));
    rim_plane_->setBgColor(turned.blend(0.5f, ivory));
    rim_plane_->putstr(0, 0, std::string(static_cast<size_t>(room), ' '));
    target = rim_plane_.get();
    origin = 0;
  } else if (rim_plane_) {
    rim_plane_->setVisible(false);
  }
  // The slots show only inside the window of the ones shown at rest, so what slides in does so from its edge and the rim
  // beyond stays bare.
  const int window_left = std::max(0, w.first - w.arrow), window_right = std::min(smooth ? room : rim, window_left + shown * w.slot);
  // Two slots more either side while it slides, cut off at the rim. A compact wheel's one slot spans its whole rim, so only the
  // value slides.
  for (int i = -2; i <= shown + 1; i++) {
    const int offset = i - w.sides;
    const float distance = std::fabs(static_cast<float>(offset) + shift);  // from the middle, in slots
    const int left = w.first - w.arrow + i * w.slot + cells, right = left + w.slot;
    const int from = std::max(left, window_left), to = std::min(right, window_right);
    if (to <= from) continue;
    if ((i < 0 || i >= shown) && cells == 0) continue;
    const bool typing = editing_ && offset == 0 && cells == 0;
    Color background = shade(distance);
    Color foreground = wrong_ && distance < 0.5f ? look.wrong : ink.blend(dimming(distance), background);
    if (typing) {
      background = styles.highlight_bg_color;
      foreground = styles.highlight_fg_color;
    }
    target->setBgColor(background);
    target->setFgColor(foreground);
    target->putstr(0, origin + from, std::string(static_cast<size_t>(to - from), ' '));
    int value = 0;
    if (!valueAt(offset, value) && !typing) continue;
    const float nearness = 1.0f - std::min(distance, 1.0f);
    TextFace face = kPlainFace;
    face.weight = kPlainFace.weight + static_cast<int>(std::lround(static_cast<float>(kBoldFace.weight - kPlainFace.weight) * nearness));
    if (wide) face.zoom = static_cast<uint8_t>(std::lround(30.0f * nearness));
    // A slot cut off at the rim keeps its text against the cut-off side.
    const TextAlign align = to - from == w.slot ? TextAlign::CENTER : from > left ? TextAlign::RIGHT : TextAlign::LEFT;
    target->putText(0, origin + from, to - from, typing ? fieldText() : textOf(value), TextStyle{TextFont::PROPORTIONAL, TextOverflow::CLIP, face, align});
  }
}

}  // namespace cellui
