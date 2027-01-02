#include "TextRunSheet.h"

namespace cellui {

namespace {

std::string keyOf(const TextRun & run, int rows, int cols) {
  std::string key = run.text;
  key.push_back('\0');
  key += std::to_string(run.weight) + ',' + (run.italic ? 'i' : '-') + (run.underline ? 'u' : '-') + (run.overflow == TextOverflow::ELLIPSIS ? 'e' : '-') +
         std::to_string(static_cast<int>(run.align)) + ',' + std::to_string(static_cast<int>(run.font)) + ',' + std::to_string(rows) + 'x' +
         std::to_string(cols);
  key += ',' + std::to_string(run.font_scale);
  for (const auto & [from, to] : run.emphasis) key += ',' + std::to_string(from) + '-' + std::to_string(to);
  if (!run.emphasis_bold) key += ",n";
  for (const auto & [from, to] : run.italic_ranges) key += ",i" + std::to_string(from) + '-' + std::to_string(to);
  return key;
}

}  // namespace

std::unique_ptr<TextRunSheet> TextRunSheet::create(int cell_w, int cell_h, const std::string & proportional_family, const std::string & monospace_family,
                                                   const AtlasSize & size, std::string * error, double scale) {
  if (cell_w <= 0 || cell_h <= 0 || size.width < 2 * cell_w || size.initial_height < cell_h || size.max_height < size.initial_height) {
    if (error) *error = "a run atlas too small for its cells";
    return nullptr;
  }
  auto rasterizer = TextRunRasterizer::create(cell_w, cell_h, proportional_family, monospace_family, scale);
  if (!rasterizer) {
    if (error) *error = "no canvas backend to draw text with";
    return nullptr;
  }
  return std::unique_ptr<TextRunSheet>(new TextRunSheet(std::move(rasterizer), size));
}

void TextRunSheet::clear() {
  slots_.clear();
  sheet_.clear();
}

AtlasResult TextRunSheet::slot(const TextRun & run, int rows, int cols, AtlasSlot & out, std::string * error, int tile_row, int tile_col) {
  const TextRunRasterizer::Part part{tile_row * tile_rows_, tile_col * tile_cols_, std::min(tile_rows_, rows - tile_row * tile_rows_),
                                     std::min(tile_cols_, cols - tile_col * tile_cols_)};
  const std::string key = keyOf(run, rows, cols) + '@' + std::to_string(tile_row) + ',' + std::to_string(tile_col);
  if (auto found = slots_.find(key); found != slots_.end()) {
    out = found->second;
    return AtlasResult::OK;
  }
  if ((rows > tile_rows_ || cols > tile_cols_) && !rasterizer_->inked(run, rows, cols, part)) {
    out = AtlasSlot{};
    slots_.emplace(key, out);
    return AtlasResult::OK;
  }
  const auto place = sheet_.place(part.cols * cellWidth(), part.rows * cellHeight());
  if (!place) return AtlasResult::FULL;
  std::vector<uint8_t> text, emphasis;
  if (!rasterizer_->draw(run, rows, cols, part, text, emphasis)) {
    if (error) *error = "the text rasteriser drew nothing";
    return AtlasResult::FAILED;
  }
  size_t i = 0;
  for (int row = 0; row < place->h; row++) {
    uint8_t * dst = sheet_.row(place->x, place->y + row);
    for (int col = 0; col < place->w; col++, dst += 4, i++) {
      dst[0] = text[i];
      dst[1] = emphasis[i];
      dst[2] = 0;
      dst[3] = 255;
    }
  }
  out = *place;
  slots_.emplace(key, out);
  return AtlasResult::OK;
}

}  // namespace cellui
