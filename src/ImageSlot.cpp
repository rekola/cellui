#include <cellui/ImageSlot.h>

#include <cellui/Plane.h>

#include <utility>

namespace cellui {

uint64_t nextImageVersion() {
  static std::atomic<uint64_t> version{ 0 };
  return version.fetch_add(1, std::memory_order_relaxed) + 1;
}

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
  return publisher_.publish(scene::Content(std::shared_ptr<const Image>(std::move(image))));
}

namespace {

scene::Effects slotEffects(uint64_t key, int rows, int cols) {
  scene::Effects effects;
  effects.picture = scene::PicturePlacement{ key, {}, INT_MIN, INT_MAX, rows, cols, true };
  return effects;
}

}  // namespace

ImageSlot::ImageSlot(Plane & plane, int row, int col, int rows, int cols, FrameRequester frame) {
  SlotLink link;
  if (!plane.attachImageSlot(row, col, rows, cols, std::move(frame), link)) return;
  node_ = std::move(link.node);
  publisher_ = node_.publisher();
  host_ = std::move(link.host);
  key_ = link.key;
}

ImageSlot::ImageSlot(ImageSlot && other) noexcept
  : node_(std::exchange(other.node_, {})),
    publisher_(std::exchange(other.publisher_, {})),
    host_(std::move(other.host_)),
    key_(other.key_),
    writer_taken_(other.writer_taken_) { }

ImageSlot & ImageSlot::operator=(ImageSlot && other) noexcept {
  if (this != &other) {
    close();
    node_ = std::exchange(other.node_, {});
    publisher_ = std::exchange(other.publisher_, {});
    host_ = std::move(other.host_);
    key_ = other.key_;
    writer_taken_ = other.writer_taken_;
  }
  return *this;
}

template <class F>
void ImageSlot::change(F && edit, bool ask_frame) {
  if (!node_) return;
  auto tx = node_.begin();
  edit(tx);
  tx.commit(ask_frame);
  if (auto host = host_.lock()) host->drain();
}

ImageSlotWriter ImageSlot::writer() {
  if (!node_ || writer_taken_) return ImageSlotWriter();
  writer_taken_ = true;
  return ImageSlotWriter(publisher_);
}

void ImageSlot::setAllowed(bool allowed) {
  if (!open()) return;
  // What was shown is gone when it is disallowed: a frame blanks it.
  const bool showing = !allowed && (publisher_.allowed() || publisher_.fresh());
  change(
    [&](scene::Transaction & tx) {
      tx.show(node_, allowed);
      if (!allowed) tx.content(node_, scene::Content());
    },
    showing);
}

void ImageSlot::setRect(int row, int col, int rows, int cols) {
  if (!open()) return;
  change([&](scene::Transaction & tx) {
    tx.place(node_, scene::Position{ row, col });
    tx.resize(node_, scene::Size{ rows, cols });
    tx.effects(node_, slotEffects(key_, rows, cols));
  }, false);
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

void ImageSlot::clear() {
  if (!open()) return;
  change([&](scene::Transaction & tx) { tx.content(node_, scene::Content()); }, true);
}

void ImageSlot::close() {
  if (!node_) return;
  change([&](scene::Transaction & tx) { tx.destroy(node_); }, false);
  node_ = scene::Node();
  publisher_ = scene::Publisher();
  host_.reset();
}

SlotGeometry ImageSlot::geometry() const {
  const auto snapshot = publisher_.snapshot();
  return snapshot ? snapshot->geometry : SlotGeometry{};
}

}  // namespace cellui
