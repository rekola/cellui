#include <cellui/CellSlot.h>

#include <cellui/Plane.h>

#include <utility>

namespace cellui {

std::shared_ptr<const WriterSnapshot> CellSlotWriter::snapshot() const {
  if (auto snapshot = publisher_.snapshot()) return snapshot;
  static const auto inert = std::make_shared<const WriterSnapshot>();
  return inert;
}

bool CellSlotWriter::publish(std::shared_ptr<const scene::CellGrid> grid) {
  if (!grid) return false;
  return publisher_.publish(scene::Content(std::move(grid)));
}

CellSlot::CellSlot(Plane & plane, int row, int col, int rows, int cols, FrameRequester frame) {
  SlotLink link;
  if (!plane.attachCellSlot(row, col, rows, cols, std::move(frame), link)) return;
  node_ = std::move(link.node);
  publisher_ = node_.publisher();
  host_ = std::move(link.host);
}

CellSlot::CellSlot(CellSlot && other) noexcept
  : node_(std::exchange(other.node_, {})),
    publisher_(std::exchange(other.publisher_, {})),
    host_(std::move(other.host_)),
    writer_taken_(other.writer_taken_) { }

CellSlot & CellSlot::operator=(CellSlot && other) noexcept {
  if (this != &other) {
    close();
    node_ = std::exchange(other.node_, {});
    publisher_ = std::exchange(other.publisher_, {});
    host_ = std::move(other.host_);
    writer_taken_ = other.writer_taken_;
  }
  return *this;
}

template <class F>
void CellSlot::change(F && edit, bool ask_frame) {
  if (!node_) return;
  auto tx = node_.begin();
  edit(tx);
  tx.commit(ask_frame);
  if (auto host = host_.lock()) host->drain();
}

CellSlotWriter CellSlot::writer() {
  if (!node_ || writer_taken_) return CellSlotWriter();
  writer_taken_ = true;
  return CellSlotWriter(publisher_);
}

void CellSlot::setAllowed(bool allowed) {
  if (!open()) return;
  const bool showing = !allowed && (publisher_.allowed() || publisher_.fresh());
  change(
    [&](scene::Transaction & tx) {
      tx.show(node_, allowed);
      if (!allowed) tx.content(node_, scene::Content());
    },
    showing);
}

void CellSlot::setRect(int row, int col, int rows, int cols) {
  if (!open()) return;
  change(
    [&](scene::Transaction & tx) {
      tx.place(node_, scene::Position{row, col});
      tx.resize(node_, scene::Size{rows, cols});
    },
    false);
}

void CellSlot::clear() {
  if (!open()) return;
  change([&](scene::Transaction & tx) { tx.content(node_, scene::Content()); }, true);
}

void CellSlot::close() {
  if (!node_) return;
  change([&](scene::Transaction & tx) { tx.destroy(node_); }, false);
  node_ = scene::Node();
  publisher_ = scene::Publisher();
  host_.reset();
}

}  // namespace cellui
