#include <cellui/SurfacePlane.h>

#include "SurfacePublished.h"

#include <algorithm>

namespace cellui {

namespace {

// Whether a grid holds exactly these cells and runs.
bool sameGrid(const scene::CellGrid & grid, const CellBuffer & cells, const std::vector<TextRun> & runs) {
  if (grid.rows() != cells.rows() || grid.cols() != cells.cols() || grid.runs() != runs) return false;
  for (int r = 0; r < cells.rows(); r++) {
    for (int c = 0; c < cells.cols(); c++) {
      if (!(grid.at(r, c) == cells.at(r, c))) return false;
    }
  }
  return true;
}

}  // namespace

void SurfacePlane::freeze(scene::Transaction & tx, int cell_height, int cell_width) {
  if (!published_) published_ = std::make_unique<Published>();
  Published & state = *published_;

  // Compared only when something was written since the last look (or the runs changed).
  if (!state.grid || local_.changed() || state.grid->runs().size() != texts_.size()) {
    local_.markUnchanged();
    if (!state.grid || !sameGrid(*state.grid, local_, texts_)) {
      state.grid = scene::CellGrid::make(local_, texts_);
      tx.content(node_, state.grid);
    }
  }

  // Its pictures.
  int picture_order = 0;
  std::vector<uint64_t> keys;
  for (const PlacedImage & placed : images_) {
    const uint64_t key = placed.key;
    const scene::PicturePlacement placement{placed.key, placed.shared, placed.clip_top, placed.clip_bottom, placed.max_rows, placed.max_cols};
    keys.push_back(key);
    PublishedPicture & pic = state.pictures[key];
    if (!pic.created) {
      pic.node = tx.create(node_);
      pic.created = true;
    }
    const scene::Position at{placed.row, placed.col};
    if (!(at == pic.position)) {
      tx.place(pic.node, at);
      pic.position = at;
    }
    scene::Size box{0, 0};
    if (const auto * graphics = placed.graphics()) {
      const int h = cell_height > 0 ? cell_height : cellui::graphics::kReferenceCellHeight;
      const int w = cell_width > 0 ? cell_width : cellui::graphics::kReferenceCellWidth;
      box = {std::min((graphics->height() - 1) / h + 1, placement.max_rows),
             std::min((graphics->width() - 1) / w + 1, placement.max_cols)};
    } else if (cell_height > 0 && cell_width > 0) {
      if (const auto * image = placed.image())
        box = {std::min(image->coveredRows(cell_height), placement.max_rows), std::min(image->coveredCols(cell_width), placement.max_cols)};
    }
    if (!(box == pic.size)) {
      tx.resize(pic.node, box);
      pic.size = box;
    }
    if (++picture_order != pic.order) {
      tx.order(pic.node, picture_order);
      pic.order = picture_order;
    }
    if (!(placement == pic.placement) || !pic.effects_sent) {
      scene::Effects picture_effects;
      picture_effects.picture = placement;
      tx.effects(pic.node, picture_effects);
      pic.placement = placement;
      pic.effects_sent = true;
    }
    if (placed.content != pic.content) {
      tx.content(pic.node, placed.content);
      pic.content = placed.content;
    }
  }
  // Those it no longer shows.
  for (uint64_t old : state.picture_keys) {
    if (std::find(keys.begin(), keys.end(), old) != keys.end()) continue;
    auto gone = state.pictures.find(old);
    if (gone == state.pictures.end()) continue;
    tx.destroy(gone->second.node);
    state.pictures.erase(gone);
  }
  state.picture_keys = std::move(keys);
}

}  // namespace cellui
