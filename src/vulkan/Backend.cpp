#include "Backend.h"

namespace cellui::vulkan {

std::unique_ptr<Backend> Backend::create(std::unique_ptr<Host> host, bool allow_cpu, std::string * error) {
  std::unique_ptr<Backend> backend(new Backend);
  backend->host_ = std::move(host);
  backend->device_ = Device::create(allow_cpu, error, backend->host_->surface());
  if (!backend->device_) return nullptr;
  if (!backend->host_->attach(*backend->device_, error)) return nullptr;
  backend->renderer_ = Renderer::create(*backend->device_, error);
  if (!backend->renderer_) return nullptr;
  Backend * self = backend.get();
  backend->frames_hook_ = backend->host_->eventLoop().onFrame([self] { self->gate_.run(FrameGate::Clock::now()); });
  backend->refresh();
  return backend;
}

Backend::~Backend() {
  // The GPU is done with everything before the pieces go.
  if (device_) device_->waitIdle(nullptr);
}

// What the host says now: the size of a cell, the colours, the display's own features.
void Backend::refresh() {
  const HostMetrics m = host_->metrics();
  params_.cell_w = m.cell_w;
  params_.cell_h = m.cell_h;
  params_.default_fg = m.default_fg;
  params_.default_bg = m.default_bg;
  params_.display_scale = m.scale;
  display_.cell_px_width = m.cell_w;
  display_.cell_px_height = m.cell_h;
  display_.display_scale = m.scale;
  display_.default_fg = m.default_fg;
  display_.default_bg = m.default_bg;
  display_.pictures = true;
  display_.hdr = host_->hdr();
  display_.hdr_pictures = true;
  display_.smooth_scroll = true;
  display_.cell_borders = true;
  display_.proportional_text = true;
  display_.frosted_popups = true;
  display_.keymap_profile = KeymapProfile::DESKTOP;
  display_.escape_as_meta = false;
  display_.key_release = true;
  display_.precise_mouse = true;
  display_.hover = true;
  display_.drag_drop = true;
}

std::vector<BackendEvent> Backend::poll() {
  std::vector<BackendEvent> events = host_->poll();
  for (const BackendEvent & event : events) {
    if (event.type == BackendEvent::Type::RESIZE || event.type == BackendEvent::Type::DISPLAY) refresh();
  }
  return events;
}

void Backend::present(const CellBuffer & frame, const CursorRequest & cursor, const std::vector<ImagePlacement> & images, const FrameInfo * info) {
  error_.clear();
  host_->setTextCursor(cursor.visible, cursor.y, cursor.x);
  if (info) host_->setMouseCursors(info->mouse_cursors);
  if (!scene_ || scene_.width() != static_cast<uint32_t>(frame.cols() * params_.cell_w) || scene_.height() != static_cast<uint32_t>(frame.rows() * params_.cell_h)) {
    scene_ = renderer_->makeTarget(frame.rows(), frame.cols(), params_, &error_);
    if (!scene_) return;
  }
  static const FrameInfo none;
  if (!renderer_->render(frame, params_, images, info ? *info : none, scene_, &error_)) return;
  if (!host_->show(*renderer_, scene_, &error_)) return;
  frames_++;
}

double Backend::textWidth(const std::string & text, const TextFace & face) const {
  std::string error;
  const double width = renderer_->textWidth(text, params_, face.weight, face.slant == TextSlant::ITALIC, TextFont::PROPORTIONAL, &error);
  return width >= 0.0 ? width : utf8::displayWidth(text);
}

}  // namespace cellui::vulkan
