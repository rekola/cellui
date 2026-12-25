#include <cellui/Widget.h>
#include <cellui/InputDispatcher.h>

#include <atomic>
#include <cstdlib>
#include <limits>

namespace cellui {
namespace {
// Allocations are unique even across displays on different UI threads. Only
// the registering UI thread can resolve a tag. Zero means no owner.
std::atomic<uint64_t> next_tag{1};
thread_local std::unordered_map<uint64_t, Widget *> owners;

uint64_t allocateTag() {
  uint64_t tag = next_tag.load(std::memory_order_relaxed);
  do {
    if (tag == std::numeric_limits<uint64_t>::max()) std::abort();
  } while (!next_tag.compare_exchange_weak(tag, tag + 1, std::memory_order_relaxed));
  return tag;
}
}  // namespace

Widget::OwnerRegistration::OwnerRegistration(Widget & widget) : tag(allocateTag()) {
  owners.emplace(tag, &widget);
}

void Widget::OwnerRegistration::reset() {
  if (tag) owners.erase(tag);
  tag = 0;
}

Widget * Widget::resolveOwnerTag(uint64_t tag) {
  const auto found = owners.find(tag);
  return found == owners.end() ? nullptr : found->second;
}

Widget::~Widget() {
  leaveRootRegistry();
  owner_registration_.reset();
  if (plane_) plane_->setOwnerTag(0);
  table_->kill();
  detach();
  // The children outlive it as roots of their own trees.
  std::vector<Widget *> orphans = std::move(children_);
  children_.clear();
  for (Widget * child : orphans) {
    child->parent_ = nullptr;
    child->epoch_++;
    registerSubtree(*child);
  }
}

void Widget::leaveRootRegistry() {
  if (dispatcher_) dispatcher_->unregisterRoot(*this);
}

SemanticInfo Widget::semanticInfo(Role role, std::string default_name) const {
  SemanticInfo info;
  info.role = role;
  info.name = accessible_name_.empty() ? std::move(default_name) : accessible_name_;
  info.description = tooltip();
  info.state.visible = shown();
  info.state.enabled = enabled();
  info.state.focusable = focusable();
  const Widget * top = this;
  while (top->parent()) top = top->parent();
  if (top->dispatcher_) info.state.focused = top->dispatcher_->focused() == this;
  if (info.state.focusable) info.actions.push_back(Action::Focus);
  return info;
}

SemanticInfo Widget::semantics() const { return semanticInfo(Role::None); }

bool Widget::semanticActionAvailable() const {
  const Widget * top = this;
  const ModalDialog * dialog = dialog_;
  for (; top->parent(); top = top->parent()) {
    if (!dialog) dialog = top->parent()->dialog_;
  }
  return shown() && enabled() && (top->dispatcher_ ? top->dispatcher_->activeModal() : top->modal_) == dialog;
}

ActionResult Widget::perform(const ActionRequest & request) {
  if (request.action != Action::Focus) return ActionResult::Unsupported;
  if (!semanticActionAvailable() || !canFocus() || !root().dispatcher_) return ActionResult::Unavailable;
  root().dispatcher_->setFocus(this);
  return ActionResult::Applied;
}

void Widget::setActiveModal(ModalDialog * dialog) {
  Widget & top = root();
  top.modal_ = dialog;
  if (top.dispatcher_) top.dispatcher_->modalChanged(top);
}

}  // namespace cellui
