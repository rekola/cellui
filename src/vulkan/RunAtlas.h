#pragma once

// Text the display lays out itself (a TextRun in its box of cells): one mask for each distinct run and
// box, drawn once with canvas and kept in one RGBA8 texture. The red is the coverage of the run's own
// text, the green that of its emphasised parts, so the shader can colour the two differently.

#include "Device.h"
#include "GlyphAtlas.h"

#include <cellui/PlaneInfo.h>

#include <unordered_map>

namespace cellui::vulkan {

class RunAtlas {
 public:
  static std::unique_ptr<RunAtlas> create(const Device & device, int cell_w, int cell_h, const std::string & proportional_family,
                                          const std::string & monospace_family, const AtlasSize & size, std::string * error);
  ~RunAtlas();

  int cellWidth() const { return cell_w_; }
  int cellHeight() const { return cell_h_; }

  // The mask of `run` in a box of `rows` x `cols` cells, drawn first when it is new. FULL when the atlas has no
  // room (clear() it and ask again), FAILED with why in `error`.
  using Result = GlyphAtlas::Result;
  Result slot(const TextRun & run, int rows, int cols, GlyphSlot & out, std::string * error);

  // How wide the display sets `text`, in cells (not whole ones), in the face a run has.
  double width(const std::string & text, int weight, bool italic, TextFont font);

  int width() const { return limits_.width; }  // in texels
  // Says that a frame begins: until the next one, the atlas may grow past `max_height` once it has been emptied.
  void beginFrame() { emptied_ = false; }
  void clear();
  bool flush(UploadBatch & uploads, std::string * error);
  const Image & image() const { return image_; }
  size_t runs() const { return slots_.size(); }

 private:
  RunAtlas();
  struct Drawer;
  bool grow(std::string * error);

  const Device * device_ = nullptr;
  std::unique_ptr<Drawer> drawer_;
  int cell_w_ = 0, cell_h_ = 0;
  AtlasSize limits_;
  int height_ = 0;
  std::vector<uint8_t> pixels_;  // RGBA
  Image image_;
  int dirty_from_ = 0, dirty_to_ = 0;  // the rows the texture lacks
  bool emptied_ = false;               // in this frame
  int next_x_ = 0, next_y_ = 0, shelf_h_ = 0;
  std::unordered_map<std::string, GlyphSlot> slots_;
};

}  // namespace cellui::vulkan
