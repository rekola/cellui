#include <cellui/Slot.h>

#include <climits>
#include <utility>

namespace cellui {

scene::Effects pictureSlotEffects(uint64_t key, scene::Size size) {
  scene::Effects effects;
  effects.picture = scene::PicturePlacement{key, {}, INT_MIN, INT_MAX, size.rows, size.cols, true};
  return effects;
}

Slot::Slot(Slot && other) noexcept { *this = std::move(other); }

Slot & Slot::operator=(Slot && other) noexcept {
  if (this == &other) return *this;
  close();
  node_ = std::exchange(other.node_, {});
  publisher_ = std::exchange(other.publisher_, {});
  host_ = std::move(other.host_);
  other.host_.reset();
  key_ = other.key_;
  position_ = other.position_;
  size_ = other.size_;
  writer_taken_ = other.writer_taken_;
  allowed_ = other.allowed_;
  blanked_ = other.blanked_;
  asked_in_ = other.asked_in_;
  return *this;
}

void Slot::attach(SlotLink link, scene::Position position, scene::Size size) {
  node_ = std::move(link.node);
  publisher_ = node_.publisher();
  host_ = std::move(link.host);
  key_ = link.key;
  position_ = position;
  size_ = size;
}

bool Slot::pending() const {
  if (asked_in_ == 0) return false;
  const auto host = host_.lock();
  return host && host->frameStep() == asked_in_;
}

void Slot::setAllowed(bool allowed) {
  if (!open() || allowed == allowed_) return;
  const auto host = host_.lock();
  if (!host) return;
  if (!pending()) blanked_ = false;
  if (!allowed && (publisher_.allowed() || publisher_.fresh())) blanked_ = true;
  allowed_ = allowed;
  asked_in_ = host->frameStep();
  scene::Transaction & tx = host->slotChanges();
  tx.show(node_, allowed);
  if (!allowed) tx.content(node_, scene::Content());
}

void Slot::setRect(int row, int col, int rows, int cols) {
  const scene::Position position{row, col};
  const scene::Size size{rows, cols};
  if (!open() || (position == position_ && size == size_)) return;
  const auto host = host_.lock();
  if (!host) return;
  scene::Transaction & tx = host->slotChanges();
  if (!(position == position_)) tx.place(node_, position);
  const bool resized = !(size == size_);
  position_ = position;
  size_ = size;
  if (!resized) return;
  tx.resize(node_, size);
  if (key_ != 0) tx.effects(node_, pictureSlotEffects(key_, size));
}

void Slot::clear() {
  if (!open() || !node_.snapshot()) return;  // one no frame step has made yet holds nothing
  auto tx = node_.begin();
  tx.content(node_, scene::Content());
  tx.commit();
}

void Slot::close() {
  if (!node_) return;
  if (const auto host = host_.lock()) {
    host->retire(node_);
    host->slotChanges().destroy(node_);
  }
  node_ = scene::Node();
  publisher_ = scene::Publisher();
  host_.reset();
}

}  // namespace cellui
