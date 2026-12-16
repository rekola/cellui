#include "Renderer.h"

#include "cells.frag.h"
#include "cells.vert.h"

#include <cstring>

namespace cellui::vulkan {

namespace {

constexpr VkFormat kTargetFormat = VK_FORMAT_R16G16B16A16_SFLOAT;

// One rectangle of one colour, as the cell pipeline reads it.
struct Quad {
  float x, y, w, h;
  float r, g, b, a;
};
static_assert(sizeof(Quad) == 32);

bool sameColour(const Color & a, const Color & b) { return a.r() == b.r() && a.g() == b.g() && a.b() == b.b(); }

// The backgrounds: a run of cells of one colour along a row is one quad. A cell
// that is see-through has none (what lies below it shows), and is never merged
// into a run.
void backgrounds(const CellBuffer & frame, const FrameParams & params, std::vector<Quad> & quads) {
  const float cw = static_cast<float>(params.cell_w), ch = static_cast<float>(params.cell_h);
  for (int row = 0; row < frame.rows(); row++) {
    int col = 0;
    while (col < frame.cols()) {
      const CellBuffer::Cell & first = frame.at(row, col);
      if (first.see_through) {
        col++;
        continue;
      }
      const Color colour = first.bg.value_or(params.default_bg);
      int end = col + 1;
      while (end < frame.cols()) {
        const CellBuffer::Cell & next = frame.at(row, end);
        if (next.see_through || !sameColour(next.bg.value_or(params.default_bg), colour)) break;
        end++;
      }
      quads.push_back({static_cast<float>(col) * cw, static_cast<float>(row) * ch, static_cast<float>(end - col) * cw, ch, colour.r(), colour.g(),
                       colour.b(), 1.0f});
      col = end;
    }
  }
}

}  // namespace

struct Renderer::Impl {
  const Device * device = nullptr;
  Pipeline cells;
};

Renderer::Renderer() : impl_(new Impl) { }
Renderer::~Renderer() = default;

std::unique_ptr<Renderer> Renderer::create(const Device & device, std::string * error) {
  std::unique_ptr<Renderer> renderer(new Renderer);
  Impl & s = *renderer->impl_;
  s.device = &device;
  PipelineDesc desc;
  desc.vert = cells_vert_spv;
  desc.vert_bytes = sizeof cells_vert_spv;
  desc.frag = cells_frag_spv;
  desc.frag_bytes = sizeof cells_frag_spv;
  desc.color_format = kTargetFormat;
  desc.blend = PipelineDesc::Blend::OVER;
  desc.push_bytes = sizeof(float) * 2;
  desc.push_stages = VK_SHADER_STAGE_VERTEX_BIT;
  desc.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP;
  desc.bindings = {{0, sizeof(Quad), VK_VERTEX_INPUT_RATE_INSTANCE}};
  desc.attributes = {{0, 0, VK_FORMAT_R32G32B32A32_SFLOAT, 0}, {1, 0, VK_FORMAT_R32G32B32A32_SFLOAT, 16}};
  s.cells = Pipeline::create(device, desc, error);
  if (!s.cells) return nullptr;
  return renderer;
}

Image Renderer::makeTarget(int rows, int cols, const FrameParams & params, std::string * error) const {
  ImageDesc desc;
  if (rows <= 0 || cols <= 0 || params.cell_w <= 0 || params.cell_h <= 0) {
    if (error) *error = "an empty frame";
    return {};
  }
  desc.width = static_cast<uint32_t>(cols * params.cell_w);
  desc.height = static_cast<uint32_t>(rows * params.cell_h);
  desc.format = kTargetFormat;
  desc.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
  return Image::create(*impl_->device, desc, error);
}

bool Renderer::render(const CellBuffer & frame, const FrameParams & params, Image & target, std::string * error) {
  Impl & s = *impl_;
  if (target.width() != static_cast<uint32_t>(frame.cols() * params.cell_w) || target.height() != static_cast<uint32_t>(frame.rows() * params.cell_h)) {
    if (error) *error = "the target is not the size of the frame";
    return false;
  }
  std::vector<Quad> quads;
  backgrounds(frame, params, quads);
  Buffer instances;
  if (!quads.empty()) {
    instances = Buffer::create(*s.device, quads.size() * sizeof(Quad), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, Access::UPLOAD, error);
    if (!instances) return false;
    std::memcpy(instances.data(), quads.data(), quads.size() * sizeof(Quad));
    if (!instances.flush(error)) return false;
  }
  const float size[2] = {static_cast<float>(target.width()), static_cast<float>(target.height())};
  return s.device->submitAndWait(
      [&](VkCommandBuffer commands) {
        target.beginRendering(commands, true);
        if (!quads.empty()) {
          s.cells.bind(commands);
          s.cells.push(commands, size, sizeof size);
          VkBuffer buffer = instances.vk();
          VkDeviceSize offset = 0;
          vkCmdBindVertexBuffers(commands, 0, 1, &buffer, &offset);
          vkCmdDraw(commands, 4, static_cast<uint32_t>(quads.size()), 0, 0);
        }
        Image::endRendering(commands);
      },
      error);
}

}  // namespace cellui::vulkan
