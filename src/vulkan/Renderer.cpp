#include "Renderer.h"
#include "BloomReuse.h"
#include "LitRegions.h"
#include "BlurKernel.h"

#include "GlyphSheet.h"
#include "TextRunSheet.h"
#include "AtlasImage.h"
#include "Output.h"

#include "bloom_composite.frag.h"
#include "downsample.frag.h"
#include "bloom_extract.frag.h"
#include "blend.frag.h"
#include "blur.frag.h"
#include "blur.vert.h"
#include "cells.frag.h"
#include "cells.vert.h"
#include "glyphs.frag.h"
#include "glyphs.vert.h"
#include "pictures.frag.h"
#include "pictures.vert.h"
#include "output.frag.h"
#include "output_hdr10.frag.h"
#include "runs.frag.h"
#include "runs.vert.h"
#include "shadow.frag.h"
#include "shadow.vert.h"
#include "shape.frag.h"
#include "shape.vert.h"

#include <cellui/HdrBloom.h>

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <limits>
#include <map>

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

// One run of text: where its box is, where its masks are, and the colours of its two masks.
struct RunQuad {
  float x, y, w, h;
  float ax, ay, aw, ah;
  float r, g, b, a;
  float er, eg, eb, ea;
};
static_assert(sizeof(RunQuad) == 64);

// A piece of a picture: the rectangle it covers, the texels it shows and how to read them.
struct PictureQuad {
  float x, y, w, h;
  float sx, sy, sw, sh;
  float hdr, scale, unused0, unused1;
};
static_assert(sizeof(PictureQuad) == 48);

// What the picture pipeline needs besides the quads: the target's size and the
// matrix from linear Rec.709 (what an sRGB texture decodes to) to Rec.2020.
struct PicturePush {
  float target[2];
  float unused[2];
  float to2020[3][4];
};
static_assert(sizeof(PicturePush) == 64);

// The shadow of one area, as the shadow pipeline reads it.
struct ShadowQuad {
  float region[4];   // where it is drawn
  float caster[4];   // the rectangle that casts it, moved by the light's offset
  float outline[4];  // the area itself: no shadow inside it
  float params[4];   // sigma in pixels, alpha
};
static_assert(sizeof(ShadowQuad) == 64);

// A piece of an area's outline in a colour (shape.frag): an ear, a border, an edge.
struct ShapeQuad {
  float region[4];
  float outline[4];
  float params[4];  // corner radius, kind (0 ear, 1 border, 2 light top edge, 3 dark bottom edge), width
  float colour[4];  // linear Rec.2020, alpha
};
static_assert(sizeof(ShapeQuad) == 64);

constexpr size_t kCoarseFactors = 4;  // 2, 4, 8, 16

struct CompositePush {
  float target[2];
  float gains[2];  // core, halo
  float halo_bounds[4];
  float factor;
};
static_assert(offsetof(CompositePush, halo_bounds) == 16);

// One pass of a blur: along `dir` with precomputed weights, optionally
// mirrored at the target's edge, then pulled `dim` of the way to `tint`.
struct alignas(16) BlurPush {
  float target[2];
  float dir[2];
  float tint[4];
  float dim, mirror;
  BlurKernel kernel;
  alignas(16) float bounds[4];  // without the mirror: where there is anything to read
};
static_assert(offsetof(BlurPush, kernel) == 40);
static_assert(offsetof(BlurPush, bounds) == 112);
static_assert(sizeof(BlurPush) == 128);  // fits the Vulkan minimum of 128 push-constant bytes

// A colour, or the layer drawn on its own, laid over a copy of what is below with `mode`, `alpha` of the way.
struct BlendPush {
  float target[2];
  float mode, alpha, use_layer, unused[3];
  float colour[4];
};
static_assert(sizeof(BlendPush) == 48);

int blendIndex(BlendMode mode) {
  switch (mode) {
    case BlendMode::NORMAL: return 0;
    case BlendMode::MULTIPLY: return 1;
    case BlendMode::SCREEN: return 2;
    case BlendMode::OVERLAY: return 3;
    case BlendMode::DARKEN: return 4;
    case BlendMode::LIGHTEN: return 5;
    case BlendMode::DIFFERENCE: return 6;
    case BlendMode::EXCLUSION: return 7;
    case BlendMode::HUE: return 8;
    case BlendMode::SATURATION: return 9;
    case BlendMode::COLOR: return 10;
    case BlendMode::LUMINOSITY: return 11;
  }
  return 0;
}

uint16_t floatToHalf(float f) {
  if (!(f == f)) return 0x7e00;
  f = std::clamp(f, -65504.0f, 65504.0f);
  uint32_t bits;
  std::memcpy(&bits, &f, sizeof bits);
  const uint32_t sign = (bits >> 16) & 0x8000u;
  int exponent = static_cast<int>((bits >> 23) & 0xffu) - 127 + 15;
  uint32_t mantissa = bits & 0x7fffffu;
  if (exponent >= 31) return static_cast<uint16_t>(sign | 0x7bffu);
  if (exponent <= 0) {
    if (exponent < -10) return static_cast<uint16_t>(sign);
    mantissa |= 0x800000u;
    const int shift = 14 - exponent;
    uint32_t half = mantissa >> shift;
    if ((mantissa >> (shift - 1)) & 1u) half++;
    return static_cast<uint16_t>(sign | half);
  }
  uint32_t half = sign | (static_cast<uint32_t>(exponent) << 10) | (mantissa >> 13);
  if (mantissa & 0x1000u) half++;  // rounds up into the exponent when it must
  return static_cast<uint16_t>(half);
}

bool sameColour(const Color & a, const Color & b) { return a.r() == b.r() && a.g() == b.g() && a.b() == b.b(); }

