#include <cellui/CurveView.h>

#include <cellui/Input.h>
#include <cellui/InputEvents.h>
#include <cellui/TextInput.h>
#include <cellui/Utf8.h>

#include <algorithm>
#include <cmath>

namespace cellui {

namespace {
constexpr int kSamples = 512;
}

CurveView::CurveView(ChildOf parent, std::string name, const Charts & charts, ValueScale x, ValueScale y)
    : Widget(parent), charts_(charts), x_(std::move(x)), y_(std::move(y)) { init(std::move(name)); }
CurveView::CurveView(Plane & parent, std::string name, const Charts & charts, ValueScale x, ValueScale y)
    : Widget(parent), charts_(charts), x_(std::move(x)), y_(std::move(y)) { init(std::move(name)); }

void CurveView::init(std::string name) {
  setAccessibleName(std::move(name));
  setFocusable(true);
  handle<FocusIn>([this](const FocusIn &, EventContext &) {
    focused_ = true;
    render();
    return Handled::no;
  });
  handle<FocusOut>([this](const FocusOut &, EventContext &) {
    focused_ = false;
    render();
    return Handled::no;
  });
  handle<StylesChanged>([this](const StylesChanged &, EventContext &) {
    render();
    return Handled::no;
  });
  handle<MouseDown>([this](const MouseDown & e, EventContext & ctx) {
    if (e.button != 1) return Handled::no;
    if (handles_.empty()) return Handled::yes;
    const auto [row, col] = screenPosition();
    auto alive = life();
    choose(nearest(e.x - static_cast<float>(col), e.y - static_cast<float>(row)));
    if (alive.expired() || !hasHandle(selected_)) return Handled::yes;
    const bool again = last_press_ >= 0 && ctx.time - last_press_ <= TextInput::kDoubleClickSeconds;
    last_press_ = again ? -1.0 : ctx.time;
    if (again) {
      activated.emit(selected_);
      return Handled::yes;
    }
    pressed_ = true;
    drag_x_ = e.x;
    drag_y_ = e.y;
    auto & h = handles_[static_cast<size_t>(selected_)];
    start_x_ = h.x;
    start_y_ = h.y;
    drag_fx_ = x_.fraction(h.x_from + h.x);
    drag_fy_ = y_.fraction(h.y);
    return Handled::yes;
  });
  handle<MouseMove>([this](const MouseMove & e, EventContext &) {
    if (!pressed_ || !(e.buttons & 1u) || !hasHandle(selected_)) return Handled::no;
    const float dx = e.x - drag_x_, dy = e.y - drag_y_;
    auto alive = life();
    if (!dragging_) {
      if (std::fabs(dx) < 0.4f && std::fabs(dy) < 0.25f) return Handled::yes;
      dragging_ = true;
      last_press_ = -1.0;
      turn_began.emit();
      if (alive.expired() || !hasHandle(selected_)) return Handled::yes;
    }
    const float rate = e.mods.shift ? 0.15f : 1.0f;
    const auto cols = static_cast<float>(std::max(1, getDim().second)), rows = static_cast<float>(std::max(1, plotRows()));
    drag_fx_ = std::clamp(drag_fx_ + dx * rate / cols, 0.0f, 1.0f);
    drag_fy_ = std::clamp(drag_fy_ - dy * rate / rows, 0.0f, 1.0f);
    drag_x_ = e.x;
    drag_y_ = e.y;
    // Straight up or down leaves the other value exactly as it was.
    auto & h = handles_[static_cast<size_t>(selected_)];
    move(selected_, dx != 0.0f ? x_.value(drag_fx_) - h.x_from : h.x, dy != 0.0f ? y_.value(drag_fy_) : h.y);
    return Handled::yes;
  });
  handle<MouseUp>([this](const MouseUp & e, EventContext &) {
    if (e.button != 1 || !pressed_) return Handled::no;
    endDrag();
    return Handled::yes;
  });
  handle<Wheel>([this](const Wheel & e, EventContext &) {
    if (e.dy == 0 || !hasHandle(selected_) || wheeled.empty()) return Handled::no;
    wheeled.emit(selected_, e.dy > 0 ? 1 : -1, e.mods.shift);
    return Handled::yes;
  });
  handle<KeyDown>([this](const KeyDown & e, EventContext &) { return key(e); });
}

int CurveView::plotRows() const { return std::max(0, getDim().first - (marks_.empty() || getDim().first < 3 ? 0 : 1)); }

Handled CurveView::key(const KeyDown & e) {
  if (dragging_ && e.key == Key::Escape) {
    auto alive = life();
    move(selected_, start_x_, start_y_);
    if (!alive.expired()) endDrag();
    return Handled::yes;
  }
  if (e.mods.ctrl || e.mods.alt || e.mods.meta || handles_.empty()) return Handled::no;
  const int step = e.key == Key::Up || e.key == Key::Right ? 1 : -1;
  if (e.key == Key::Up || e.key == Key::Down) {
    if (!hasHandle(selected_)) return Handled::no;
    auto & h = handles_[static_cast<size_t>(selected_)];
    if (h.y_name.empty()) move(selected_, x_.stepped(h.x, step, e.mods.shift), h.y);
    else move(selected_, h.x, y_.stepped(h.y, step, e.mods.shift));
  } else if ((e.key == Key::Left || e.key == Key::Right) && e.mods.shift) {
    if (!hasHandle(selected_)) return Handled::no;
    auto & h = handles_[static_cast<size_t>(selected_)];
    move(selected_, x_.stepped(h.x, step, false), h.y);
  } else if (e.key == Key::Home || e.key == Key::End) {
    choose(std::clamp(selected_ + (e.key == Key::Home ? -1 : 1), 0, static_cast<int>(handles_.size()) - 1));
  } else if (e.key == Key::Enter) {
    if (!e.repeat) openForm();
  } else {
    return Handled::no;
  }
  return Handled::yes;
}

void CurveView::endDrag() {
  pressed_ = false;
  if (!dragging_) return;
  dragging_ = false;
  turn_ended.emit();
}

int CurveView::nearest(float x, float y) const {
  int best = -1;
  float close = 0.0f;
  const auto cols = static_cast<float>(getDim().second), rows = static_cast<float>(plotRows());
  for (size_t i = 0; i < handles_.size(); i++) {
    // A cell is about twice as high as it is wide.
    const float dx = x_.fraction(handles_[i].x_from + handles_[i].x) * cols - x, dy = 2.0f * ((1.0f - y_.fraction(handles_[i].y)) * rows - y);
    const float far = dx * dx + dy * dy;
    if (best >= 0 && far >= close) continue;
    best = static_cast<int>(i);
    close = far;
  }
  return best;
}

void CurveView::choose(int handle) {
  if (!hasHandle(handle) || handle == selected_) return;
  select(handle);
  chosen.emit(handle);
}

void CurveView::select(int handle) {
  if (handle == selected_) return;
  selected_ = handle;
  render();
}

void CurveView::move(int handle, float x, float y) {
  if (!hasHandle(handle) || !enabled()) return;
  auto & h = handles_[static_cast<size_t>(handle)];
  if (h.x_name.empty()) x = h.x;
  else if (x != h.x) x = h.x_from == 0.0f ? x_.snap(x) : std::max(0.0f, x);
  if (h.y_name.empty()) y = h.y;
  else if (y != h.y) y = y_.snap(y);
  if (x == h.x && y == h.y) return;
  h.x = x;
  h.y = y;
  semanticsChanged(SemanticChange::Value);
  render();
  moved.emit(handle, x, y);
}

void CurveView::openForm() {
  if (!enabled() || !shown() || !uiContext()) return;
  std::vector<UiContext::FormEntry> entries;
  struct Way { int handle; bool x; };
  std::vector<Way> ways;
  auto add = [&](int i, bool x) {
    auto & h = handles_[static_cast<size_t>(i)];
    const auto & scale = x ? x_ : y_;
    const auto & name = x ? h.x_name : h.y_name;
    if (name.empty()) return;
    entries.push_back({h.label.empty() ? name : h.label + " " + name, scale.text(x ? h.x : h.y),
                       [scale](const std::string & text) { return scale.read(text) ? std::string() : std::string("Not a value"); }});
    ways.push_back({i, x});
  };
  // All of them where they fit in a form, else those of the chosen one.
  for (int i = 0; i < static_cast<int>(handles_.size()); i++) {
    if (handles_.size() > 4 && i != selected_) continue;
    add(i, true);
    add(i, false);
  }
  const auto before = entries;
  auto alive = life();
  const auto texts = uiContext()->askForm(semantics().name, entries);
  if (alive.expired() || !texts) return;
  for (size_t i = 0; i < ways.size() && i < texts->size(); i++) {
    if ((*texts)[i] == before[i].text || !hasHandle(ways[i].handle)) continue;  // left alone: not rounded to its text
    const auto value = (ways[i].x ? x_ : y_).read((*texts)[i]);
    if (!value) continue;
    const auto & h = handles_[static_cast<size_t>(ways[i].handle)];
    move(ways[i].handle, ways[i].x ? *value : h.x, ways[i].x ? h.y : *value);
    if (alive.expired()) return;
  }
}

void CurveView::setCurve(const std::function<float(float)> & curve) {
  std::vector<float> values(kSamples);
  for (int i = 0; i < kSamples; i++) values[static_cast<size_t>(i)] = y_.fraction(curve(x_.value(static_cast<float>(i) / (kSamples - 1))));
  if (values == curve_) return;
  curve_ = std::move(values);
  render();
}

void CurveView::setHandles(std::vector<CurveHandle> handles) {
  auto same = [](const CurveHandle & a, const CurveHandle & b) {
    return a.label == b.label && a.x_name == b.x_name && a.y_name == b.y_name && a.x == b.x && a.y == b.y && a.off == b.off && a.x_from == b.x_from;
  };
  if (handles.size() == handles_.size() && std::equal(handles.begin(), handles.end(), handles_.begin(), same)) return;
  handles_ = std::move(handles);
  render();
}

void CurveView::setMarks(std::vector<std::pair<float, std::string>> marks) {
  if (marks == marks_) return;
  marks_ = std::move(marks);
  render();
}

void CurveView::setScales(ValueScale x, ValueScale y) {
  x_ = std::move(x);
  y_ = std::move(y);
  render();
}

void CurveView::setSkin(ControlSkin skin) {
  skin_ = std::move(skin);
  render();
}

SemanticInfo CurveView::semantics() const { return semanticInfo(Role::Group); }

std::vector<SemanticPart> CurveView::semanticParts() const {
  std::vector<SemanticPart> parts;
  for (size_t i = 0; i < handles_.size(); i++) {
    auto & h = handles_[i];
    auto add = [&](const std::string & name, const ValueScale & scale, float value, const char * way) {
      if (name.empty()) return;
      SemanticPart part;
      part.id = std::to_string(i) + way;
      part.role = Role::SpinButton;
      part.name = h.label.empty() ? name : h.label + " " + name;
      part.value = RangeValue{static_cast<double>(value), static_cast<double>(scale.value(0.0f)), static_cast<double>(scale.value(1.0f)), std::nullopt};
      part.state.enabled = enabled();
      part.state.visible = shown();
      part.state.selected = static_cast<int>(i) == selected_;
      part.actions = {Action::Select, Action::SetValue};
      parts.push_back(std::move(part));
    };
    add(h.x_name, x_, h.x, ".x");
    add(h.y_name, y_, h.y, ".y");
  }
  return parts;
}

ActionResult CurveView::performPart(const std::string & id, const ActionRequest & request) {
  for (int i = 0; i < static_cast<int>(handles_.size()); i++) {
    const bool x = id == std::to_string(i) + ".x";
    if (!x && id != std::to_string(i) + ".y") continue;
    if (request.action != Action::Select && request.action != Action::SetValue) return ActionResult::Unsupported;
    if (!semanticActionAvailable()) return ActionResult::Unavailable;
    if (request.action == Action::Select) {
      choose(i);
      return ActionResult::Applied;
    }
    const auto & scale = x ? x_ : y_;
    std::optional<float> value;
    if (auto number = std::get_if<double>(&request.argument)) value = static_cast<float>(*number);
    else if (auto text = std::get_if<std::string>(&request.argument)) value = scale.read(*text);
    if (!value) return ActionResult::InvalidArgument;
    auto & h = handles_[static_cast<size_t>(i)];
    move(i, x ? *value : h.x, x ? h.y : *value);
    return ActionResult::Applied;
  }
  return ActionResult::Unavailable;
}

// What a handle is filled with, and what is written on it.
std::pair<Color, Color> CurveView::handleColors(const ControlLook & look, int handle) const {
  auto & h = handles_[static_cast<size_t>(handle)];
  const bool lit = handle == selected_;
  if (lit && focused_ && enabled()) return {look.focus, look.focus_ink};
  if (h.label.empty()) return {h.off ? look.screen_ink : look.accent, look.screen};
  if (h.off) return {look.screen.blend(0.25f, look.screen_ink), look.screen_ink};
  return lit ? std::pair{look.accent, look.screen} : std::pair{look.screen.blend(0.45f, look.accent), look.ink};
}

void CurveView::render() {
  if (!hasPlane()) return;
  const auto [rows, cols] = getDim();
  if (rows <= 0 || cols <= 0) return;
  const ControlLook look(skin_, getPlane().getStyles(), enabled());
  setBgColor(look.screen);
  setFgColor(look.screen_ink);
  erase();
  fill();
  const int plot = plotRows();
  // Where the display draws pictures the handles are part of the curve's.
  int cell_h = 0, cell_w = 0;
  const bool picture = !curve_.empty() && plot > 0 && getPlane().cellPixelSize(cell_h, cell_w);
  std::vector<TraceMark> marks;
  if (picture) {
    const float cell = static_cast<float>(cell_h) / std::max(1.0f, static_cast<float>(getPlane().displayScale()));
    for (int i = 0; i < static_cast<int>(handles_.size()); i++) {
      auto & h = handles_[static_cast<size_t>(i)];
      const auto [color, ink] = handleColors(look, i);
      const float radius = cell * (h.label.empty() ? 0.24f : 0.42f) * (i == selected_ ? 1.15f : 1.0f);
      marks.push_back({x_.fraction(h.x_from + h.x), y_.fraction(h.y), radius, color, h.label, ink});
    }
    if (hasHandle(selected_)) std::rotate(marks.begin() + selected_, marks.begin() + selected_ + 1, marks.end());
  }
  if (!curve_.empty() && plot > 0) {
    TraceLook trace;
    trace.background = look.screen;
    trace.line = look.accent;
    trace.fill = look.accent;
    trace.range = std::pair{0.0f, 1.0f};
    trace.hdr_gain = 0.0f;
    trace.line_width = 2.0f;
    const std::vector<float> light(curve_.size(), 1.0f);
    trace.light = light;
    trace.marks = marks;
    charts_.drawTrace(getPlane(), 0, 0, plot, cols, curve_, trace, 0, plot, 1);
  }
  if (plot < rows) {
    setBgColor(look.screen);
    setFgColor(look.screen_ink);
    int free = 0;
    for (auto & [x, text] : marks_) {
      const int width = utf8::displayWidth(text);
      const int col = std::clamp(static_cast<int>(std::lround(x_.fraction(x) * static_cast<float>(cols))) - width / 2, 0, std::max(0, cols - width));
      if (col < free || col + width > cols) continue;  // no room beside the one before
      putstr(rows - 1, col, text);
      free = col + width + 1;
    }
  }
  if (picture) {
    markers_.clear();
    getPlane().setCornerRadius(3.0);
    invalidate();
    return;
  }
  while (markers_.size() < handles_.size()) markers_.push_back(getPlane().createChild());
  markers_.resize(handles_.size());
  for (size_t i = 0; i < handles_.size(); i++) {
    auto & marker = *markers_[i];
    auto & h = handles_[i];
    const bool lit = static_cast<int>(i) == selected_;
    const auto text = h.label.empty() ? std::string("●") : h.label;
    const int width = std::max(1, utf8::displayWidth(text));
    marker.resize(1, width);
    placeChild(marker, std::clamp(static_cast<int>((1.0f - y_.fraction(h.y)) * static_cast<float>(plot)), 0, std::max(0, plot - 1)),
               std::clamp(static_cast<int>(x_.fraction(h.x_from + h.x) * static_cast<float>(cols)) - (width - 1) / 2, 0, std::max(0, cols - width)));
    marker.erase();
    const auto [color, ink] = handleColors(look, static_cast<int>(i));
    const bool dot = h.label.empty() && !(lit && focused_ && enabled());
    marker.setBgColor(dot ? look.screen : color);
    marker.setFgColor(dot ? color : ink);
    marker.putstr(0, 0, text);
    if (lit) marker.moveToTop();
  }
  getPlane().setCornerRadius(3.0);
  invalidate();
}

}  // namespace cellui
