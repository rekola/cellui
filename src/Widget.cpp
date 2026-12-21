#include <cellui/Widget.h>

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

}  // namespace cellui
