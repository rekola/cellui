#include <cellui/ValueControl.h>

#include <cellui/Input.h>
#include <cellui/TextInput.h>
#include <cellui/Utf8.h>

#include <algorithm>
#include <cmath>

namespace cellui {

ValueControl::ValueControl(ChildOf parent, std::string caption, ValueScale scale)
    : Widget(parent), caption_(std::move(caption)), scale_(std::move(scale)) { init(); }

ValueControl::ValueControl(Plane & parent, std::string caption, ValueScale scale)
    : Widget(parent), caption_(std::move(caption)), scale_(std::move(scale)) { init(); }

void ValueControl::init() {
  value_ = defaultValue();
  setFocusable(true);
  handle<FocusIn>([this](const FocusIn &, EventContext &) {
    focused_ = true;
    render();
    return Handled::no;
  });
  handle<FocusOut>([this](const FocusOut &, EventContext &) {
    focused_ = false;
    closeEntry(false);
    render();
    return Handled::no;
  });
  handle<Enter>([this](const Enter &, EventContext &) {
    hovered_ = true;
    render();
    return Handled::no;
  });
  handle<Leave>([this](const Leave &, EventContext &) {
    hovered_ = false;
    render();
    return Handled::no;
  });
  handle<StylesChanged>([this](const StylesChanged &, EventContext &) {
    render();
    return Handled::no;
  });
  handle<MouseDown>([this](const MouseDown & e, EventContext & ctx) {
    if (e.button == 3) {
      menu_requested.emit(e.row, e.col);
      return Handled::yes;
    }
    if (e.button != 1) return Handled::no;
    closeEntry(false);
    const bool again = last_press_ >= 0 && ctx.time - last_press_ <= TextInput::kDoubleClickSeconds;
    last_press_ = again ? -1.0 : ctx.time;
    if (again) {
      reset();
      return Handled::yes;
    }
    pressed_ = true;
    drag_y_ = e.y;
    drag_x_ = e.x;
    drag_start_ = value_;
    drag_fraction_ = fraction();
    return Handled::yes;
  });
  handle<MouseMove>([this](const MouseMove & e, EventContext &) {
    if (!pressed_ || !(e.buttons & 1u)) return Handled::no;
    auto alive = life();
    if (!dragging_) {
      if (std::fabs(e.y - drag_y_) < 0.25f && std::fabs(e.x - drag_x_) < 0.5f) return Handled::yes;
      dragging_ = true;
      last_press_ = -1.0;
      turn_began.emit();
      if (alive.expired()) return Handled::yes;
    }
    const auto [row, col] = screenPosition();
    const auto place = e.mods.shift ? std::nullopt : fractionAt(e.x - static_cast<float>(col), e.y - static_cast<float>(row));
    if (place) drag_fraction_ = *place;
    else drag_fraction_ = std::clamp(drag_fraction_ + (drag_y_ - e.y) * dragPerRow() * (e.mods.shift ? 0.12f : 1.0f), 0.0f, 1.0f);
    drag_y_ = e.y;
    drag_x_ = e.x;
    user(scale_.snap(scale_.value(drag_fraction_)));
    return Handled::yes;
  });
  handle<MouseUp>([this](const MouseUp & e, EventContext &) {
    if (e.button != 1 || !pressed_) return Handled::no;
    if (!dragging_) {
      const auto [row, col] = screenPosition();
      if (auto place = fractionAt(e.x - static_cast<float>(col), e.y - static_cast<float>(row))) {
        pressed_ = false;
        user(scale_.snap(scale_.value(*place)));
        return Handled::yes;
      }
    }
    endDrag();
    return Handled::yes;
  });
  handle<Wheel>([this](const Wheel & e, EventContext &) {
    if (e.dy == 0 || entering()) return Handled::no;
    user(scale_.stepped(value_, e.dy > 0 ? 1 : -1, e.mods.shift));
    return Handled::yes;
  });
  handle<KeyDown>([this](const KeyDown & e, EventContext &) { return key(e); });
  handle<Composition>([this](const Composition & e, EventContext &) {
    if (!entry_) return Handled::no;
    entry_->compose(e.text, e.start, e.length);
    render();
    return Handled::yes;
  });
  handle<Paste>([this](const Paste & e, EventContext &) {
    if (!entry_) return Handled::no;
    entry_->insert(e.text);
    render();
    return Handled::yes;
  });
}

Handled ValueControl::key(const KeyDown & e) {
  if (entry_) {
    if (e.key == Key::Enter) closeEntry(true);
    else if (e.key == Key::Escape || (e.mods.ctrl && e.key == 'g')) closeEntry(false);
    else if (e.key == Key::Tab) return Handled::no;
    else if (entry_->key(e, keymapProfile())) render();
    return Handled::yes;  // nothing typed here is a shortcut
  }
  if (dragging_ && e.key == Key::Escape) {
    auto alive = life();
    user(drag_start_);
    if (!alive.expired()) endDrag();
    return Handled::yes;
  }
  if (e.mods.ctrl || e.mods.alt || e.mods.meta) return Handled::no;
  if (e.key == Key::Up || e.key == Key::Down) {
    user(scale_.stepped(value_, e.key == Key::Up ? 1 : -1, e.mods.shift));
  } else if (e.key == Key::Enter && !e.mods.shift) {
    if (!e.repeat) startEntry();
  } else if ((e.key == Key::Delete || e.key == Key::Backspace) && !e.mods.shift) {
    reset();
  } else {
    return Handled::no;
  }
  return Handled::yes;
}

void ValueControl::endDrag() {
  pressed_ = false;
  if (!dragging_) return;
  dragging_ = false;
  auto alive = life();
  turn_ended.emit();
  if (!alive.expired()) render();
}

void ValueControl::user(float value) {
  if (value == value_ || !enabled()) return;
  value_ = value;
  render();
  semanticsChanged(SemanticChange::Value);
  changed.emit(value);
}

void ValueControl::reset() { user(defaultValue()); }

void ValueControl::startEntry() {
  if (entry_ || !enabled()) return;
  entry_.emplace();
  entry_->setText(scale_.text(value_));
  entry_->selectAll();  // the first key replaces it
  render();
}

void ValueControl::closeEntry(bool take) {
  if (!entry_) return;
  const auto text = entry_->text();
  entry_.reset();
  auto alive = life();
  if (take) {
    if (auto value = scale_.read(text)) user(*value);
  }
  if (!alive.expired()) render();
}

std::optional<std::pair<int, int>> ValueControl::textCursor() const {
  if (!entry_ || !entry_cursor_ || !enabled()) return std::nullopt;
  const auto [row, col] = screenPosition();
  return std::pair(row + entry_cursor_->first, col + entry_cursor_->second);
}

void ValueControl::setValue(float value) {
  if (value == value_) return;
  value_ = value;
  semanticsChanged(SemanticChange::Value);
  render();
}

void ValueControl::setScale(ValueScale scale) {
  scale_ = std::move(scale);
  render();
}

void ValueControl::setCaption(std::string caption) {
  if (caption == caption_) return;
  caption_ = std::move(caption);
  render();
}

void ValueControl::setSkin(ControlSkin skin) {
  skin_ = std::move(skin);
  render();
}

SemanticInfo ValueControl::semantics() const {
  auto info = semanticInfo(Role::SpinButton, caption_);
  info.value = RangeValue{static_cast<double>(value_), static_cast<double>(scale_.gain_db ? 0.0f : scale_.min),
                          static_cast<double>(scale_.gain_db ? scale_.value(1.0f) : scale_.max),
                          scale_.step > 0.0f ? std::optional<double>(static_cast<double>(scale_.step)) : std::nullopt};
  info.actions.push_back(Action::SetValue);
  return info;
}

ActionResult ValueControl::perform(const ActionRequest & request) {
  if (request.action != Action::SetValue) return Widget::perform(request);
  if (!semanticActionAvailable()) return ActionResult::Unavailable;
  std::optional<float> value;
  if (auto number = std::get_if<double>(&request.argument)) value = scale_.snap(static_cast<float>(*number));
  else if (auto whole = std::get_if<int64_t>(&request.argument)) value = scale_.snap(static_cast<float>(*whole));
  else if (auto text = std::get_if<std::string>(&request.argument)) value = scale_.read(*text);
  if (!value || !std::isfinite(*value)) return ActionResult::InvalidArgument;
  user(*value);
  return ActionResult::Applied;
}

void ValueControl::render() {
  if (!hasPlane()) return;
  const auto [rows, cols] = getDim();
  if (rows <= 0 || cols <= 0) return;
  const ControlLook look(skin_, getPlane().getStyles(), enabled());
  setBgColor(look.background);
  setFgColor(look.ink);
  erase();
  fill();
  entry_cursor_.reset();
  draw(look);
  invalidate();
}

void ValueControl::drawCaption(const ControlLook & look, int row, int col, int cols, bool left) {
  const auto shown = utf8::truncateToWidth(caption_, cols);
  const int width = utf8::displayWidth(shown);
  const bool lit = focused_ && enabled();
  setFgColor(lit ? look.focus_ink : look.quiet);
  setBgColor(lit ? look.focus : look.background);
  putstr(row, col + (left ? 0 : (cols - width) / 2), shown);
  setBgColor(look.background);
}

void ValueControl::drawReading(const ControlLook & look, int row, int col, int cols, bool left) {
  if (cols <= 0) return;
  if (!entry_) {
    setFgColor(look.ink);
    const auto shown = utf8::truncateToWidth(scale_.text(value_), cols);
    putstr(row, col + (left ? 0 : (cols - utf8::displayWidth(shown)) / 2), shown);
    return;
  }
  const auto view = entry_->view(cols);
  entry_cursor_ = {row, col + std::min(view.cursor_column, cols - 1)};
  setFgColor(look.screen_ink);
  setBgColor(look.screen);
  putstr(row, col, utf8::padToWidth(view.text, cols));
  setFgColor(look.focus_ink);
  setBgColor(look.focus);
  // The part of the text between two columns.
  const auto between = [&](int begin, int end) {
    std::string out;
    int at = 0;
    for (const std::string & cluster : utf8::clusters(view.text)) {
      if (at >= begin && at < std::min(end, cols)) out += cluster;
      at += utf8::displayWidth(cluster);
    }
    return out;
  };
  if (view.composed_end > view.composed_begin) {
    setFgColor(look.screen_ink);
    setBgColor(look.screen);
    setUnderline(true);
    putstr(row, col + view.composed_begin, between(view.composed_begin, view.composed_end));
    setUnderline(false);
    setFgColor(look.focus_ink);
    setBgColor(look.focus);
  }
  if (view.selection_end > view.selection_begin) {
    setUnderline(view.composedAt(view.selection_begin));
    putstr(row, col + view.selection_begin, between(view.selection_begin, view.selection_end));
  } else {
    const int at = std::min(view.cursor_column, cols - 1);
    const std::string under = view.composedAt(at) ? between(at, at + 1) : " ";
    setUnderline(view.composedAt(at));
    putstr(row, col + at, under.empty() ? " " : under);
  }
  setUnderline(false);
  setBgColor(look.background);
}

}  // namespace cellui
