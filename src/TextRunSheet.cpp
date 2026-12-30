#include "TextRunSheet.h"

namespace cellui {

namespace {

std::string keyOf(const TextRun & run, int rows, int cols) {
  std::string key = run.text;
  key.push_back('\0');
  key += std::to_string(run.weight) + ',' + (run.italic ? 'i' : '-') + (run.underline ? 'u' : '-') + (run.overflow == TextOverflow::ELLIPSIS ? 'e' : '-') +
         std::to_string(static_cast<int>(run.align)) + ',' + std::to_string(static_cast<int>(run.font)) + ',' + std::to_string(rows) + 'x' +
         std::to_string(cols);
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

AtlasResult TextRunSheet::slot(const TextRun & run, int rows, int cols, AtlasSlot & out, std::string * error) {
  const std::string key = keyOf(run, rows, cols);
  if (auto found = slots_.find(key); found != slots_.end()) {
    out = found->second;
    return AtlasResult::OK;
  }
  const auto place = sheet_.place(cols * cellWidth(), rows * cellHeight());
  if (!place) return AtlasResult::FULL;
  std::vector<uint8_t> text, emphasis;
  if (!rasterizer_->draw(run, rows, cols, text, emphasis)) {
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
