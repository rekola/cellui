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

bool CellSlotWriter::publish(std::shared_ptr<const Graphics> recording) {
  if (!recording) return false;
  return publisher_.publish(scene::GraphicsContent{std::move(recording)});
}

CellSlot::CellSlot(Plane & plane, int row, int col, int rows, int cols, FrameRequester frame) {
  SlotLink link;
  if (plane.attachCellSlot(row, col, rows, cols, std::move(frame), link)) attach(std::move(link), {row, col}, {rows, cols});
}

CellSlotWriter CellSlot::writer() {
  if (!node_ || writer_taken_) return CellSlotWriter();
  writer_taken_ = true;
  return CellSlotWriter(publisher_);
}

}  // namespace cellui
