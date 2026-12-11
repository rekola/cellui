#include <cellui/ImageSlot.h>

#include <cellui/Plane.h>

#include <utility>

namespace cellui {

uint64_t nextImageVersion() {
  static std::atomic<uint64_t> version{ 0 };
  return version.fetch_add(1, std::memory_order_relaxed) + 1;
}

std::shared_ptr<const Image> ImageSlotState::load() {
  std::shared_ptr<const Image> shown;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    shown = image_;
    fresh.store(false, std::memory_order_release);
  }
  if (shown) loads.fetch_add(1, std::memory_order_relaxed);
  return shown;
}

bool ImageSlotState::store(std::shared_ptr<const Image> picture) {
  std::shared_ptr<const Image> old;  // dropped after the lock: freeing a picture is not for under it
  const bool real = picture != nullptr;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (closed.load(std::memory_order_relaxed) || (picture && (!allowed.load(std::memory_order_relaxed) || paused.load(std::memory_order_relaxed)))) {
      dropped.fetch_add(1, std::memory_order_relaxed);
      return false;
    }
    old = std::move(image_);
    image_ = std::move(picture);
    fresh.store(true, std::memory_order_release);
  }
  if (real) stored.fetch_add(1, std::memory_order_relaxed);
  return true;
}

void ImageSlotState::setAllowed(bool on) {
  std::shared_ptr<const Image> old;  // dropped after the lock
  std::lock_guard<std::mutex> lock(mutex_);
  const bool was = allowed.exchange(on, std::memory_order_acq_rel);
  if (on && !was) remakeSnapshot();  // what was cleared is drawn again
  if (!on && image_) {
    old = std::move(image_);
    fresh.store(true, std::memory_order_release);
  }
}

void ImageSlotState::setPaused(bool on) {
  std::lock_guard<std::mutex> lock(mutex_);
  const bool was = paused.exchange(on, std::memory_order_acq_rel);
  if (was && !on) remakeSnapshot();  // a publish refused while paused is drawn again
}

void ImageSlotState::close() {
  std::shared_ptr<const Image> old;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    closed.store(true, std::memory_order_release);
    old = std::move(image_);
  }
}

void ImageSlotState::remakeSnapshot() {
  auto next = std::make_shared<WriterSnapshot>();
  next->generation = ++generation_;
  next->geometry = geometry_;
  next->style = style_;
  snapshot_ = std::move(next);
}

void ImageSlotState::setGeometry(const SlotGeometry & g) {
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!snapshot_ || !(g == geometry_)) {
      geometry_ = g;
      remakeSnapshot();
    }
  }
  has_pixels.store(!g.empty(), std::memory_order_release);
}

void ImageSlotState::setStyle(std::shared_ptr<const StyleProvider> style) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (snapshot_ && style == style_) return;
  style_ = std::move(style);
  remakeSnapshot();
}

std::shared_ptr<const WriterSnapshot> ImageSlotState::snapshotNow() {
  std::lock_guard<std::mutex> lock(mutex_);
  if (!snapshot_) remakeSnapshot();
  return snapshot_;
}

SlotGeometry ImageSlotState::geometryNow() {
  std::lock_guard<std::mutex> lock(mutex_);
  return geometry_;
}

std::shared_ptr<const WriterSnapshot> ImageSlotWriter::snapshot() const {
  if (state_) return state_->snapshotNow();
  static const auto inert = std::make_shared<const WriterSnapshot>();
  return inert;
}

bool ImageSlotWriter::publish(Picture picture) {
  if (!state_ || picture.width <= 0 || picture.height <= 0) return false;
  if (!open()) {
    state_->dropped.fetch_add(1, std::memory_order_relaxed);
    return false;
  }
  // Built here, off the lock and off the UI thread: nothing in it reaches the plane tree, the shared-picture
  // registry or the stage statistics.
  auto image = std::make_shared<Image>();
  image->width = picture.width;
  image->height = picture.height;
  image->pixels = std::move(picture.pixels);
  image->hdr = std::move(picture.hdr);
  image->hdr_scale = picture.hdr_scale;
  image->hdr_peak = picture.hdr_peak;
  image->version = nextImageVersion();
  if (!state_->store(std::move(image))) return false;
  state_->frame.request();
  return true;
}

SlotGeometry slotGeometryFor(const Plane & plane, int rows, int cols) {
  SlotGeometry g;
  int cell_h = 0, cell_w = 0;
  if (rows > 0 && cols > 0 && plane.cellPixelSize(cell_h, cell_w)) {
    g.width = cols * cell_w;
    g.height = rows * cell_h;
    g.cell_width = cell_w;
    g.cell_height = cell_h;
  }
  g.scale = plane.displayScale();
  g.hdr = plane.hdrPictures();
  return g;
}

void ImageSlotState::setCells(int rows, int cols) {
  std::lock_guard<std::mutex> lock(mutex_);
  cell_rows_ = rows;
  cell_cols_ = cols;
}

std::pair<int, int> ImageSlotState::cellsNow() {
  std::lock_guard<std::mutex> lock(mutex_);
  return { cell_rows_, cell_cols_ };
}

ImageSlot::ImageSlot(Plane & plane, int row, int col, int rows, int cols, FrameRequester frame)
  : plane_(&plane), state_(std::make_shared<ImageSlotState>(std::move(frame))) {
  state_->setGeometry(slotGeometryFor(plane, rows, cols));
  if (!plane.attachImageSlot(state_, row, col, rows, cols)) {
    state_->close();
    plane_ = nullptr;
  }
}

ImageSlot & ImageSlot::operator=(ImageSlot && other) noexcept {
  if (this != &other) {
    close();
    plane_ = other.plane_;
    state_ = std::move(other.state_);
    other.plane_ = nullptr;
  }
  return *this;
}

ImageSlotWriter ImageSlot::writer() {
  if (!state_ || state_->writer_taken.exchange(true)) return ImageSlotWriter();
  return ImageSlotWriter(state_);
}

void ImageSlot::setAllowed(bool allowed) {
  if (!open()) return;
  bool was = state_->allowed.load(std::memory_order_acquire);
  state_->setAllowed(allowed);
  // What was shown is gone: a frame blanks it.
  if (was && !allowed) state_->frame.request();
}

void ImageSlot::setRect(int row, int col, int rows, int cols) {
  if (!open() || !plane_) return;
  state_->setGeometry(slotGeometryFor(*plane_, rows, cols));
  plane_->attachImageSlot(state_, row, col, rows, cols);
}

void ImageSlot::setPaused(bool paused) {
  if (state_) state_->setPaused(paused);
}

void ImageSlot::setPauseUnderBackdrop(bool on) {
  if (!state_) return;
  state_->pause_under_backdrop.store(on, std::memory_order_release);
  if (!on) state_->setPaused(false);
}

void ImageSlot::clear() {
  if (!open()) return;
  state_->store(nullptr);
  state_->frame.request();
}

void ImageSlot::close() {
  if (!state_) return;
  // The plane closes its slots when it is destroyed, and then is not there to be asked.
  if (plane_ && !state_->closed.load(std::memory_order_acquire)) plane_->detachImageSlot(state_.get());
  state_->close();
  plane_ = nullptr;
}

}  // namespace cellui
