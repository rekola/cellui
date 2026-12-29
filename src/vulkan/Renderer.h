#pragma once

// Draws a composed frame (the cells `Backend::present()` is given) into an
// FP16 target in linear Rec.2020, where 1.0 is SDR white and a colour above 1
// stays above 1. It is the passes of `plans/cellui-vulkan-backend.md`, one at
// a time; what a pass does not know of is not drawn yet.

#include "Device.h"
#include "GlyphAtlas.h"

#include <cellui/CellBuffer.h>
#include <cellui/Color.h>
#include <cellui/HdrBloom.h>
#include <cellui/PlaneInfo.h>

#include <optional>

namespace cellui::vulkan {

// A cell of the frame.
struct CaretCell {
  int row = 0, col = 0;
};

struct FrameParams {
  // One cell in target pixels.
  int cell_w = 8, cell_h = 16;
  // What a cell with no colour of its own is drawn in.
  Color default_fg = Color(255, 255, 255), default_bg = Color(0, 0, 0);
  // The display's scale (1 for 96 dpi): what a radius or a border in logical pixels comes to.
  double display_scale = 1.0;
  // The font of the cells' text ("monospace": the system's own).
  std::string family = "monospace";
  // The font of text the display lays out itself (a `TextRun` that is not monospace).
  std::string proportional_family = "sans-serif";
  // Light past white blooms (what the terminal does to a float picture, over the whole frame), with this look.
  bool bloom = true;
  bool reuse_bloom = true;  // exact reuse, independent of quality and cadence
  BloomLook bloom_look = kCpuBloom;
  // Reuse a full-resolution blurred region while its identity and geometry
  // are stable. This is a temporal policy, independent of presentation cadence.
  bool freeze_backdrops = false;
  // Where text is being typed: a bar at the left edge of this cell, in the default text colour, over everything.
  std::optional<CaretCell> caret;
};

struct RendererOptions {
  AtlasSize atlas;
};

class Renderer {
 public:
  ~Renderer();
  static std::unique_ptr<Renderer> create(const Device & device, const RendererOptions & options, std::string * error);
  static std::unique_ptr<Renderer> create(const Device & device, std::string * error) { return create(device, RendererOptions{}, error); }

  // The target a frame of `rows` x `cols` cells needs: the right size, FP16,
  // drawable, copyable in both directions and sampleable.
  Image makeTarget(int rows, int cols, const FrameParams & params, std::string * error) const;

  // Draws `frame` into `target` (cleared first) and waits for it.
  bool render(const CellBuffer & frame, const FrameParams & params, Image & target, std::string * error) { return render(frame, params, {}, target, error); }
  // With the pictures the cells' `image` marks refer to (index + 1): each marked
  // cell shows its part of the picture over its background, and a cell no mark
  // reaches (another plane covers it) shows none of it.
  bool render(const CellBuffer & frame, const FrameParams & params, const std::vector<cellui::ImagePlacement> & images, Image & target,
              std::string * error) {
    return render(frame, params, images, FrameInfo{}, target, error);
  }
  // And what the frame says of the planes above the base (`info.elevations`):
  // each height's shadows, with the areas at that height and above drawn again
  // over them, so a shadow falls only on what is lower.
  bool render(const CellBuffer & frame, const FrameParams & params, const std::vector<cellui::ImagePlacement> & images, const FrameInfo & info,
              Image & target, std::string * error);

  // How wide `text` is set in a text run's face, in cells (not whole ones), at the size the cells in `params` give;
  // -1 with why in `error` if there is no font to measure with. What `Backend::textWidth()` answers.
  double textWidth(const std::string & text, const FrameParams & params, int weight, bool italic, TextFont font, std::string * error);

  // The 8-bit image `toSdr()` fills, the scene's size.
  Image makeSdrTarget(const Image & scene, std::string * error) const;
  // The scene as 8-bit sRGB for a display that shows no more than white: colours outside sRGB are brought in at
  // their own lightness and hue, light past white is compressed (the colour drifting toward white), and the
  // rounding is dithered by the pixel's place alone, so the same scene always gives the same bytes.
  bool toSdr(Image & scene, Image & out, std::string * error);
  // The same recorded into the caller's commands, which nothing waits for: a host with frames in flight uses the next
  // slot for each, and a slot again when its last commands are over. The images must pass checkSdr() first.
  static constexpr size_t kOutputSlots = 2;
  bool checkSdr(const Image & scene, const Image & out, std::string * error) const;
  void recordSdr(VkCommandBuffer commands, size_t slot, Image & scene, Image & out);

  // Prepare the optional HDR10 pipeline before installing an HDR swapchain.
  bool prepareHdr10(std::string * error);
  // HDR10 target of the presentation extent, not necessarily the scene's size.
  Image makeHdr10Target(uint32_t width, uint32_t height, std::string * error) const;
  // Rec.2020 PQ in packed 10-bit UNORM, including the default background outside the scene.
  bool toHdr10(Image & scene, Image & out, float reference_white_nits, float headroom, Color background, std::string * error);
  // As for the 8-bit one.
  bool checkHdr10(const Image & scene, const Image & out, float reference_white_nits, float headroom, std::string * error);
  void recordHdr10(VkCommandBuffer commands, size_t slot, Image & scene, Image & out, float reference_white_nits, float headroom, Color background);

  // Optional scene-only timestamp queries. Rendering already waits for its
  // offscreen scene submission; reading the queries does not wait again.
  bool enableCostTiming();
  std::optional<double> lastSceneGpuMs() const;

  // Cached regions belong to the current display configuration.
  void clearBackdropCache();
  // Cumulative number of full-resolution regions captured and reused.
  size_t frozenBackdropsKept() const;
  size_t frozenBackdropHits() const;
  // Actual GPU comparisons and frames that skipped both convolutions.
  size_t bloomComparisons() const;
  size_t bloomReuses() const;

  // How many glyphs the atlas holds now (for a test).
  size_t atlasGlyphs() const;
  // How many pictures are on the GPU now (for a test).
  size_t pictureTextures() const;

 private:
  Renderer();
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace cellui::vulkan
