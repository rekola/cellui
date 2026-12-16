#include "Renderer.h"

#include "cells.frag.h"
#include "cells.vert.h"
#include "glyphs.frag.h"
#include "glyphs.vert.h"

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

// One glyph: where it goes, where its mask is, and its colour.
struct GlyphQuad {
  float x, y, w, h;
  float ax, ay, aw, ah;
  float r, g, b, a;
};
static_assert(sizeof(GlyphQuad) == 48);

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
  RendererOptions options;
  Pipeline cells;
  Pipeline glyphs;
  SamplerSets sets;
  Sampler sampler;
  VkDescriptorSet glyph_set = VK_NULL_HANDLE;
  std::unique_ptr<GlyphAtlas> atlas;
  std::string atlas_family;

  // The glyph quads of the frame, drawing what the atlas lacks. The atlas is
  // emptied and the frame tried again once if it filled up part way.
  bool glyphQuads(const CellBuffer & frame, const FrameParams & params, std::vector<GlyphQuad> & quads, std::string * error) {
    if (!atlas || atlas->cellWidth() != params.cell_w || atlas->cellHeight() != params.cell_h || atlas_family != params.family) {
      atlas = GlyphAtlas::create(*device, params.cell_w, params.cell_h, params.family, options.atlas, error);
      if (!atlas) return false;
      atlas_family = params.family;
    }
    for (int attempt = 0; attempt < 2; attempt++) {
      quads.clear();
      bool full = false;
      for (int row = 0; row < frame.rows() && !full; row++) {
        for (int col = 0; col < frame.cols(); col++) {
          const CellBuffer::Cell & cell = frame.at(row, col);
          if (!GlyphAtlas::drawn(cell)) continue;
          GlyphSlot slot;
          GlyphAtlas::Result r = atlas->slot(cell, slot, error);
          if (r == GlyphAtlas::Result::FAILED) return false;
          if (r == GlyphAtlas::Result::FULL) {
            full = true;
            break;
          }
          const Color fg = cell.fg.value_or(params.default_fg);
          quads.push_back({static_cast<float>(col * params.cell_w), static_cast<float>(row * params.cell_h), static_cast<float>(slot.w),
                           static_cast<float>(slot.h), static_cast<float>(slot.x), static_cast<float>(slot.y), static_cast<float>(slot.w),
                           static_cast<float>(slot.h), fg.r(), fg.g(), fg.b(), 1.0f});
        }
      }
      if (!full) return true;
      if (attempt == 1) break;
      atlas->clear();
    }
    if (error) *error = "the frame has more distinct glyphs than the atlas can hold";
    return false;
  }
};

Renderer::Renderer() : impl_(new Impl) { }
Renderer::~Renderer() = default;

size_t Renderer::atlasGlyphs() const { return impl_->atlas ? impl_->atlas->glyphs() : 0; }

std::unique_ptr<Renderer> Renderer::create(const Device & device, const RendererOptions & options, std::string * error) {
  std::unique_ptr<Renderer> renderer(new Renderer);
  Impl & s = *renderer->impl_;
  s.device = &device;
  s.options = options;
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

  s.sets = SamplerSets::create(device, 1, 1, error);
  s.sampler = Sampler::create(device, false, error);
  if (!s.sets || !s.sampler) return nullptr;
  s.glyph_set = s.sets.allocate(error);
  if (!s.glyph_set) return nullptr;
  desc.vert = glyphs_vert_spv;
  desc.vert_bytes = sizeof glyphs_vert_spv;
  desc.frag = glyphs_frag_spv;
  desc.frag_bytes = sizeof glyphs_frag_spv;
  desc.set_layout = s.sets.layout();
  desc.bindings = {{0, sizeof(GlyphQuad), VK_VERTEX_INPUT_RATE_INSTANCE}};
  desc.attributes = {{0, 0, VK_FORMAT_R32G32B32A32_SFLOAT, 0}, {1, 0, VK_FORMAT_R32G32B32A32_SFLOAT, 16}, {2, 0, VK_FORMAT_R32G32B32A32_SFLOAT, 32}};
  s.glyphs = Pipeline::create(device, desc, error);
  if (!s.glyphs) return nullptr;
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
  std::vector<GlyphQuad> glyphs;
  if (!s.glyphQuads(frame, params, glyphs, error)) return false;
  if (!s.atlas->flush(error)) return false;
  s.sets.write(s.glyph_set, 0, s.atlas->image(), s.sampler);

  auto upload = [&](const void * data, size_t bytes, Buffer & out) {
    if (bytes == 0) return true;
    out = Buffer::create(*s.device, bytes, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, Access::UPLOAD, error);
    if (!out) return false;
    std::memcpy(out.data(), data, bytes);
    return out.flush(error);
  };
  Buffer quad_buffer, glyph_buffer;
  if (!upload(quads.data(), quads.size() * sizeof(Quad), quad_buffer)) return false;
  if (!upload(glyphs.data(), glyphs.size() * sizeof(GlyphQuad), glyph_buffer)) return false;
  const float size[2] = {static_cast<float>(target.width()), static_cast<float>(target.height())};
  return s.device->submitAndWait(
      [&](VkCommandBuffer commands) {
        target.beginRendering(commands, true);
        auto draw = [&](const Pipeline & pipeline, const Buffer & buffer, size_t count) {
          if (count == 0) return;
          pipeline.bind(commands);
          pipeline.push(commands, size, sizeof size);
          VkBuffer vk = buffer.vk();
          VkDeviceSize offset = 0;
          vkCmdBindVertexBuffers(commands, 0, 1, &vk, &offset);
          vkCmdDraw(commands, 4, static_cast<uint32_t>(count), 0, 0);
        };
        draw(s.cells, quad_buffer, quads.size());
        if (!glyphs.empty()) s.glyphs.bindSet(commands, s.glyph_set);
        draw(s.glyphs, glyph_buffer, glyphs.size());
        Image::endRendering(commands);
      },
      error);
}

}  // namespace cellui::vulkan
