#include <cellui/ImageSlot.h>

#include <cellui/Plane.h>

#include <utility>

namespace cellui {

std::shared_ptr<const WriterSnapshot> ImageSlotWriter::snapshot() const {
  if (auto snapshot = publisher_.snapshot()) return snapshot;
  static const auto inert = std::make_shared<const WriterSnapshot>();
  return inert;
}

bool ImageSlotWriter::publish(Picture picture) {
  if (picture.width <= 0 || picture.height <= 0) return false;
  // Built here, off the UI thread: nothing in it reaches the plane tree, the shared-picture registry or the stage
  // statistics.
  auto image = std::make_shared<Image>();
  image->width = picture.width;
  image->height = picture.height;
  image->pixels = std::move(picture.pixels);
  image->hdr = std::move(picture.hdr);
  image->hdr_scale = picture.hdr_scale;
  image->hdr_peak = picture.hdr_peak;
  image->version = nextImageVersion();
  image->optional_feature = feature_;
  return publisher_.publish(scene::Content(std::shared_ptr<const Image>(std::move(image))));
}

bool ImageSlotWriter::publish(std::shared_ptr<const Graphics> recording) {
  if (!recording) return false;
  return publisher_.publish(scene::GraphicsContent{std::move(recording), feature_});
}

ImageSlot::ImageSlot(Plane & plane, int row, int col, int rows, int cols, FrameRequester frame) {
  SlotLink link;
  if (plane.attachImageSlot(row, col, rows, cols, std::move(frame), link)) attach(std::move(link), {row, col}, {rows, cols});
}

ImageSlotWriter ImageSlot::writer(std::optional<OptionalFeature> feature) {
  if (!node_ || writer_taken_) return ImageSlotWriter();
  writer_taken_ = true;
  return ImageSlotWriter(publisher_, feature);
}

void ImageSlot::setPaused(bool paused) {
  if (auto host = host_.lock()) host->setPaused(node_, paused);
}

void ImageSlot::setPauseUnderBackdrop(bool on) {
  auto host = host_.lock();
  if (!host) return;
  host->setPauseUnderBackdrop(node_, on);
  if (!on) host->setPaused(node_, false);
}

SlotGeometry ImageSlot::geometry() const {
  const auto host = open() ? host_.lock() : nullptr;
  return host ? host->geometry(size_) : SlotGeometry{};
}

}  // namespace cellui
