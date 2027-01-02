#include <cellui/Cards.h>

#include <cstdlib>

namespace cellui {

void Cards::init() {
  setFocusable(true);
  activated_ = view_.activated.connect([this](int section, int index) { activated.emit(section, index); });
  handle<FocusIn>([this](const FocusIn &, EventContext &) {
    setFocused(true);
    return Handled::no;
  });
  handle<FocusOut>([this](const FocusOut &, EventContext &) {
    setFocused(false);
    return Handled::no;
  });
  handle<StylesChanged>([this](const StylesChanged &, EventContext &) {
    view_.invalidate();
    render();
    return Handled::no;
  });
  handle<FrameStarted>([this](const FrameStarted &, EventContext &) {
    if (draw_due_ || view_.animating()) render();
    return Handled::no;
  });
  handle<KeyDown>([this](const KeyDown & e, EventContext &) { return keyDown(e) ? Handled::yes : Handled::no; });
  handle<Wheel>([this](const Wheel & e, EventContext &) { return wheel(e) ? Handled::yes : Handled::no; });
  handle<MouseDown>([this](const MouseDown & e, EventContext &) {
    if (e.button != 1) return Handled::no;
    on_bar_ = view_.press(e.row, e.col);
    if (!on_bar_) view_.stopAt(e.row);
    if (!on_bar_) view_.setPressed(view_.cardAt(e.row, e.col));
    render();
    return Handled::yes;
  });
  handle<MouseMove>([this](const MouseMove & e, EventContext &) {
    if (!(e.buttons & 1u)) return Handled::no;
    if (on_bar_) view_.drag(e.row, e.col);
    else if (view_.pressed()) view_.setPressed(view_.cardAt(e.row, e.col));
    else return Handled::no;
    render();
    return Handled::yes;
  });
  handle<MouseUp>([this](const MouseUp & e, EventContext &) {
    if (e.button != 1) return Handled::no;
    if (on_bar_) {
      on_bar_ = false;
      view_.release(e.row, e.col);
      render();
      return Handled::yes;
    }
    const auto pressed = view_.pressed();
    if (!pressed) return Handled::no;
    view_.setPressed(std::nullopt);
    const auto over = view_.cardAt(e.row, e.col);
    if (over && *over == *pressed) view_.click(*pressed);
    render();
    return Handled::yes;
  });
}

namespace {
std::string sectionId(int s) { return "s" + std::to_string(s); }
std::string cardId(int s, int i) { return sectionId(s) + "/" + std::to_string(i); }
}  // namespace

std::vector<SemanticPart> Cards::semanticParts() const {
  std::vector<SemanticPart> parts;
  const auto & sections = view_.sections();
  for (size_t s = 0; s < sections.size(); s++) {
    SemanticPart group;
    group.id = sectionId(static_cast<int>(s));
    group.role = Role::Group;
    group.name = sections[s].heading;
    group.value = sections[s].note;
    for (size_t i = 0; i < sections[s].cards.size(); i++) {
      const CardContent & content = sections[s].cards[i];
      SemanticPart card;
      card.id = cardId(static_cast<int>(s), static_cast<int>(i));
      card.role = Role::Card;
      card.name = content.title;
      card.value = content.value;
      card.state.selected = view_.cursor() == CardPos{static_cast<int>(s), static_cast<int>(i)};
      card.actions = {Action::Select, Action::Press};
      SemanticPart subtitle;
      subtitle.id = card.id + "/subtitle";
      subtitle.role = Role::Text;
      subtitle.name = "Subtitle";
      subtitle.value = content.subtitle;
      SemanticPart change;
      change.id = card.id + "/change";
      change.role = Role::Text;
      change.name = "Change";
      change.value = content.change;
      card.children = {std::move(subtitle), std::move(change)};
      group.children.push_back(std::move(card));
    }
    parts.push_back(std::move(group));
  }
  return parts;
}

ActionResult Cards::performPart(const std::string & id, const ActionRequest & request) {
  if (!semanticActionAvailable()) return ActionResult::Unavailable;
  const auto & sections = view_.sections();
  for (size_t s = 0; s < sections.size(); s++)
    for (size_t i = 0; i < sections[s].cards.size(); i++) {
      const CardPos pos{static_cast<int>(s), static_cast<int>(i)};
      if (id != cardId(pos.section, pos.index)) continue;
      if (request.action == Action::Select) {
        setCursor(pos);
        return ActionResult::Applied;
      }
      if (request.action == Action::Press) {
        setCursor(pos);
        activated.emit(pos.section, pos.index);
        return ActionResult::Applied;
      }
      return ActionResult::Unsupported;
    }
  return ActionResult::Unavailable;
}

}  // namespace cellui