// The backgrounds: a run of cells of one colour along a row is one quad. A cell
// that is see-through has none (what lies below it shows), and is never merged
// into a run. With `transparent_blank` a cell nothing was written to has none
// either: the frame is laid over what lies below it.
void backgrounds(const CellBuffer & frame, const FrameParams & params, bool transparent_blank, std::vector<Quad> & quads) {
  const float cw = static_cast<float>(params.cell_w), ch = static_cast<float>(params.cell_h);
  for (int row = 0; row < frame.rows(); row++) {
    int col = 0;
    while (col < frame.cols()) {
      const CellBuffer::Cell & first = frame.at(row, col);
      if (first.see_through || (transparent_blank && CellBuffer::isBlank(first))) {
        col++;
        continue;
      }
      const Color colour = first.bg.value_or(params.default_bg);
      int end = col + 1;
      while (end < frame.cols()) {
        const CellBuffer::Cell & next = frame.at(row, end);
        if (next.see_through || (transparent_blank && CellBuffer::isBlank(next)) || !sameColour(next.bg.value_or(params.default_bg), colour)) break;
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
  Timestamps scene_timing;
  std::optional<double> last_scene_gpu_ms;
  Pipeline cells;
  Pipeline glyphs;
  SamplerSets sets;
  Sampler sampler;
  VkDescriptorSet glyph_set = VK_NULL_HANDLE;
  std::unique_ptr<GlyphSheet> atlas;
  AtlasImage atlas_image;
  std::string atlas_family;
  Pipeline runs;
  std::unique_ptr<TextRunSheet> run_atlas;
  AtlasImage run_image;
  std::string run_families;
  VkDescriptorSet run_set = VK_NULL_HANDLE;

  // As the options say, but no frame makes an atlas taller than the device's textures.
  AtlasSize atlasSize() const {
    AtlasSize size = options.atlas;
    size.frame_height = std::min(size.frame_height, device->maxImageSize());
    return size;
  }

  // The run atlas for these cells and families, made if it is new, with room for a box `box_w` pixels wide.
  bool runAtlasFor(const FrameParams & params, int box_w, std::string * error) {
    const std::string families = params.family + '\n' + params.proportional_family + '\n' + std::to_string(params.display_scale);
    if (run_atlas && run_atlas->cellWidth() == params.cell_w && run_atlas->cellHeight() == params.cell_h && run_families == families &&
        run_atlas->sheet().width() >= std::min(box_w, device->maxImageSize()))
      return true;
    AtlasSize size = atlasSize();
    while (size.width < box_w) size.width *= 2;  // in steps, so a window being resized does not start over at each size
    size.width = std::min(size.width, std::max(options.atlas.width, device->maxImageSize()));
    run_atlas = TextRunSheet::create(params.cell_w, params.cell_h, params.proportional_family, params.family, size, error, params.display_scale);
    run_families = families;
    return run_atlas != nullptr;
  }

  // The quads of the text runs the cells mark. A run's text is laid out for its whole box, and each stretch of marked
  // cells takes its part of it, so nothing moves where something covers a part of the box.
  bool runQuads(const CellBuffer & marked, const FrameParams & params, const std::vector<TextRun> & text_runs, std::vector<RunQuad> & quads, bool & cleared,
                std::string * error) {
    if (text_runs.empty()) return true;
    for (int attempt = 0; attempt < 2; attempt++) {
      quads.clear();
      bool full = false;
      for (int row = 0; row < marked.rows() && !full; row++) {
        for (int col = 0; col < marked.cols() && !full;) {
          const int mark = marked.at(row, col).text_run;
          int end = col + 1;
          while (end < marked.cols() && marked.at(row, end).text_run == mark) end++;
          if (mark > 0 && static_cast<size_t>(mark) <= text_runs.size()) {
            const TextRun & run = text_runs[static_cast<size_t>(mark - 1)];
            // A run that says nothing of its box has the cells it marks as one.
            const bool boxed = run.box_cols > 0;
            const int box_row = boxed ? run.box_row : row, box_col = boxed ? run.box_col : col;
            const int box_rows = boxed ? run.box_rows : 1, box_cols = boxed ? run.box_cols : end - col;
            const int tile_rows = run_atlas->tileRows(), tile_cols = run_atlas->tileCols();
            const int down = row - box_row;
            const Color fg = run.fg.value_or(params.default_fg), emphasis = run.emphasis_fg.value_or(fg);
            for (int c = std::max(col, box_col); c < end && c - box_col < box_cols && down >= 0 && down < box_rows;) {
              const int across = c - box_col, tile_row = down / tile_rows, tile_col = across / tile_cols;
              const int count = std::min({end - c, (tile_col + 1) * tile_cols - across, box_cols - across});
              AtlasSlot slot;
              AtlasResult r = run_atlas->slot(run, box_rows, box_cols, slot, error, tile_row, tile_col);
              if (r == AtlasResult::FAILED) return false;
              if (r == AtlasResult::FULL) {
                full = true;
                break;
              }
              if (slot.w > 0) {
                const auto w = static_cast<float>(count * params.cell_w), h = static_cast<float>(params.cell_h);
                quads.push_back({static_cast<float>(c * params.cell_w), static_cast<float>(row * params.cell_h), w, h,
                                 static_cast<float>(slot.x + (across - tile_col * tile_cols) * params.cell_w),
                                 static_cast<float>(slot.y + (down - tile_row * tile_rows) * params.cell_h), w, h, fg.r(), fg.g(), fg.b(), 1.0f,
                                 emphasis.r(), emphasis.g(), emphasis.b(), 1.0f});
              }
              c += count;
            }
            if (full) break;
          }
          col = end;
        }
      }
      if (!full) return true;
      if (attempt == 1) break;
      run_atlas->clear();
      cleared = true;
    }
    if (error) *error = "the frame has more distinct runs of text than the atlas can hold";
    return false;
  }

  // A picture on the GPU, found by its version (a new picture has a new one).
  struct Texture {
    cellui::vulkan::Image image;
    VkDescriptorSet set = VK_NULL_HANDLE;
    bool stretched = false;
    bool used = false;
  };
  Pipeline pictures;
  Pipeline shadows;
  Pipeline shapes;
  Pipeline blur;
  SamplerSets blur_sets;
  VkDescriptorSet blur_from_target = VK_NULL_HANDLE, blur_from_scratch = VK_NULL_HANDLE;
  cellui::vulkan::Image scratch;
  struct FrozenBackdropKey {
    uint64_t source_scene, source_node;
    uint32_t width, height;
    int cell_w, cell_h;
    double display_scale;
    Color fg, bg;
    std::string family, proportional_family;
    int row, col, rows, cols;
    Backdrop effect;
    bool operator==(const FrozenBackdropKey &) const = default;
  };
  struct FrozenBackdrop {
    std::optional<FrozenBackdropKey> key;
    cellui::vulkan::Image image;
    bool ready = false;
    bool may_emit = false;  // the retained linear pixels may contain light past white
  };
  std::vector<FrozenBackdrop> frozen_backdrops;
  size_t frozen_backdrops_kept = 0, frozen_backdrop_hits = 0;
  Pipeline output, hdr10_output;
  SamplerSets output_sets;
  std::array<VkDescriptorSet, kOutputSlots> output_set{};
  Pipeline blend;
  Pipeline bloom_extract, downsample, bloom_composite;
  std::unique_ptr<BloomReuse> bloom_reuse;
  bool bloom_reuse_tried = false;
  size_t bloom_comparisons = 0, bloom_reuses = 0;
  SamplerSets pair_sets;
  VkDescriptorSet pair_set = VK_NULL_HANDLE, blur_from_excess = VK_NULL_HANDLE;
  // A wide backdrop blur runs on a grid 2, 4, 8 or 16 times coarser: for each, the reduced scene and the blur's
  // first pass.
  struct CoarseBlur {
    cellui::vulkan::Image small, through;
    VkDescriptorSet from_small = VK_NULL_HANDLE, from_through = VK_NULL_HANDLE;
  };
  std::array<CoarseBlur, kCoarseFactors> coarse;
  cellui::vulkan::Image excess, core_blur, halo_blur;  // the light past white, and its two blurs
  // The halo's coarser grid (haloGridFactor()): the core's blur reduced to it, and the halo's first pass. Unused at factor 1.
  cellui::vulkan::Image halo_small, halo_scratch;
  VkDescriptorSet blur_from_core = VK_NULL_HANDLE, blur_from_small = VK_NULL_HANDLE, blur_from_halo_scratch = VK_NULL_HANDLE;
  SamplerSets blend_sets;
  VkDescriptorSet blend_set = VK_NULL_HANDLE;
  cellui::vulkan::Image snapshot, plane_layer;  // a copy of what is below, and a plane drawn on its own
  SamplerSets picture_sets;
  Sampler linear;
  std::vector<VkDescriptorSet> free_sets;
  std::map<uint64_t, Texture> textures;
  // The pixels the next submission puts in the pictures' and the atlases' textures.
  UploadBatch uploads;

  // The frame could not be drawn: what was to be uploaded with it goes up on its own, or is forgotten.
  void settleUploads() {
    if (uploads.empty()) return;
    if (!uploads.flush(nullptr) || !device->submitAndWait([&](VkCommandBuffer commands) { uploads.record(commands); }, nullptr)) {
      for (auto & entry : textures) free_sets.push_back(entry.second.set);
      textures.clear();
      atlas.reset();
      atlas_image.reset();
      run_atlas.reset();
      run_image.reset();
    }
    uploads.clear();
  }

  // The picture's texture, made and filled if it is new. Null for a picture with
  // nothing to show (no pixels), or with why in `error`.
  Texture * texture(const cellui::Image & picture, std::string * error) {
    auto found = textures.find(picture.version);
    if (found != textures.end()) {
      found->second.used = true;
      return &found->second;
    }
    const bool floats = picture.isHdr();
    if (picture.width <= 0 || picture.height <= 0) return nullptr;
    const size_t count = static_cast<size_t>(picture.width) * static_cast<size_t>(picture.height);
    if (floats ? picture.hdr.size() != count * 4 : picture.pixels.size() != count) return nullptr;
    ImageDesc desc;
    desc.width = static_cast<uint32_t>(picture.width);
    desc.height = static_cast<uint32_t>(picture.height);
    desc.format = floats ? VK_FORMAT_R16G16B16A16_SFLOAT : VK_FORMAT_R8G8B8A8_SRGB;
    desc.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    Texture t;
    t.image = cellui::vulkan::Image::create(*device, desc, error);
    if (!t.image) return nullptr;
    if (!free_sets.empty()) {
      t.set = free_sets.back();
      free_sets.pop_back();
    } else {
      t.set = picture_sets.allocate(error);
      if (!t.set) return nullptr;
    }
    t.stretched = picture.stretched();
    picture_sets.write(t.set, 0, t.image, t.stretched ? linear : sampler);
    t.used = true;
    Texture & kept = textures.emplace(picture.version, std::move(t)).first->second;
    void * staged = uploads.stage(*device, kept.image, 0, picture.height, error);
    if (!staged) {
      free_sets.push_back(kept.set);
      textures.erase(picture.version);
      return nullptr;
    }
    if (floats) {
      uint16_t * halves = static_cast<uint16_t *>(staged);
      for (size_t i = 0; i < count * 4; i++) halves[i] = floatToHalf(picture.hdr[i]);
    } else {
      std::memcpy(staged, picture.pixels.data(), count * sizeof(uint32_t));
    }
    return &kept;
  }

  // Forgets the pictures this frame did not use, keeping their descriptor sets for the next.
  void dropUnused() {
    for (auto it = textures.begin(); it != textures.end();) {
      if (it->second.used) {
        it->second.used = false;
        ++it;
      } else {
        free_sets.push_back(it->second.set);
        it = textures.erase(it);
      }
    }
  }

  // The quads that show the pictures: along each row, a run of cells with one
  // mark is one quad of that picture. Grouped by picture, in a batch each.
  struct Batch {
    Texture * texture;
    uint32_t first, count;
  };
  // The pictures are placed in `frame`'s own cells, a scrolled plane's too.
  bool pictureQuads(const CellBuffer & frame, const FrameParams & params, const std::vector<cellui::ImagePlacement> & images,
                    std::vector<PictureQuad> & quads, std::vector<Batch> & batches, std::string * error) {
    std::map<int, std::vector<PictureQuad>> by_mark;
    for (int row = 0; row < frame.rows(); row++) {
      int col = 0;
      while (col < frame.cols()) {
        const int mark = frame.at(row, col).image;
        int end = col + 1;
        while (end < frame.cols() && frame.at(row, end).image == mark) end++;
        if (mark > 0 && static_cast<size_t>(mark) <= images.size() && images[static_cast<size_t>(mark - 1)].image) {
          const cellui::ImagePlacement & place = images[static_cast<size_t>(mark - 1)];
          const cellui::Image & picture = *place.image;
          int x0, x1, y0, y1;
          picture.pixelSpan(col - place.col, end - col, params.cell_w, true, x0, x1);
          picture.pixelSpan(row - place.row, 1, params.cell_h, false, y0, y1);
          if (x1 > x0 && y1 > y0) {
            const float dest_w = picture.stretched() ? static_cast<float>((end - col) * params.cell_w) : static_cast<float>(x1 - x0);
            const float dest_h = picture.stretched() ? static_cast<float>(params.cell_h) : static_cast<float>(y1 - y0);
            by_mark[mark].push_back({static_cast<float>(col * params.cell_w), static_cast<float>(row * params.cell_h), dest_w, dest_h,
                                     static_cast<float>(x0), static_cast<float>(y0), static_cast<float>(x1 - x0), static_cast<float>(y1 - y0),
                                     picture.isHdr() ? 1.0f : 0.0f, picture.isHdr() ? picture.hdr_scale : 1.0f, 0.0f, 0.0f});
          }
        }
        col = end;
      }
    }
    for (auto & [mark, list] : by_mark) {
      Texture * t = texture(*images[static_cast<size_t>(mark - 1)].image, error);
      if (!t) {
        if (error && !error->empty()) return false;
        continue;  // nothing to show
      }
      batches.push_back({t, static_cast<uint32_t>(quads.size()), static_cast<uint32_t>(list.size())});
      quads.insert(quads.end(), list.begin(), list.end());
    }
    return true;
  }

  // The glyph quads of the frame, drawing what the atlas lacks. The atlas is
  // emptied and the frame tried again once if it filled up part way.
  // `cleared` says the atlas was emptied, which leaves the slots of earlier frames' quads stale.
  bool glyphQuads(const CellBuffer & frame, const FrameParams & params, std::vector<GlyphQuad> & quads, bool & cleared, std::string * error) {
    if (!atlas || atlas->cellWidth() != params.cell_w || atlas->cellHeight() != params.cell_h || atlas_family != params.family) {
      atlas = GlyphSheet::create(params.cell_w, params.cell_h, params.family, atlasSize(), error);
      if (!atlas) return false;
      atlas_family = params.family;
    }
    for (int attempt = 0; attempt < 2; attempt++) {
      quads.clear();
      bool full = false;
      for (int row = 0; row < frame.rows() && !full; row++) {
        for (int col = 0; col < frame.cols(); col++) {
          const CellBuffer::Cell & cell = frame.at(row, col);
          if (!GlyphSheet::drawn(cell)) continue;
          AtlasSlot slot;
          AtlasResult r = atlas->slot(cell, slot, error);
          if (r == AtlasResult::FAILED) return false;
          if (r == AtlasResult::FULL) {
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
      cleared = true;
    }
    if (error) *error = "the frame has more distinct glyphs than the atlas can hold";
    return false;
  }
};

Renderer::Renderer() : impl_(new Impl) { }
Renderer::~Renderer() = default;

size_t Renderer::pictureTextures() const { return impl_->textures.size(); }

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

  s.sets = SamplerSets::create(device, 1, 2, error);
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
  s.run_set = s.sets.allocate(error);
  if (!s.run_set) return nullptr;
  desc.vert = runs_vert_spv;
  desc.vert_bytes = sizeof runs_vert_spv;
  desc.frag = runs_frag_spv;
  desc.frag_bytes = sizeof runs_frag_spv;
  desc.bindings = {{0, sizeof(RunQuad), VK_VERTEX_INPUT_RATE_INSTANCE}};
  desc.attributes = {{0, 0, VK_FORMAT_R32G32B32A32_SFLOAT, 0},
                     {1, 0, VK_FORMAT_R32G32B32A32_SFLOAT, 16},
                     {2, 0, VK_FORMAT_R32G32B32A32_SFLOAT, 32},
                     {3, 0, VK_FORMAT_R32G32B32A32_SFLOAT, 48}};
  s.runs = Pipeline::create(device, desc, error);
  if (!s.runs) return nullptr;

  s.picture_sets = SamplerSets::create(device, 1, 512, error);
  s.linear = Sampler::create(device, true, error);
  if (!s.picture_sets || !s.linear) return nullptr;
  desc.vert = pictures_vert_spv;
  desc.vert_bytes = sizeof pictures_vert_spv;
  desc.frag = pictures_frag_spv;
  desc.frag_bytes = sizeof pictures_frag_spv;
  desc.set_layout = s.picture_sets.layout();
  desc.push_bytes = sizeof(PicturePush);
  desc.push_stages = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
  desc.bindings = {{0, sizeof(PictureQuad), VK_VERTEX_INPUT_RATE_INSTANCE}};
  desc.attributes = {{0, 0, VK_FORMAT_R32G32B32A32_SFLOAT, 0}, {1, 0, VK_FORMAT_R32G32B32A32_SFLOAT, 16}, {2, 0, VK_FORMAT_R32G32B32A32_SFLOAT, 32}};
  s.pictures = Pipeline::create(device, desc, error);
  if (!s.pictures) return nullptr;

  PipelineDesc shadow;
  shadow.vert = shadow_vert_spv;
  shadow.vert_bytes = sizeof shadow_vert_spv;
  shadow.frag = shadow_frag_spv;
  shadow.frag_bytes = sizeof shadow_frag_spv;
  shadow.color_format = kTargetFormat;
  shadow.blend = PipelineDesc::Blend::OVER;
  shadow.push_bytes = sizeof(float) * 2;
  shadow.push_stages = VK_SHADER_STAGE_VERTEX_BIT;
  shadow.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP;
  shadow.bindings = {{0, sizeof(ShadowQuad), VK_VERTEX_INPUT_RATE_INSTANCE}};
  shadow.attributes = {{0, 0, VK_FORMAT_R32G32B32A32_SFLOAT, 0}, {1, 0, VK_FORMAT_R32G32B32A32_SFLOAT, 16},
                       {2, 0, VK_FORMAT_R32G32B32A32_SFLOAT, 32}, {3, 0, VK_FORMAT_R32G32B32A32_SFLOAT, 48}};
  s.shadows = Pipeline::create(device, shadow, error);
  if (!s.shadows) return nullptr;

  shadow.vert = shape_vert_spv;
  shadow.vert_bytes = sizeof shape_vert_spv;
  shadow.frag = shape_frag_spv;
  shadow.frag_bytes = sizeof shape_frag_spv;
  shadow.bindings = {{0, sizeof(ShapeQuad), VK_VERTEX_INPUT_RATE_INSTANCE}};
  s.shapes = Pipeline::create(device, shadow, error);
  if (!s.shapes) return nullptr;

  s.blur_sets = SamplerSets::create(device, 1, 6 + 2 * kCoarseFactors, error);
  if (!s.blur_sets) return nullptr;
  for (auto & grid : s.coarse) {
    grid.from_small = s.blur_sets.allocate(error);
    grid.from_through = s.blur_sets.allocate(error);
    if (!grid.from_small || !grid.from_through) return nullptr;
  }
  s.blur_from_target = s.blur_sets.allocate(error);
  s.blur_from_scratch = s.blur_sets.allocate(error);
  s.blur_from_excess = s.blur_sets.allocate(error);
  s.blur_from_core = s.blur_sets.allocate(error);
  s.blur_from_small = s.blur_sets.allocate(error);
  s.blur_from_halo_scratch = s.blur_sets.allocate(error);
  if (!s.blur_from_target || !s.blur_from_scratch || !s.blur_from_excess || !s.blur_from_core || !s.blur_from_small || !s.blur_from_halo_scratch) return nullptr;
  PipelineDesc blur;
  blur.vert = blur_vert_spv;
  blur.vert_bytes = sizeof blur_vert_spv;
  blur.frag = blur_frag_spv;
  blur.frag_bytes = sizeof blur_frag_spv;
  blur.color_format = kTargetFormat;
  blur.blend = PipelineDesc::Blend::NONE;
  blur.push_bytes = sizeof(BlurPush);
  blur.push_stages = VK_SHADER_STAGE_FRAGMENT_BIT;
  blur.set_layout = s.blur_sets.layout();
  blur.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP;
  s.blur = Pipeline::create(device, blur, error);
  if (!s.blur) return nullptr;

  s.pair_sets = SamplerSets::create(device, 2, 1, error);
  if (!s.pair_sets) return nullptr;
  s.pair_set = s.pair_sets.allocate(error);
  if (!s.pair_set) return nullptr;
  PipelineDesc extract = blur;
  extract.frag = bloom_extract_frag_spv;
  extract.frag_bytes = sizeof bloom_extract_frag_spv;
  extract.push_bytes = sizeof(float) * 2;
  s.bloom_extract = Pipeline::create(device, extract, error);
  if (!s.bloom_extract) return nullptr;
  PipelineDesc downsample = blur;
  downsample.frag = downsample_frag_spv;
  downsample.frag_bytes = sizeof downsample_frag_spv;
  downsample.push_bytes = sizeof(int32_t);
  s.downsample = Pipeline::create(device, downsample, error);
  if (!s.downsample) return nullptr;
  PipelineDesc composite = blur;
  composite.frag = bloom_composite_frag_spv;
  composite.frag_bytes = sizeof bloom_composite_frag_spv;
  composite.blend = PipelineDesc::Blend::ADDITIVE;
  composite.push_bytes = sizeof(CompositePush);
  composite.set_layout = s.pair_sets.layout();
  s.bloom_composite = Pipeline::create(device, composite, error);
  if (!s.bloom_composite) return nullptr;

  s.output_sets = SamplerSets::create(device, 1, kOutputSlots, error);
  if (!s.output_sets) return nullptr;
  for (VkDescriptorSet & set : s.output_set) {
    set = s.output_sets.allocate(error);
    if (!set) return nullptr;
  }
  PipelineDesc out = blur;
  out.frag = output_frag_spv;
  out.frag_bytes = sizeof output_frag_spv;
  out.color_format = VK_FORMAT_R8G8B8A8_UNORM;
  out.push_bytes = 0;
  out.set_layout = s.output_sets.layout();
  s.output = Pipeline::create(device, out, error);
  if (!s.output) return nullptr;

  s.blend_sets = SamplerSets::create(device, 2, 1, error);
  if (!s.blend_sets) return nullptr;
  s.blend_set = s.blend_sets.allocate(error);
  if (!s.blend_set) return nullptr;
  PipelineDesc blend = blur;
  blend.frag = blend_frag_spv;
  blend.frag_bytes = sizeof blend_frag_spv;
  blend.push_bytes = sizeof(BlendPush);
  blend.set_layout = s.blend_sets.layout();
  s.blend = Pipeline::create(device, blend, error);
  if (!s.blend) return nullptr;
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
  desc.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
  return Image::create(*impl_->device, desc, error);
}

Image Renderer::makeSdrTarget(const Image & scene, std::string * error) const {
  ImageDesc desc;
  desc.width = scene.width();
  desc.height = scene.height();
  desc.format = VK_FORMAT_R8G8B8A8_UNORM;
  desc.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
  return Image::create(*impl_->device, desc, error);
}

bool Renderer::toSdr(Image & scene, Image & out, std::string * error) {
  if (!checkSdr(scene, out, error)) return false;
  return impl_->device->submitAndWait([&](VkCommandBuffer commands) { recordSdr(commands, 0, scene, out); }, error);
}

bool Renderer::checkSdr(const Image & scene, const Image & out, std::string * error) const {
  if (out.format() == VK_FORMAT_R8G8B8A8_UNORM && out.width() == scene.width() && out.height() == scene.height()) return true;
  if (error) *error = "the output is not an 8-bit image of the scene's size";
  return false;
}

void Renderer::recordSdr(VkCommandBuffer commands, size_t slot, Image & scene, Image & out) {
  Impl & s = *impl_;
  s.output_sets.write(s.output_set[slot], 0, scene, s.sampler);
  scene.transition(commands, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
  out.beginRendering(commands, false);
  s.output.bind(commands);
  s.output.bindSet(commands, s.output_set[slot]);
  vkCmdDraw(commands, 4, 1, 0, 0);
  Image::endRendering(commands);
}

Image Renderer::makeHdr10Target(uint32_t width, uint32_t height, std::string * error) const {
  if (!width || !height) {
    if (error) *error = "an empty HDR10 target";
    return {};
  }
  return Image::create(*impl_->device, {width, height, VK_FORMAT_A2B10G10R10_UNORM_PACK32,
                                      VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT}, error);
}

bool Renderer::prepareHdr10(std::string * error) {
  Impl & s = *impl_;
  // An optional pipeline: a device that cannot render to a packed HDR format can still render SDR.
  if (!s.hdr10_output) {
    PipelineDesc desc;
    desc.vert = blur_vert_spv;
    desc.vert_bytes = sizeof blur_vert_spv;
    desc.frag = output_hdr10_frag_spv;
    desc.frag_bytes = sizeof output_hdr10_frag_spv;
    desc.color_format = VK_FORMAT_A2B10G10R10_UNORM_PACK32;
    desc.push_bytes = sizeof(float) * 8;
    desc.set_layout = s.output_sets.layout();
    desc.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP;
    s.hdr10_output = Pipeline::create(*s.device, desc, error);
    if (!s.hdr10_output) return false;
  }
  return true;
}

bool Renderer::toHdr10(Image & scene, Image & out, float reference_white_nits, float headroom, Color background, std::string * error,
                       VkOffset2D origin) {
  if (!checkHdr10(scene, out, reference_white_nits, headroom, error)) return false;
  return impl_->device->submitAndWait(
      [&](VkCommandBuffer commands) { recordHdr10(commands, 0, scene, out, reference_white_nits, headroom, background, origin); }, error);
}

bool Renderer::checkHdr10(const Image & scene, const Image & out, float reference_white_nits, float headroom, std::string * error) {
  if (!scene || !out || scene.format() != kTargetFormat || out.format() != VK_FORMAT_A2B10G10R10_UNORM_PACK32 ||
      !validPqParameters(reference_white_nits, headroom)) {
    if (error) *error = "invalid HDR10 scene, output or luminance parameters";
    return false;
  }
  return prepareHdr10(error);
}

void Renderer::recordHdr10(VkCommandBuffer commands, size_t slot, Image & scene, Image & out, float reference_white_nits, float headroom, Color background,
                           VkOffset2D origin) {
  Impl & s = *impl_;
  const float push[] = {background.r(), background.g(), background.b(), 1,
                        reference_white_nits, std::min(headroom, 10000.0f / reference_white_nits),
                        static_cast<float>(origin.x), static_cast<float>(origin.y)};
  s.output_sets.write(s.output_set[slot], 0, scene, s.sampler);
  scene.transition(commands, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
  out.beginRendering(commands, false);
  s.hdr10_output.bind(commands);
  s.hdr10_output.bindSet(commands, s.output_set[slot]);
  s.hdr10_output.push(commands, push, sizeof push);
  vkCmdDraw(commands, 4, 1, 0, 0);
  Image::endRendering(commands);
}

bool Renderer::enableCostTiming() {
  if (!impl_->scene_timing) impl_->scene_timing = Timestamps::create(*impl_->device, 2, nullptr);
  return static_cast<bool>(impl_->scene_timing);
}

std::optional<double> Renderer::lastSceneGpuMs() const { return impl_->last_scene_gpu_ms; }

void Renderer::clearBackdropCache() { impl_->frozen_backdrops.clear(); }
size_t Renderer::frozenBackdropsKept() const { return impl_->frozen_backdrops_kept; }
size_t Renderer::frozenBackdropHits() const { return impl_->frozen_backdrop_hits; }
size_t Renderer::bloomComparisons() const { return impl_->bloom_comparisons; }
size_t Renderer::bloomReuses() const { return impl_->bloom_reuses; }

bool Renderer::render(const CellBuffer & frame, const FrameParams & params, const std::vector<cellui::ImagePlacement> & images, const FrameInfo & info,
                      Image & target, std::string * error) {
  Impl & s = *impl_;
  s.last_scene_gpu_ms.reset();
  if (target.width() != static_cast<uint32_t>(frame.cols() * params.cell_w) || target.height() != static_cast<uint32_t>(frame.rows() * params.cell_h)) {
    if (error) *error = "the target is not the size of the frame";
    return false;
  }
  struct Settle {
    Impl & impl;
    ~Settle() { impl.settleUploads(); }
  } settle{s};
  // What is drawn from one buffer of cells: the layers below the backdrops, bottom first, then the frame.
  struct CellPass {
    std::vector<Quad> quads;
    std::vector<PictureQuad> pieces;
    std::vector<Impl::Batch> batches;
    std::vector<GlyphQuad> glyphs;
    std::vector<RunQuad> runs;
    Buffer quad_buffer, piece_buffer, glyph_buffer, run_buffer;
  };
  const std::vector<BackdropLayer> & layers = info.backdrops;
  for (const BackdropLayer & layer : layers) {
    if (layer.cells.rows() != frame.rows() || layer.cells.cols() != frame.cols()) {
      if (error) *error = "a backdrop's layer is not the size of the frame";
      return false;
    }
  }
  // The layers, then the frame, then the scrolled planes of the layers (the shifted cells of a plane).
  std::vector<CellPass> passes(layers.size() + 1);
  std::vector<CellPass> scrolls(layers.size());
  if (s.atlas) s.atlas->beginFrame();
  if (!info.text_runs.empty()) {
    int widest = frame.cols();  // no box is wider than the buffer it is in
    for (const BackdropLayer & layer : layers)
      if (layer.scroll) widest = std::max(widest, layer.scroll->cells.cols());
    if (!s.runAtlasFor(params, widest * params.cell_w, error)) return false;
    s.run_atlas->beginFrame();
  }
  for (int attempt = 0;; attempt++) {
    bool again = false;
    for (size_t k = 0; k < passes.size() + scrolls.size() && !again; k++) {
      const bool scrolled = k >= passes.size();
      const ScrollContent * content = scrolled ? (layers[k - passes.size()].scroll ? &*layers[k - passes.size()].scroll : nullptr) : nullptr;
      if (scrolled && !content) continue;
      const CellBuffer & cells = scrolled ? content->cells : k < layers.size() ? layers[k].cells : frame;
      CellPass & pass = scrolled ? scrolls[k - passes.size()] : passes[k];
      pass = CellPass{};
      // The first buffer is the ground; each later one is laid over what is below.
      backgrounds(cells, params, k > 0, pass.quads);
      if (!s.pictureQuads(cells, params, images, pass.pieces, pass.batches, error)) return false;
      bool cleared = false;
      if (!s.glyphQuads(cells, params, pass.glyphs, cleared, error)) return false;
      if (!s.runQuads(cells, params, info.text_runs, pass.runs, cleared, error)) return false;
      if (scrolled) {
        const float dx = static_cast<float>((content->col - content->shift_cols) * params.cell_w);
        const float dy = static_cast<float>((content->row - content->shift_rows) * params.cell_h);
        for (Quad & q : pass.quads) {
          q.x += dx;
          q.y += dy;
        }
        for (PictureQuad & q : pass.pieces) {
          q.x += dx;
          q.y += dy;
        }
        for (GlyphQuad & q : pass.glyphs) {
          q.x += dx;
          q.y += dy;
        }
        for (RunQuad & q : pass.runs) {
          q.x += dx;
          q.y += dy;
        }
      }
      // An emptied atlas leaves the earlier buffers' glyphs without their slots: all again.
      again = cleared && k > 0;
    }
    if (!again) break;
    if (attempt == 2) {  // each of the two atlases may have been emptied once
      if (error) *error = "the frame has more distinct glyphs or runs of text than the atlases can hold";
      return false;
    }
  }
  if (!s.atlas_image.sync(*s.device, s.atlas->sheet(), s.uploads, error)) return false;
  s.sets.write(s.glyph_set, 0, s.atlas_image.image(), s.sampler);
  if (s.run_atlas) {
    if (!s.run_image.sync(*s.device, s.run_atlas->sheet(), s.uploads, error)) return false;
    s.sets.write(s.run_set, 0, s.run_image.image(), s.sampler);
  }

  auto upload = [&](const void * data, size_t bytes, Buffer & out) {
    if (bytes == 0) return true;
    out = Buffer::create(*s.device, bytes, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, Access::UPLOAD, error);
    if (!out) return false;
    std::memcpy(out.data(), data, bytes);
    return out.flush(error);
  };
  for (CellPass & pass : scrolls) passes.push_back(std::move(pass));
  const size_t scroll_base = layers.size() + 1;
  for (CellPass & pass : passes) {
    if (!upload(pass.pieces.data(), pass.pieces.size() * sizeof(PictureQuad), pass.piece_buffer)) return false;
    if (!upload(pass.quads.data(), pass.quads.size() * sizeof(Quad), pass.quad_buffer)) return false;
    if (!upload(pass.glyphs.data(), pass.glyphs.size() * sizeof(GlyphQuad), pass.glyph_buffer)) return false;
    if (!upload(pass.runs.data(), pass.runs.size() * sizeof(RunQuad), pass.run_buffer)) return false;
  }
  const float size[2] = {static_cast<float>(target.width()), static_cast<float>(target.height())};
  PicturePush push{};
  push.target[0] = size[0];
  push.target[1] = size[1];
  {
    // Where Rec.709's red, green and blue are in Rec.2020: the matrix's columns.
    const Color primaries[3] = {Color::fromLinearSrgb(1, 0, 0), Color::fromLinearSrgb(0, 1, 0), Color::fromLinearSrgb(0, 0, 1)};
    for (int c = 0; c < 3; c++) {
      push.to2020[c][0] = primaries[c].r();
      push.to2020[c][1] = primaries[c].g();
      push.to2020[c][2] = primaries[c].b();
    }
  }
  // The areas above the base, a level at a time. A scrim has no body of its own
  // to cast from, and an area of see-through cells would draw its text twice (a
  // backdrop pass will handle it).
  struct Level {
    size_t first, last;  // the areas of this height: [first, last) of `info.elevations`
  };
  struct AreaOps {
    std::array<float, 4> rect{};  // the part in view: it casts the shadow and is drawn again
    float radius = 0.0f;
    int32_t shadow = -1;  // its two shadow instances (ambient, key), or none
    int32_t ears = -1;    // its four ear instances, or none
    int32_t edges = -1;   // its light top and dark bottom edge, or none
    int32_t border = -1;  // its border, or none
  };
  std::vector<Level> levels;
  std::vector<ShadowQuad> shadow_quads;
  std::vector<ShapeQuad> shape_quads;
  const bool dark = params.default_bg.luminance() < 0.21f;
  const float key_alpha = dark ? 0.65f : 0.18f, ambient_alpha = dark ? 0.4f : 0.12f;
  const float highlight_alpha = dark ? 0.14f : 0.55f, edge_alpha = dark ? 0.3f : 0.1f;
  const auto & areas = info.elevations;
  std::vector<AreaOps> ops(areas.size());
  auto rectOf = [&](const ElevatedArea & a) {
    return std::array<float, 4>{static_cast<float>((a.col - a.shift_col) * params.cell_w), static_cast<float>((a.row - a.shift_row) * params.cell_h),
                                static_cast<float>(a.cols * params.cell_w), static_cast<float>(a.rows * params.cell_h)};
  };
  auto visibleOf = [&](const ElevatedArea & a) {
    const auto v = visibleOutline(a);
    return std::array<float, 4>{static_cast<float>(v[1] * params.cell_w), static_cast<float>(v[0] * params.cell_h), static_cast<float>(v[3] * params.cell_w),
                                static_cast<float>(v[2] * params.cell_h)};
  };
  auto shape = [&](const std::array<float, 4> & region, const std::array<float, 4> & outline, float radius, float kind, float width, const Color & colour,
                   float alpha) {
    ShapeQuad q{};
    std::memcpy(q.region, region.data(), sizeof q.region);
    std::memcpy(q.outline, outline.data(), sizeof q.outline);
    q.params[0] = radius;
    q.params[1] = kind;
    q.params[2] = width;
    q.colour[0] = colour.r();
    q.colour[1] = colour.g();
    q.colour[2] = colour.b();
    q.colour[3] = alpha;
    shape_quads.push_back(q);
  };
  // Black laid over sRGB-encoded colours darkens linear light by (1 - alpha)^2.2.
  auto linearBlack = [](float alpha) { return 1.0f - std::pow(1.0f - alpha, 2.2f); };
  for (size_t i = 0; i < areas.size();) {
    size_t end = i;
    while (end < areas.size() && areas[end].elevation == areas[i].elevation) end++;
    levels.push_back({i, end});
    const float px = areas[i].elevation * static_cast<float>(params.cell_w);
    const float dx = 0.3f * px, dy = 0.5f * px, blur = px, ambient_blur = std::max(2.0f, 0.25f * px);
    for (size_t k = i; k < end; k++) {
      const ElevatedArea & a = areas[k];
      AreaOps & op = ops[k];
      op.rect = visibleOf(a);
      const std::array<float, 4> & r = op.rect;
      op.radius = std::clamp(static_cast<float>(a.radius * params.display_scale), 0.0f, 0.5f * std::min(r[2], r[3]));
      if (a.scrim) continue;
      if (a.shadow && px > 0.0f) {
        op.shadow = static_cast<int32_t>(shadow_quads.size());
        auto add = [&](float offset_x, float offset_y, float sigma, float alpha) {
          ShadowQuad q{};
          const float reach = 3.0f * sigma;
          q.region[0] = r[0] + std::min(0.0f, offset_x) - reach;
          q.region[1] = r[1] + std::min(0.0f, offset_y) - reach;
          q.region[2] = r[2] + std::fabs(offset_x) + 2 * reach;
          q.region[3] = r[3] + std::fabs(offset_y) + 2 * reach;
          q.caster[0] = r[0] + offset_x;
          q.caster[1] = r[1] + offset_y;
          q.caster[2] = r[2];
          q.caster[3] = r[3];
          std::memcpy(q.outline, r.data(), sizeof q.outline);
          q.params[0] = sigma;
          q.params[1] = alpha;
          q.params[2] = op.radius;
          shadow_quads.push_back(q);
        };
        add(0, 0, ambient_blur / 2, ambient_alpha);
        add(dx, dy, blur / 2, key_alpha);
      }
      if (op.radius > 0.0f) {
        // The four corners, as squares of the radius: what lies outside the arc shows what was under the area.
        op.ears = static_cast<int32_t>(shape_quads.size());
        for (int c = 0; c < 4; c++) {
          const std::array<float, 4> ear{c % 2 ? r[0] + r[2] - op.radius : r[0], c / 2 ? r[1] + r[3] - op.radius : r[1], op.radius, op.radius};
          shape(ear, r, op.radius, 0.0f, 0.0f, a.corner_bg[static_cast<size_t>(c)].value_or(params.default_bg), 1.0f);
        }
      }
      if (a.shadow && a.border_px <= 0) {
        op.edges = static_cast<int32_t>(shape_quads.size());
        // The outline's own edges, drawn where it is in view, not ones along the line where the view cuts it.
        const std::array<float, 4> whole = rectOf(a);
        shape(r, whole, op.radius, 2.0f, 1.0f, Color::linear(1, 1, 1), highlight_alpha);
        shape(r, whole, op.radius, 3.0f, 1.0f, Color::linear(0, 0, 0), linearBlack(edge_alpha));
      }
    }
    i = end;
  }
  // Borders go over everything composed, last.
  for (size_t k = 0; k < areas.size(); k++) {
    const ElevatedArea & a = areas[k];
    if (a.border_px <= 0 || a.border_alpha <= 0.0f) continue;
    ops[k].border = static_cast<int32_t>(shape_quads.size());
    shape(ops[k].rect, ops[k].rect, ops[k].radius, 1.0f, std::max(1.0f, std::round(static_cast<float>(a.border_px * params.display_scale))), a.border_color,
          a.border_alpha);
  }

  // The backdrops: where each blurs and dims what is below it.
  struct LayerOp {
    bool active = false;
    std::array<float, 4> region{};    // in pixels
    std::array<float, 4> reach{};     // the region and what a vertical pass reads above and below it
    BlurKernel kernel;       // on the coarse grid
    int32_t factor = 1;       // how many times coarser than the pixels that is
    size_t grid = 0;          // its place in Impl::coarse, when factor > 1
    float spread = 0.0f;      // how far the blur carries light, in pixels
    float dim = 0.0f;
    std::array<float, 3> tint{};
    int32_t dim_quad = -1;            // a dim with no blur is one quad laid over
    Impl::FrozenBackdrop * frozen = nullptr;
    bool reuse = false;
  };
  std::vector<LayerOp> layer_ops(layers.size());
  std::vector<Quad> dim_quads;
  for (size_t k = 0; k < layers.size(); k++) {
    const Backdrop & b = layers[k].backdrop;
    if (!b.active()) continue;
    LayerOp & op = layer_ops[k];
    const float cw = static_cast<float>(params.cell_w), ch = static_cast<float>(params.cell_h);
    const float x0 = std::clamp(static_cast<float>(layers[k].col) * cw, 0.0f, size[0]);
    const float y0 = std::clamp(static_cast<float>(layers[k].row) * ch, 0.0f, size[1]);
    const float x1 = std::clamp(static_cast<float>(layers[k].col + layers[k].cols) * cw, 0.0f, size[0]);
    const float y1 = std::clamp(static_cast<float>(layers[k].row + layers[k].rows) * ch, 0.0f, size[1]);
    if (x1 <= x0 || y1 <= y0) continue;
    op.active = true;
    op.region = {x0, y0, x1 - x0, y1 - y0};
    op.dim = std::clamp(b.dim, 0.0f, 1.0f);
    const Color tint = b.tint.value_or(params.default_bg);
    op.tint = {tint.r(), tint.g(), tint.b()};
    if (b.blur > 0) {
      // A Gaussian whose spread grows with the blur: as two passes of half a row per step would.
      const float half_row = static_cast<float>(std::min(b.blur, Backdrop::kMaxBlur)) * ch / 2.0f;
      const float sigma = std::sqrt(2.0f * half_row * (half_row + 1.0f) / 3.0f);
      // The kernel has a fixed number of samples: a wide blur would space them apart and skip pixels, so it runs
      // on a grid coarse enough that they are next to each other.
      while (op.factor < (1 << kCoarseFactors) && sigma / static_cast<float>(op.factor) > 4.0f) {
        op.factor *= 2;
        op.grid = static_cast<size_t>(std::countr_zero(static_cast<uint32_t>(op.factor))) - 1;
      }
      op.kernel = BlurKernel::gaussian(sigma / static_cast<float>(op.factor));
      // On a coarse grid, one texel more when reduced and one when enlarged.
      op.spread = op.kernel.reach() * static_cast<float>(op.factor) + (op.factor > 1 ? 2.0f * static_cast<float>(op.factor) : 0.0f);
      const float reach = op.spread;
      const float ry0 = std::max(0.0f, y0 - reach), ry1 = std::min(size[1], y1 + reach);
      op.reach = {x0, ry0, x1 - x0, ry1 - ry0};
    } else {
      op.dim_quad = static_cast<int32_t>(dim_quads.size());
      dim_quads.push_back({x0, y0, x1 - x0, y1 - y0, tint.r() * op.dim, tint.g() * op.dim, tint.b() * op.dim, op.dim});
    }
  }
  // Keep only the rectangle affected by a blur, in the same format as the
  // scene. Cache memory is optional: if its limit or allocation fails, blur
  // live rather than changing the effect or failing the frame.
  constexpr uint64_t max_cache_bytes = 128ull * 1024 * 1024;
  uint64_t cache_bytes = 0;
  bool any_blur = false, capturing_backdrop = false;
  s.frozen_backdrops.resize(params.freeze_backdrops ? layers.size() : 0);
  for (size_t k = 0; k < layers.size(); k++) {
    LayerOp & op = layer_ops[k];
    const BackdropLayer & layer = layers[k];
    Impl::FrozenBackdrop * cache = params.freeze_backdrops ? &s.frozen_backdrops[k] : nullptr;
    const bool blurred = op.active && layer.backdrop.blur > 0;
    if (cache) {
      const auto w = static_cast<uint32_t>(op.region[2]), h = static_cast<uint32_t>(op.region[3]);
      const uint64_t bytes = static_cast<uint64_t>(w) * h * pixelBytes(kTargetFormat);
      if (blurred && layer.source_node && layer.source_scene && bytes <= max_cache_bytes - cache_bytes) {
        const Impl::FrozenBackdropKey key{layer.source_scene, layer.source_node, target.width(), target.height(),
                                          params.cell_w, params.cell_h, params.display_scale, params.default_fg, params.default_bg,
                                          params.family, params.proportional_family, layer.row, layer.col, layer.rows, layer.cols, layer.backdrop};
        if (cache->key != key) {
          *cache = {};
          cache->key = key;
        }
        if (!cache->image) {
          ImageDesc desc;
          desc.width = w;
          desc.height = h;
          desc.format = kTargetFormat;
          // An image view requires a view-compatible usage even for a
          // texture used only for copies.
          desc.usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
          cache->image = Image::create(*s.device, desc, nullptr);
        }
        if (cache->image) {
          cache_bytes += bytes;
          op.frozen = cache;
          op.reuse = cache->ready;
          capturing_backdrop = capturing_backdrop || !op.reuse;
        }
      } else {
        *cache = {};
      }
    }
    any_blur = any_blur || (blurred && !op.reuse);
  }
  // The scrolled planes: where each is, and its band, if any.
  struct BandOp {
    std::array<float, 4> plane{};  // the plane's rectangle in pixels: all that is drawn of it
    bool blended = false;          // the plane is laid over what is below with a blend
    bool has_band = false;
    std::array<float, 4> strip{};
    int32_t fill_quad = -1;        // a band of the normal mode is one quad
    BlendPush fill{};              // another mode is a blend over a copy of what is below
    int32_t border_first = -1, border_count = 0;
    struct Corner {
      std::array<float, 4> square;
      int32_t shape;
    };
    std::vector<Corner> corners;
  };
  std::vector<BandOp> band_ops(layers.size());
  bool any_blend = false;
  for (size_t k = 0; k < layers.size(); k++) {
    if (!layers[k].scroll) continue;
    const ScrollContent & c = *layers[k].scroll;
    BandOp & op = band_ops[k];
    const float cw = static_cast<float>(params.cell_w), ch = static_cast<float>(params.cell_h);
    op.plane = {static_cast<float>(c.col) * cw, static_cast<float>(c.row) * ch, static_cast<float>(c.cols) * cw, static_cast<float>(c.rows) * ch};
    op.blended = c.blended();
    any_blend |= op.blended;
    if (op.blended || !c.band) continue;
    const Band & b = *c.band;
    const double bx = (c.col + b.col) * params.cell_w, by = (c.row + b.row) * params.cell_h;
    op.has_band = true;
    op.strip = {static_cast<float>(bx), static_cast<float>(by), static_cast<float>(b.cols * params.cell_w), static_cast<float>(b.rows * params.cell_h)};
    if (b.blend == BlendMode::NORMAL) {
      op.fill_quad = static_cast<int32_t>(dim_quads.size());
      dim_quads.push_back({op.strip[0], op.strip[1], op.strip[2], op.strip[3], b.color.r() * b.alpha, b.color.g() * b.alpha, b.color.b() * b.alpha, b.alpha});
    } else {
      op.fill.target[0] = size[0];
      op.fill.target[1] = size[1];
      op.fill.mode = static_cast<float>(blendIndex(b.blend));
      op.fill.alpha = b.alpha;
      op.fill.colour[0] = b.color.r();
      op.fill.colour[1] = b.color.g();
      op.fill.colour[2] = b.color.b();
      any_blend = true;
    }
    if (b.border_px > 0) {
      const BandBorderShape border =
          bandBorder(b, bx, by, (c.col + b.border_skip_col) * params.cell_w, static_cast<double>(params.cell_w), static_cast<double>(params.cell_h));
      op.border_first = static_cast<int32_t>(dim_quads.size());
      const float a = b.border_alpha;
      for (const BandBorderRect & r : border.rects) {
        dim_quads.push_back({static_cast<float>(r.x), static_cast<float>(r.y), static_cast<float>(r.w), static_cast<float>(r.h), b.border_color.r() * a,
                             b.border_color.g() * a, b.border_color.b() * a, a});
        op.border_count++;
      }
      // A round corner is the arc of a ring along the band's outline, cut to the square it fills.
      for (const BandBorderCorner & corner : border.corners) {
        ShapeQuad q{};
        const std::array<float, 4> square{static_cast<float>(corner.x), static_cast<float>(corner.y), static_cast<float>(corner.size),
                                          static_cast<float>(corner.size)};
        std::memcpy(q.region, square.data(), sizeof q.region);
        std::memcpy(q.outline, op.strip.data(), sizeof q.outline);
        q.params[0] = static_cast<float>(corner.size);
        q.params[1] = 1.0f;
        q.params[2] = static_cast<float>(border.thickness);
        q.colour[0] = b.border_color.r();
        q.colour[1] = b.border_color.g();
        q.colour[2] = b.border_color.b();
        q.colour[3] = a;
        op.corners.push_back({square, static_cast<int32_t>(shape_quads.size())});
        shape_quads.push_back(q);
      }
    }
  }
  Buffer shadow_buffer, shape_buffer;
  if (!upload(shadow_quads.data(), shadow_quads.size() * sizeof(ShadowQuad), shadow_buffer)) return false;
  if (!upload(shape_quads.data(), shape_quads.size() * sizeof(ShapeQuad), shape_buffer)) return false;
  // Shadows need it too: what they fall on is put back from it where it stands as high.
  if (any_blend || !shadow_quads.empty()) {
    for (Image * image : {&s.snapshot, &s.plane_layer}) {
      if (*image && image->width() == target.width() && image->height() == target.height()) continue;
      ImageDesc desc;
      desc.width = target.width();
      desc.height = target.height();
      desc.format = kTargetFormat;
      desc.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
      *image = Image::create(*s.device, desc, error);
      if (!*image) return false;
    }
    s.blend_sets.write(s.blend_set, 0, s.snapshot, s.sampler);
    s.blend_sets.write(s.blend_set, 1, s.plane_layer, s.sampler);
  }
  // The caret: a bar at the cell's left edge, a hairline at 96 dpi and thicker with the scale.
  int32_t caret_quad = -1;
  if (params.caret && params.caret->row >= 0 && params.caret->row < frame.rows() && params.caret->col >= 0 && params.caret->col < frame.cols()) {
    const float bar = std::max(2.0f, std::round(2.0f * static_cast<float>(params.display_scale)));
    const Color ink = params.default_fg;
    caret_quad = static_cast<int32_t>(dim_quads.size());
    dim_quads.push_back({static_cast<float>(params.caret->col * params.cell_w), static_cast<float>(params.caret->row * params.cell_h), bar,
                         static_cast<float>(params.cell_h), ink.r(), ink.g(), ink.b(), 1.0f});
  }
  Buffer dim_buffer;
  if (!upload(dim_quads.data(), dim_quads.size() * sizeof(Quad), dim_buffer)) return false;
  // Light past white blooms where the frame has any: these are the places it may be, in pixels.
  std::vector<PixelRect> lit;
  if (params.bloom || capturing_backdrop) {
    const PixelRect everything{0, 0, static_cast<int32_t>(target.width()), static_cast<int32_t>(target.height())};
    auto over = [](const std::optional<Color> & c) { return c && std::max({c->r(), c->g(), c->b()}) > 1.0f; };
    auto pixelsOf = [](const std::array<float, 4> & r) {
      return PixelRect{static_cast<int32_t>(std::floor(r[0])), static_cast<int32_t>(std::floor(r[1])), static_cast<int32_t>(std::ceil(r[0] + r[2])),
                       static_cast<int32_t>(std::ceil(r[1] + r[3]))};
    };
    std::vector<bool> lit_runs, lit_images;
    for (const TextRun & run : info.text_runs) lit_runs.push_back(over(run.fg) || over(run.emphasis_fg));
    for (const cellui::ImagePlacement & place : images)
      lit_images.push_back(place.image && place.image->isHdr() && !(place.image->hdr_peak > 0.0f && place.image->hdr_peak <= 1.0f));
    auto marked = [](const std::vector<bool> & which, int mark) { return mark > 0 && static_cast<size_t>(mark) <= which.size() && which[static_cast<size_t>(mark - 1)]; };
    // The lit cells of a buffer drawn (dx, dy) pixels away and cut to `clip`; runs of cells that line up make one rectangle.
    auto addCells = [&](const CellBuffer & cells, float dx, float dy, const PixelRect & clip) {
      const float cw = static_cast<float>(params.cell_w), ch = static_cast<float>(params.cell_h);
      struct Run {
        int row, rows, col, end;
      };
      std::vector<Run> open;
      auto close = [&](const Run & o) {
        const PixelRect r = pixelsOf({static_cast<float>(o.col) * cw + dx, static_cast<float>(o.row) * ch + dy, static_cast<float>(o.end - o.col) * cw,
                                    static_cast<float>(o.rows) * ch}).clippedTo(clip);
        if (!r.empty()) lit.push_back(r);
      };
      for (int row = 0; row < cells.rows(); row++) {
        for (int col = 0; col < cells.cols();) {
          auto isLit = [&](int c) {
            const CellBuffer::Cell & cell = cells.at(row, c);
            return over(cell.fg) || over(cell.bg) || marked(lit_images, cell.image) || marked(lit_runs, cell.text_run);
          };
          if (!isLit(col)) {
            col++;
            continue;
          }
          int end = col + 1;
          while (end < cells.cols() && isLit(end)) end++;
          auto above = std::find_if(open.begin(), open.end(), [&](const Run & o) { return o.row + o.rows == row && o.col == col && o.end == end; });
          if (above != open.end()) above->rows++;
          else open.push_back({row, 1, col, end});
          col = end;
        }
        std::erase_if(open, [&](const Run & o) {
          if (o.row + o.rows > row) return false;
          close(o);
          return true;
        });
      }
      for (const Run & o : open) close(o);
    };
    for (size_t k = 0; k < layers.size(); k++) {
      const LayerOp & op = layer_ops[k];
      addCells(layers[k].cells, 0, 0, everything);
      if (layers[k].scroll) {
        const ScrollContent & c = *layers[k].scroll;
        const PixelRect plane = pixelsOf(band_ops[k].plane).clippedTo(everything);
        addCells(c.cells, static_cast<float>((c.col - c.shift_cols) * params.cell_w), static_cast<float>((c.row - c.shift_rows) * params.cell_h), plane);
        if (c.band && (over(c.band->color) || over(c.band->border_color))) lit.push_back(pixelsOf(band_ops[k].strip).clippedTo(plane));
      }
      if (!op.active || op.dim_quad >= 0) continue;
      // A blur spreads the light below it over its whole region.
      const PixelRect region = pixelsOf(op.region), read = region.grownBy(static_cast<int32_t>(op.spread));
      if (op.reuse ? op.frozen->may_emit : std::any_of(lit.begin(), lit.end(), [&](const PixelRect & r) { return r.overlaps(read); }))
        lit.push_back(region.clippedTo(everything));
    }
    addCells(frame, 0, 0, everything);
    for (size_t k = 0; k < areas.size(); k++)
      if (ops[k].border >= 0 && over(areas[k].border_color)) lit.push_back(pixelsOf(ops[k].rect).clippedTo(everything));
    std::erase_if(lit, [](const PixelRect & r) { return r.empty(); });
  }
  const bool light_possible = !lit.empty();
  const bool bloom_on = params.bloom && light_possible;
  if (any_blur || bloom_on) {
    if (!s.scratch || s.scratch.width() != target.width() || s.scratch.height() != target.height()) {
      ImageDesc desc;
      desc.width = target.width();
      desc.height = target.height();
      desc.format = kTargetFormat;
      desc.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
      s.scratch = Image::create(*s.device, desc, error);
      if (!s.scratch) return false;
    }
    s.blur_sets.write(s.blur_from_target, 0, target, s.linear);
    s.blur_sets.write(s.blur_from_scratch, 0, s.scratch, s.linear);
  }
  for (const LayerOp & op : layer_ops) {
    if (!op.active || op.dim_quad >= 0 || op.reuse || op.factor <= 1) continue;
    Impl::CoarseBlur & grid = s.coarse[op.grid];
    const auto factor = static_cast<uint32_t>(op.factor);
    ImageDesc desc;
    desc.width = (target.width() + factor - 1) / factor;
    desc.height = (target.height() + factor - 1) / factor;
    desc.format = kTargetFormat;
    desc.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    for (Image * image : {&grid.small, &grid.through}) {
      if (*image && image->width() == desc.width && image->height() == desc.height) continue;
      *image = Image::create(*s.device, desc, error);
      if (!*image) return false;
    }
    s.blur_sets.write(grid.from_small, 0, grid.small, s.linear);
    s.blur_sets.write(grid.from_through, 0, grid.through, s.linear);
  }
  bool compare_bloom = false;
  const BloomLook & look = params.bloom_look;
  const float sigma_core = look.core_radius * static_cast<float>(params.cell_h) / 2.0f;
  const float sigma_halo = look.halo_radius * static_cast<float>(params.cell_h) / 2.0f;
  std::vector<PixelRect> glow;  // the light and all it reaches, in rectangles that do not overlap: no other pixel changes
  // The halo is smooth, so it is blurred on a grid this many times coarser.
  const int32_t factor = haloGridFactor(sigma_halo);
  const uint32_t low_w = (target.width() + static_cast<uint32_t>(factor) - 1) / static_cast<uint32_t>(factor);
  const uint32_t low_h = (target.height() + static_cast<uint32_t>(factor) - 1) / static_cast<uint32_t>(factor);
  // The halo is blurred from the core's result, which has no detail too fine for that grid to hold steady, so
  // it adds only what the core's deviation lacks of its own.
  const BlurKernel core_kernel = BlurKernel::gaussian(sigma_core);
  const BlurKernel halo_kernel = BlurKernel::gaussian(std::sqrt(std::max(sigma_halo * sigma_halo - sigma_core * sigma_core, 0.0f)) / static_cast<float>(factor));
  if (bloom_on) {
    // The halo reaches past the core by its blur on the coarse grid, and one texel of it more when enlarged again.
    const auto reach = static_cast<int32_t>(core_kernel.reach()) + (static_cast<int32_t>(halo_kernel.reach()) + 1) * factor;
    const PixelRect everything{0, 0, static_cast<int32_t>(target.width()), static_cast<int32_t>(target.height())};
    // On whole blocks of the coarse grid, so rectangles that do not overlap share no texel of it either.
    for (const PixelRect & r : lit) glow.push_back(r.grownBy(reach).clippedTo(everything).alignedTo(factor).clippedTo(everything));
    glow = disjoint(glow);
    auto sized = [&](Image & image, uint32_t width, uint32_t height) {
      if (image && image.width() == width && image.height() == height) return true;
      if (s.bloom_reuse) s.bloom_reuse->invalidate();
      ImageDesc desc;
      desc.width = width;
      desc.height = height;
      desc.format = kTargetFormat;
      desc.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
      image = Image::create(*s.device, desc, error);
      return static_cast<bool>(image);
    };
    if (!sized(s.excess, target.width(), target.height()) || !sized(s.core_blur, target.width(), target.height()) || !sized(s.halo_blur, low_w, low_h))
      return false;
    s.blur_sets.write(s.blur_from_core, 0, s.core_blur, s.linear);
    if (factor > 1) {
      if (!sized(s.halo_small, low_w, low_h) || !sized(s.halo_scratch, low_w, low_h)) return false;
      s.blur_sets.write(s.blur_from_small, 0, s.halo_small, s.linear);
      s.blur_sets.write(s.blur_from_halo_scratch, 0, s.halo_scratch, s.linear);
    }
    s.blur_sets.write(s.blur_from_excess, 0, s.excess, s.linear);
    s.pair_sets.write(s.pair_set, 0, s.core_blur, s.linear);
    s.pair_sets.write(s.pair_set, 1, s.halo_blur, s.linear);
    if (params.reuse_bloom) {
      if (!s.bloom_reuse_tried) {
        s.bloom_reuse_tried = true;
        s.bloom_reuse = BloomReuse::create(*s.device);
      }
      if (s.bloom_reuse) {
        // A newly published HDR picture is a useful hint to avoid the
        // comparison. Only the GPU may conclude that the light is identical.
        std::vector<uint64_t> hdr_versions;
        for (const cellui::ImagePlacement & place : images) {
          if (place.image && place.image->isHdr()) hdr_versions.push_back(place.image->version);
        }
        compare_bloom = s.bloom_reuse->prepare(s.excess, s.linear, sigma_core, sigma_halo, hdr_versions, glow);
      }
    } else if (s.bloom_reuse) {
      s.bloom_reuse->invalidate();
    }
  }

  if (!s.uploads.flush(error)) return false;
  const bool ok = s.device->submitAndWait(
      [&](VkCommandBuffer commands) {
        s.uploads.record(commands);
        if (s.scene_timing) {
          s.scene_timing.reset(commands);
          s.scene_timing.write(commands, 0, VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT);
        }
        // What a blend reads must be in its layout whether or not the shader gets to it.
        if (any_blend) s.plane_layer.transition(commands, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        target.beginRendering(commands, true);
        auto bindQuads = [&](const Pipeline & pipeline, const Buffer & buffer, const void * push_data, uint32_t push_bytes) {
          pipeline.bind(commands);
          pipeline.push(commands, push_data, push_bytes);
          VkBuffer vk = buffer.vk();
          VkDeviceSize offset = 0;
          vkCmdBindVertexBuffers(commands, 0, 1, &vk, &offset);
        };
        // The part of a buffer of cells that shows between `top` and `bottom`, or all of it. The quads go down the rows, a
        // row high at the most, so what shows is one stretch of them.
        auto drawPass = [&](const CellPass & pass, float top = -std::numeric_limits<float>::max(), float bottom = std::numeric_limits<float>::max()) {
          const float row = static_cast<float>(params.cell_h);
          auto drawRows = [&](const auto & quads) {
            const auto first = std::partition_point(quads.begin(), quads.end(), [&](const auto & q) { return q.y + row <= top; });
            const auto last = std::partition_point(first, quads.end(), [&](const auto & q) { return q.y < bottom; });
            if (last != first) vkCmdDraw(commands, 4, static_cast<uint32_t>(last - first), 0, static_cast<uint32_t>(first - quads.begin()));
          };
          if (!pass.quads.empty()) {
            bindQuads(s.cells, pass.quad_buffer, size, sizeof size);
            drawRows(pass.quads);
          }
          if (!pass.batches.empty()) {
            bindQuads(s.pictures, pass.piece_buffer, &push, sizeof push);
            for (const Impl::Batch & batch : pass.batches) {
              if (pass.pieces[batch.first].y >= bottom || pass.pieces[batch.first + batch.count - 1].y + row <= top) continue;
              s.pictures.bindSet(commands, batch.texture->set);
              vkCmdDraw(commands, 4, batch.count, 0, batch.first);
            }
          }
          if (!pass.glyphs.empty()) {
            s.glyphs.bindSet(commands, s.glyph_set);
            bindQuads(s.glyphs, pass.glyph_buffer, size, sizeof size);
            drawRows(pass.glyphs);
          }
          if (!pass.runs.empty()) {
            s.runs.bindSet(commands, s.run_set);
            bindQuads(s.runs, pass.run_buffer, size, sizeof size);
            drawRows(pass.runs);
          }
        };
        // The frame's own cells, which the elevation passes draw again.
        auto drawCells = [&] { drawPass(passes[layers.size()]); };
        const VkRect2D whole{{0, 0}, {target.width(), target.height()}};
        auto scissorTo = [&](const std::array<float, 4> & r, VkRect2D * out = nullptr) {
          const int x0 = std::max(0, static_cast<int>(std::floor(r[0]))), y0 = std::max(0, static_cast<int>(std::floor(r[1])));
          const int x1 = std::min(static_cast<int>(target.width()), static_cast<int>(std::ceil(r[0] + r[2])));
          const int y1 = std::min(static_cast<int>(target.height()), static_cast<int>(std::ceil(r[1] + r[3])));
          if (x1 <= x0 || y1 <= y0) return false;
          const VkRect2D scissor{{x0, y0}, {static_cast<uint32_t>(x1 - x0), static_cast<uint32_t>(y1 - y0)}};
          vkCmdSetScissor(commands, 0, 1, &scissor);
          if (out) *out = scissor;
          return true;
        };
        // `push` laid over a copy of what the target holds inside `r`, with its mode; ends with the target
        // being drawn into, the scissor over `r`. Rendering must be closed.
        auto blendOver = [&](const std::array<float, 4> & r, const BlendPush & push_data) {
          VkRect2D area;
          if (!scissorTo(r, &area)) {
            target.beginRendering(commands, false);
            return;
          }
          target.transition(commands, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
          s.snapshot.transition(commands, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
          VkImageCopy copy{};
          copy.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
          copy.dstSubresource = copy.srcSubresource;
          copy.srcOffset = {area.offset.x, area.offset.y, 0};
          copy.dstOffset = copy.srcOffset;
          copy.extent = {area.extent.width, area.extent.height, 1};
          vkCmdCopyImage(commands, target.vk(), VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, s.snapshot.vk(), VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);
          s.snapshot.transition(commands, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
          target.beginRendering(commands, false);
          vkCmdSetScissor(commands, 0, 1, &area);
          s.blend.bind(commands);
          s.blend.bindSet(commands, s.blend_set);
          s.blend.push(commands, &push_data, sizeof push_data);
          vkCmdDraw(commands, 4, 1, 0, 0);
        };
        auto intersect = [](const std::array<float, 4> & a, const std::array<float, 4> & b) {
          const float x0 = std::max(a[0], b[0]), y0 = std::max(a[1], b[1]);
          const float x1 = std::min(a[0] + a[2], b[0] + b[2]), y1 = std::min(a[1] + a[3], b[1] + b[3]);
          return std::array<float, 4>{x0, y0, std::max(0.0f, x1 - x0), std::max(0.0f, y1 - y0)};
        };
        auto drawShadow = [&](int32_t first) {
          bindQuads(s.shadows, shadow_buffer, size, sizeof size);
          vkCmdDraw(commands, 4, 2, 0, static_cast<uint32_t>(first));
        };
        auto drawShapes = [&](int32_t first, uint32_t count) {
          bindQuads(s.shapes, shape_buffer, size, sizeof size);
          vkCmdDraw(commands, 4, count, 0, static_cast<uint32_t>(first));
        };
        // Copy the exact linear pixels between the target's rectangle and its
        // small cache. Rendering is ended and resumed with the rest of the
        // target untouched. The render submission completes before reuse.
        auto copyBackdrop = [&](const LayerOp & op, bool restore) {
          Image & cached = op.frozen->image;
          Image::endRendering(commands);
          Image & src = restore ? cached : target;
          Image & dst = restore ? target : cached;
          src.transition(commands, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
          dst.transition(commands, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
          VkImageCopy copy{};
          copy.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
          copy.dstSubresource = copy.srcSubresource;
          const VkOffset3D offset{static_cast<int32_t>(op.region[0]), static_cast<int32_t>(op.region[1]), 0};
          if (restore) copy.dstOffset = offset;
          else copy.srcOffset = offset;
          copy.extent = {cached.width(), cached.height(), 1};
          vkCmdCopyImage(commands, src.vk(), VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, dst.vk(), VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);
          target.beginRendering(commands, false);
        };
        // The same on a coarser grid: reduced, blurred there, and enlarged back into the layer's rectangle.
        auto coarseBackdrop = [&](const LayerOp & op) {
          Impl::CoarseBlur & grid = s.coarse[op.grid];
          const float n = static_cast<float>(op.factor);
          // `r`, grown by `margin` pixels, on the coarse grid.
          auto onGrid = [n](const std::array<float, 4> & r, float margin) {
            const float x0 = std::floor((r[0] - margin) / n), y0 = std::floor((r[1] - margin) / n);
            return std::array<float, 4>{x0, y0, std::ceil((r[0] + r[2] + margin) / n) - x0, std::ceil((r[1] + r[3] + margin) / n) - y0};
          };
          Image::endRendering(commands);
          target.transition(commands, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
          grid.small.beginRendering(commands, false);
          scissorTo(onGrid(op.region, op.spread));
          s.downsample.bind(commands);
          s.downsample.bindSet(commands, s.blur_from_target);
          s.downsample.push(commands, &op.factor, sizeof op.factor);
          vkCmdDraw(commands, 4, 1, 0, 0);
          Image::endRendering(commands);
          grid.small.transition(commands, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
          BlurPush blur{};
          blur.target[0] = static_cast<float>(grid.small.width());
          blur.target[1] = static_cast<float>(grid.small.height());
          blur.mirror = 1.0f;
          blur.kernel = op.kernel;
          // Along the rows, over the rows the next pass reads, with a texel around for the enlargement.
          auto rows = onGrid(op.region, n);
          rows[1] -= op.kernel.reach();
          rows[3] += 2.0f * op.kernel.reach();
          grid.through.beginRendering(commands, false);
          scissorTo(rows);
          s.blur.bind(commands);
          s.blur.bindSet(commands, grid.from_small);
          blur.dir[0] = 1.0f;
          s.blur.push(commands, &blur, sizeof blur);
          vkCmdDraw(commands, 4, 1, 0, 0);
          Image::endRendering(commands);
          grid.through.transition(commands, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
          grid.small.beginRendering(commands, false);
          scissorTo(onGrid(op.region, n));
          s.blur.bind(commands);
          s.blur.bindSet(commands, grid.from_through);
          blur.dir[0] = 0.0f;
          blur.dir[1] = 1.0f;
          s.blur.push(commands, &blur, sizeof blur);
          vkCmdDraw(commands, 4, 1, 0, 0);
          Image::endRendering(commands);
          grid.small.transition(commands, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
          // Enlarged (a blur of no taps, over a source `n` times the grid's size) and dimmed.
          BlurPush enlarge{};
          enlarge.target[0] = blur.target[0] * n;
          enlarge.target[1] = blur.target[1] * n;
          enlarge.mirror = 1.0f;
          enlarge.kernel = BlurKernel{};
          enlarge.dim = op.dim;
          enlarge.tint[0] = op.tint[0];
          enlarge.tint[1] = op.tint[1];
          enlarge.tint[2] = op.tint[2];
          target.beginRendering(commands, false);
          scissorTo(op.region);
          s.blur.bind(commands);
          s.blur.bindSet(commands, grid.from_small);
          s.blur.push(commands, &enlarge, sizeof enlarge);
          vkCmdDraw(commands, 4, 1, 0, 0);
          vkCmdSetScissor(commands, 0, 1, &whole);
          if (op.frozen) copyBackdrop(op, false);
        };
        // What is composed so far, blurred and dimmed inside the layer's rectangle.
        auto applyBackdrop = [&](const LayerOp & op) {
          if (op.reuse) {
            copyBackdrop(op, true);
            return;
          }
          if (op.dim_quad >= 0) {
            bindQuads(s.cells, dim_buffer, size, sizeof size);
            vkCmdDraw(commands, 4, 1, 0, static_cast<uint32_t>(op.dim_quad));
            return;
          }
          if (op.factor > 1) {
            coarseBackdrop(op);
            return;
          }
          BlurPush blur{};
          blur.target[0] = size[0];
          blur.target[1] = size[1];
          blur.mirror = 1.0f;
          blur.kernel = op.kernel;
          blur.tint[0] = op.tint[0];
          blur.tint[1] = op.tint[1];
          blur.tint[2] = op.tint[2];
          // Along the rows into the scratch image, over the rows the next pass reads...
          Image::endRendering(commands);
          target.transition(commands, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
          s.scratch.beginRendering(commands, false);
          scissorTo(op.reach);
          s.blur.bind(commands);
          s.blur.bindSet(commands, s.blur_from_target);
          blur.dir[0] = 1.0f;
          s.blur.push(commands, &blur, sizeof blur);
          vkCmdDraw(commands, 4, 1, 0, 0);
          Image::endRendering(commands);
          // ...then down the columns back into the target, which is dimmed in the same pass.
          s.scratch.transition(commands, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
          target.beginRendering(commands, false);
          scissorTo(op.region);
          s.blur.bind(commands);
          s.blur.bindSet(commands, s.blur_from_scratch);
          blur.dir[0] = 0.0f;
          blur.dir[1] = 1.0f;
          blur.dim = op.dim;
          s.blur.push(commands, &blur, sizeof blur);
          vkCmdDraw(commands, 4, 1, 0, 0);
          vkCmdSetScissor(commands, 0, 1, &whole);
          if (op.frozen) copyBackdrop(op, false);
        };
        // The shadows, corners, edges and borders of the areas in group `which`, over what is composed so far.
        // Those near glass go into the layer their cells are in, before its blur, so that they are blurred with them.
        std::vector<size_t> group(areas.size(), layers.size());
        for (size_t k = 0; k < areas.size(); k++) {
          const ElevatedArea & a = areas[k];
          // How far past its rectangle it draws, in cells: a shadow's reach, else the border's own cell.
          const float px = a.shadow ? a.elevation * static_cast<float>(params.cell_w) : 0.0f;
          const int rows = static_cast<int>(std::ceil(2.5f * px / static_cast<float>(params.cell_h))) + 1;
          const int cols = static_cast<int>(std::ceil(2.3f * px / static_cast<float>(params.cell_w))) + 1;
          if (areaReachCovered(layers, a, rows, cols)) group[k] = a.layer;
        }
        size_t drawing = layers.size();
        // The pixels of the areas from `first` on, from one image to the other; ends with the target being drawn
        // into. An area's cells may be in a layer below the frame, so what is composed is copied, not drawn again.
        std::vector<VkImageCopy> area_copies;
        auto copyAreas = [&](size_t first, Image & from, Image & to) {
          area_copies.clear();
          for (size_t j = first; j < areas.size(); j++) {
            if (areas[j].scrim || group[j] != drawing) continue;
            const std::array<float, 4> & r = ops[j].rect;
            const int x0 = std::max(0, static_cast<int>(std::floor(r[0]))), y0 = std::max(0, static_cast<int>(std::floor(r[1])));
            const int x1 = std::min(static_cast<int>(target.width()), static_cast<int>(std::ceil(r[0] + r[2])));
            const int y1 = std::min(static_cast<int>(target.height()), static_cast<int>(std::ceil(r[1] + r[3])));
            if (x1 <= x0 || y1 <= y0) continue;
            VkImageCopy copy{};
            copy.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
            copy.dstSubresource = copy.srcSubresource;
            copy.srcOffset = copy.dstOffset = {x0, y0, 0};
            copy.extent = {static_cast<uint32_t>(x1 - x0), static_cast<uint32_t>(y1 - y0), 1};
            area_copies.push_back(copy);
          }
          if (area_copies.empty()) return;
          Image::endRendering(commands);
          from.transition(commands, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
          to.transition(commands, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
          vkCmdCopyImage(commands, from.vk(), VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, to.vk(), VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                         static_cast<uint32_t>(area_copies.size()), area_copies.data());
          target.beginRendering(commands, false);
        };
        auto decorate = [&](size_t which) {
          drawing = which;
          if (std::find(group.begin(), group.end(), which) == group.end()) return;
          if (!shadow_quads.empty()) copyAreas(0, target, s.snapshot);
          // A range of cells {row, col, rows, cols} in pixels.
          auto pixelsOfCells = [&](const std::array<int, 4> & c) {
            return std::array<float, 4>{static_cast<float>(c[1] * params.cell_w), static_cast<float>(c[0] * params.cell_h),
                                        static_cast<float>(c[3] * params.cell_w), static_cast<float>(c[2] * params.cell_h)};
          };
          for (const Level & level : levels) {
            bool any_shadow = false;
            for (size_t k = level.first; k < level.last; k++) {
              if (group[k] != drawing || ops[k].shadow < 0) continue;
              drawShadow(ops[k].shadow);
              any_shadow = true;
            }
            // Each area at this height or above as it was, so a shadow falls only on what is lower.
            if (any_shadow) copyAreas(level.first, s.snapshot, target);
            for (size_t k = level.first; k < level.last; k++) {
              const AreaOps & op = ops[k];
              if (group[k] != drawing) continue;
              if (op.ears >= 0) {
                // What lay under the corners the radius cuts away, and the area's own shadow over it.
                drawShapes(op.ears, 4);
                if (op.shadow >= 0) {
                  for (int c = 0; c < 4; c++) {
                    const std::array<float, 4> ear{c % 2 ? op.rect[0] + op.rect[2] - op.radius : op.rect[0], c / 2 ? op.rect[1] + op.rect[3] - op.radius : op.rect[1],
                                                   op.radius, op.radius};
                    if (!scissorTo(ear)) continue;
                    drawShadow(op.shadow);
                  }
                  vkCmdSetScissor(commands, 0, 1, &whole);
                }
              }
              if (op.edges >= 0) drawShapes(op.edges, 2);
            }
          }
          for (size_t k = 0; k < areas.size(); k++) {
            if (group[k] != drawing || ops[k].border < 0) continue;
            drawShapes(ops[k].border, 1);
            // What a plane painted after this one shows over the border goes back over it.
            for (const std::array<int, 4> & cover : areas[k].covers) {
              const std::array<float, 4> r = pixelsOfCells(cover);
              if (!scissorTo(r)) continue;
              drawPass(passes[drawing], std::floor(r[1]), std::ceil(r[1] + r[3]));
            }
            vkCmdSetScissor(commands, 0, 1, &whole);
          }
        };
        for (size_t k = 0; k < layers.size(); k++) {
          drawPass(passes[k]);
          if (layers[k].scroll) {
            const BandOp & op = band_ops[k];
            if (op.blended) {
              // The plane drawn on its own, then laid over what is below with its blend.
              Image::endRendering(commands);
              s.plane_layer.beginRendering(commands, true);
              scissorTo(op.plane);
              drawPass(passes[scroll_base + k]);
              Image::endRendering(commands);
              s.plane_layer.transition(commands, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
              BlendPush blend{};
              blend.target[0] = size[0];
              blend.target[1] = size[1];
              blend.mode = static_cast<float>(blendIndex(layers[k].scroll->blend));
              blend.alpha = layers[k].scroll->blend_alpha;
              blend.use_layer = 1.0f;
              blendOver(op.plane, blend);
              vkCmdSetScissor(commands, 0, 1, &whole);
            } else {
              if (scissorTo(op.plane)) {
                drawPass(passes[scroll_base + k]);
                if (op.has_band) {
                  if (op.fill_quad >= 0) {
                    if (scissorTo(intersect(op.plane, op.strip))) {
                      bindQuads(s.cells, dim_buffer, size, sizeof size);
                      vkCmdDraw(commands, 4, 1, 0, static_cast<uint32_t>(op.fill_quad));
                    }
                  } else {
                    Image::endRendering(commands);
                    blendOver(intersect(op.plane, op.strip), op.fill);
                  }
                  scissorTo(op.plane);
                  if (op.border_count > 0) {
                    bindQuads(s.cells, dim_buffer, size, sizeof size);
                    vkCmdDraw(commands, 4, static_cast<uint32_t>(op.border_count), 0, static_cast<uint32_t>(op.border_first));
                  }
                  for (const BandOp::Corner & corner : op.corners) {
                    if (!scissorTo(intersect(op.plane, corner.square))) continue;
                    drawShapes(corner.shape, 1);
                  }
                }
              }
              vkCmdSetScissor(commands, 0, 1, &whole);
            }
          }
          decorate(k);
          if (layer_ops[k].active) applyBackdrop(layer_ops[k]);
        }
        drawCells();
        decorate(layers.size());
        if (caret_quad >= 0) {
          bindQuads(s.cells, dim_buffer, size, sizeof size);
          vkCmdDraw(commands, 4, 1, 0, static_cast<uint32_t>(caret_quad));
        }
        if (bloom_on) {
          // The light past white, blurred tight and wide, added back to the scene.
          auto scissorOver = [&](const PixelRect & r) {
            const VkRect2D area{{r.x0, r.y0}, {static_cast<uint32_t>(r.x1 - r.x0), static_cast<uint32_t>(r.y1 - r.y0)}};
            vkCmdSetScissor(commands, 0, 1, &area);
          };
          Image::endRendering(commands);
          target.transition(commands, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
          s.excess.beginRendering(commands, false);
          s.bloom_extract.bind(commands);
          s.bloom_extract.bindSet(commands, s.blur_from_target);
          s.bloom_extract.push(commands, size, sizeof size);
          for (const PixelRect & r : glow) {
            scissorOver(r);
            vkCmdDraw(commands, 4, 1, 0, 0);
          }
          Image::endRendering(commands);
          s.excess.transition(commands, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
          if (compare_bloom) s.bloom_reuse->compare(commands);
          // A rectangle of pixels on a grid `n` times coarser.
          auto onGrid = [](const PixelRect & r, int32_t n) { return PixelRect{r.x0 / n, r.y0 / n, (r.x1 + n - 1) / n, (r.y1 + n - 1) / n}; };
          auto drawReused = [&]() {
            if (compare_bloom) s.bloom_reuse->draw(commands);
            else vkCmdDraw(commands, 4, 1, 0, 0);
          };
          // What lies outside a rectangle is left over from other frames. It has no light, so nothing is read there, nor
          // in the half pixel by the edge where filtering would.
          auto drawBlur = [&](BlurPush & blur, int32_t n) {
            for (const PixelRect & full : glow) {
              const PixelRect r = onGrid(full, n);
              scissorOver(r);
              blur.bounds[0] = r.x0 == 0 ? 0.0f : static_cast<float>(r.x0) + 0.5f;
              blur.bounds[1] = r.y0 == 0 ? 0.0f : static_cast<float>(r.y0) + 0.5f;
              blur.bounds[2] = static_cast<float>(r.x1) == blur.target[0] ? blur.target[0] : static_cast<float>(r.x1) - 0.5f;
              blur.bounds[3] = static_cast<float>(r.y1) == blur.target[1] ? blur.target[1] : static_cast<float>(r.y1) - 0.5f;
              s.blur.push(commands, &blur, sizeof blur);
              drawReused();
            }
          };
          auto blurInto = [&](Image & out, VkDescriptorSet from, Image & through, VkDescriptorSet from_through, const BlurKernel & kernel, int32_t n) {
            BlurPush blur{};
            blur.target[0] = static_cast<float>(out.width());
            blur.target[1] = static_cast<float>(out.height());
            blur.kernel = kernel;
            through.beginRendering(commands, false);
            s.blur.bind(commands);
            s.blur.bindSet(commands, from);
            blur.dir[0] = 1.0f;
            drawBlur(blur, n);
            Image::endRendering(commands);
            through.transition(commands, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
            out.beginRendering(commands, false);
            s.blur.bind(commands);
            s.blur.bindSet(commands, from_through);
            blur.dir[0] = 0.0f;
            blur.dir[1] = 1.0f;
            drawBlur(blur, n);
            Image::endRendering(commands);
            out.transition(commands, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
          };
          blurInto(s.core_blur, s.blur_from_excess, s.scratch, s.blur_from_scratch, core_kernel, 1);
          if (factor > 1) {
            s.halo_small.beginRendering(commands, false);
            s.downsample.bind(commands);
            s.downsample.bindSet(commands, s.blur_from_core);
            s.downsample.push(commands, &factor, sizeof factor);
            for (const PixelRect & r : glow) {
              scissorOver(onGrid(r, factor));
              drawReused();
            }
            Image::endRendering(commands);
            s.halo_small.transition(commands, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
          }
          if (factor > 1) blurInto(s.halo_blur, s.blur_from_small, s.halo_scratch, s.blur_from_halo_scratch, halo_kernel, factor);
          else blurInto(s.halo_blur, s.blur_from_core, s.scratch, s.blur_from_scratch, halo_kernel, 1);
          target.beginRendering(commands, false);
          CompositePush composite{{size[0], size[1]}, {look.core_gain, look.halo_gain}, {}, static_cast<float>(factor)};
          s.bloom_composite.bind(commands);
          s.bloom_composite.bindSet(commands, s.pair_set);
          for (const PixelRect & r : glow) {
            scissorOver(r);
            const PixelRect low = onGrid(r, factor);
            composite.halo_bounds[0] = static_cast<float>(low.x0) + 0.5f;
            composite.halo_bounds[1] = static_cast<float>(low.y0) + 0.5f;
            composite.halo_bounds[2] = static_cast<float>(low.x1) - 0.5f;
            composite.halo_bounds[3] = static_cast<float>(low.y1) - 0.5f;
            s.bloom_composite.push(commands, &composite, sizeof composite);
            vkCmdDraw(commands, 4, 1, 0, 0);
          }
        }
        Image::endRendering(commands);
        if (s.scene_timing) s.scene_timing.write(commands, 1);
      },
      error);
  if (ok) s.uploads.clear();
  double gpu_ms = 0;
  if (ok && s.scene_timing && s.scene_timing.elapsedMs(0, 1, gpu_ms)) s.last_scene_gpu_ms = gpu_ms;
  if (bloom_on && params.reuse_bloom && s.bloom_reuse) {
    if (ok && compare_bloom) s.bloom_comparisons++;
    if (s.bloom_reuse->finish(s.excess, compare_bloom, ok)) s.bloom_reuses++;
  }
  if (ok) {
    for (const LayerOp & op : layer_ops) {
      if (!op.frozen) continue;
      if (op.reuse) s.frozen_backdrop_hits++;
      else {
        op.frozen->ready = true;
        // Conservative: the cache may contain HDR even if the current
        // source cells no longer do. Bloom runs on the composed scene.
        op.frozen->may_emit = light_possible;
        s.frozen_backdrops_kept++;
      }
    }
  } else {
    clearBackdropCache();
  }
  s.dropUnused();
  return ok;
}

}  // namespace cellui::vulkan
