// FreeType, HarfBuzz, fontconfig and FriBidi, with what Pango would do written here: itemising, fallback by grapheme
// cluster, visual order, and the drawing of colour bitmaps. One paragraph, one line.
#include "trial.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <map>

#include <fontconfig/fontconfig.h>
#include <fribidi.h>
#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_BITMAP_H
#include FT_OUTLINE_H
#include <hb-ft.h>
#include <utf8proc.h>

namespace trial {

const char * const kName = "FreeType + HarfBuzz + fontconfig + FriBidi";

namespace {

class Direct final : public Provider {
 public:
  Direct() {
    FT_Init_FreeType(&library_);
    config_ = FcInitLoadConfigAndFonts();
    FcPattern * want = FcNameParse(reinterpret_cast<const FcChar8 *>("sans"));
    FcConfigSubstitute(config_, want, FcMatchPattern);
    FcDefaultSubstitute(want);
    FcResult result;
    chain_ = FcFontSort(config_, want, FcTrue, nullptr, &result);
    FcPatternDestroy(want);
  }
  ~Direct() override {
    for (auto & [index, face] : faces_) {
      if (face.hb) hb_font_destroy(face.hb);
      if (face.ft) FT_Done_Face(face.ft);
    }
    FcFontSetDestroy(chain_);
    FcConfigDestroy(config_);
    FT_Done_FreeType(library_);
  }

  Line shape(const std::string & text, double px) override {
    glyphs_.clear();
    px_ = px;
    std::vector<FriBidiChar> code;
    std::vector<int> byte;  // of each code point
    for (size_t i = 0; i < text.size();) {
      utf8proc_int32_t c = 0;
      const auto n = utf8proc_iterate(reinterpret_cast<const utf8proc_uint8_t *>(text.data()) + i,
                                      static_cast<utf8proc_ssize_t>(text.size() - i), &c);
      if (n <= 0) break;
      code.push_back(static_cast<FriBidiChar>(c));
      byte.push_back(static_cast<int>(i));
      i += static_cast<size_t>(n);
    }
    Line line;
    if (code.empty()) return line;
    const int count = static_cast<int>(code.size());

    std::vector<FriBidiCharType> types(code.size());
    std::vector<FriBidiBracketType> brackets(code.size());
    std::vector<FriBidiLevel> levels(code.size());
    fribidi_get_bidi_types(code.data(), count, types.data());
    fribidi_get_bracket_types(code.data(), count, types.data(), brackets.data());
    FriBidiParType base = FRIBIDI_PAR_ON;
    (void)!fribidi_get_par_embedding_levels_ex(types.data(), brackets.data(), count, &base, levels.data());

    // A script for every code point: common and inherited ones take their neighbour's.
    hb_unicode_funcs_t * unicode = hb_unicode_funcs_get_default();
    std::vector<hb_script_t> script(code.size());
    hb_script_t last = HB_SCRIPT_LATIN;
    for (size_t i = 0; i < code.size(); i++) {
      hb_script_t s = hb_unicode_script(unicode, code[i]);
      if (s == HB_SCRIPT_COMMON || s == HB_SCRIPT_INHERITED || s == HB_SCRIPT_UNKNOWN) s = last;
      script[i] = last = s;
    }

    // A face for every grapheme cluster: the first of the chain that has all of it.
    std::vector<int> face(code.size());
    utf8proc_int32_t state = 0;
    size_t start = 0;
    for (size_t i = 1; i <= code.size(); i++) {
      if (i < code.size() && !utf8proc_grapheme_break_stateful(static_cast<utf8proc_int32_t>(code[i - 1]),
                                                               static_cast<utf8proc_int32_t>(code[i]), &state))
        continue;
      const int f = faceFor(&code[start], i - start);
      std::fill(face.begin() + static_cast<long>(start), face.begin() + static_cast<long>(i), f);
      start = i;
    }

    struct Item { size_t from, to; FriBidiLevel level; int face; hb_script_t script; };
    std::vector<Item> items;
    for (size_t i = 0; i < code.size(); i++) {
      if (!items.empty() && items.back().level == levels[i] && items.back().face == face[i] && items.back().script == script[i])
        items.back().to = i + 1;
      else
        items.push_back({i, i + 1, levels[i], face[i], script[i]});
    }
    // Visual order of the items (rule L2 on runs of one level).
    FriBidiLevel highest = 0;
    for (const Item & it : items) highest = std::max(highest, it.level);
    for (int level = highest; level > 0; level--)
      for (size_t i = 0; i < items.size();) {
        size_t j = i;
        while (j < items.size() && items[j].level >= level) j++;
        std::reverse(items.begin() + static_cast<long>(i), items.begin() + static_cast<long>(j));
        i = j + 1;
      }

    for (const Item & it : items) {
      Face & f = open(it.face);
      if (!f.ft) continue;
      const double scale = setSize(f, px);
      hb_buffer_t * buffer = hb_buffer_create();
      hb_buffer_add_utf32(buffer, code.data(), count, static_cast<unsigned>(it.from), static_cast<int>(it.to - it.from));
      hb_buffer_set_direction(buffer, (it.level & 1) ? HB_DIRECTION_RTL : HB_DIRECTION_LTR);
      hb_buffer_set_script(buffer, it.script);
      hb_buffer_guess_segment_properties(buffer);
      hb_ft_font_changed(f.hb);
      hb_shape(f.hb, buffer, nullptr, 0);
      unsigned n = 0;
      const hb_glyph_info_t * info = hb_buffer_get_glyph_infos(buffer, &n);
      const hb_glyph_position_t * at = hb_buffer_get_glyph_positions(buffer, &n);
      for (unsigned g = 0; g < n; g++) {
        glyphs_.push_back({it.face, info[g].codepoint, line.advance + at[g].x_offset * scale / 64.0, -at[g].y_offset * scale / 64.0});
        line.advance += at[g].x_advance * scale / 64.0;
        line.clusters.push_back(byte[info[g].cluster]);
        if (info[g].codepoint == 0) line.missing++;
      }
      hb_buffer_destroy(buffer);
    }
    return line;
  }

  void draw(Image & image, double x, double y) override {
    for (const Glyph & g : glyphs_) {
      Face & f = open(g.face);
      const double scale = setSize(f, px_);
      const double left = x + g.x, base = y + g.y;
      const int whole = static_cast<int>(std::floor(left));
      FT_Vector shift{static_cast<FT_Pos>(std::lround((left - whole) * 64)), 0};
      FT_Set_Transform(f.ft, nullptr, &shift);
      if (FT_Load_Glyph(f.ft, g.index, FT_LOAD_NO_HINTING | FT_LOAD_COLOR) || FT_Render_Glyph(f.ft->glyph, FT_RENDER_MODE_NORMAL))
        continue;
      const FT_GlyphSlot slot = f.ft->glyph;
      const FT_Bitmap & b = slot->bitmap;
      if (b.pixel_mode == FT_PIXEL_MODE_BGRA)
        scaled(image, b, left + slot->bitmap_left * scale, base - slot->bitmap_top * scale, scale);
      else if (b.pixel_mode == FT_PIXEL_MODE_GRAY)
        for (unsigned row = 0; row < b.rows; row++)
          for (unsigned col = 0; col < b.width; col++) {
            const unsigned char c = b.buffer[static_cast<int>(row) * b.pitch + static_cast<int>(col)];
            const unsigned char px[4] = {c, c, c, c};
            over(image, whole + slot->bitmap_left + static_cast<int>(col),
                 static_cast<int>(std::lround(base)) - slot->bitmap_top + static_cast<int>(row), px);
          }
    }
  }

 private:
  struct Face { FT_Face ft = nullptr; hb_font_t * hb = nullptr; };
  struct Glyph { int face; unsigned index; double x, y; };

  static void over(Image & image, int x, int y, const unsigned char (&src)[4]) {
    if (x < 0 || y < 0 || x >= image.width || y >= image.height) return;
    unsigned char * d = image.at(x, y);
    for (int i = 0; i < 4; i++) d[i] = static_cast<unsigned char>(src[i] + d[i] * (255 - src[3]) / 255);
  }

  // A colour bitmap comes at the font's own size: averaged down over the area of each pixel.
  static void scaled(Image & image, const FT_Bitmap & b, double left, double top, double scale) {
    const int x0 = static_cast<int>(std::floor(left)), x1 = static_cast<int>(std::ceil(left + b.width * scale));
    const int y0 = static_cast<int>(std::floor(top)), y1 = static_cast<int>(std::ceil(top + b.rows * scale));
    for (int y = y0; y < y1; y++)
      for (int x = x0; x < x1; x++) {
        const double u0 = std::max(0.0, (x - left) / scale), u1 = std::min<double>(b.width, (x + 1 - left) / scale);
        const double v0 = std::max(0.0, (y - top) / scale), v1 = std::min<double>(b.rows, (y + 1 - top) / scale);
        double sum[4] = {0, 0, 0, 0};
        for (int v = static_cast<int>(v0); v < v1; v++)
          for (int u = static_cast<int>(u0); u < u1; u++) {
            const double area = (std::min<double>(u + 1, u1) - std::max<double>(u, u0)) * (std::min<double>(v + 1, v1) - std::max<double>(v, v0));
            const unsigned char * p = b.buffer + v * b.pitch + u * 4;
            sum[0] += p[2] * area, sum[1] += p[1] * area, sum[2] += p[0] * area, sum[3] += p[3] * area;
          }
        unsigned char out[4];
        for (int i = 0; i < 4; i++) out[i] = static_cast<unsigned char>(std::lround(sum[i] * scale * scale));
        over(image, x, y, out);
      }
  }

  Face & open(int index) {
    auto [it, fresh] = faces_.try_emplace(index);
    if (fresh) {
      FcChar8 * file = nullptr;
      int sub = 0;
      FcPatternGetString(chain_->fonts[index], FC_FILE, 0, &file);
      FcPatternGetInteger(chain_->fonts[index], FC_INDEX, 0, &sub);
      if (file && !FT_New_Face(library_, reinterpret_cast<const char *>(file), sub, &it->second.ft)) {
        setSize(it->second, 16);
        it->second.hb = hb_ft_font_create_referenced(it->second.ft);
        hb_ft_font_set_load_flags(it->second.hb, FT_LOAD_NO_HINTING | FT_LOAD_COLOR);
      }
    }
    return it->second;
  }

  // Returns what the face's own units of pixels are multiplied by: 1, or less for a bitmap font's fixed size.
  static double setSize(Face & f, double px) {
    FT_Set_Transform(f.ft, nullptr, nullptr);
    if (FT_IS_SCALABLE(f.ft)) {
      FT_Set_Char_Size(f.ft, 0, static_cast<FT_F26Dot6>(std::lround(px * 64)), 72, 72);
      return 1.0;
    }
    FT_Select_Size(f.ft, 0);
    return px / (f.ft->size->metrics.y_ppem > 0 ? f.ft->size->metrics.y_ppem : px);
  }

  int faceFor(const FriBidiChar * code, size_t n) {
    // An emoji sequence belongs to the emoji font, even where a text font has its first character.
    const bool emoji = code[0] >= 0x1F000 && code[0] < 0x1FB00;
    for (int pass = emoji ? 0 : 1; pass < 2; pass++)
      for (int i = 0; i < chain_->nfont; i++) {
        FcBool colour = FcFalse;
        FcPatternGetBool(chain_->fonts[i], FC_COLOR, 0, &colour);
        if (pass == 0 && !colour) continue;
        FcCharSet * set = nullptr;
        if (FcPatternGetCharSet(chain_->fonts[i], FC_CHARSET, 0, &set) != FcResultMatch) continue;
        bool all = true;
        for (size_t k = 0; k < n && all; k++)
          all = code[k] == 0x200D || (code[k] >= 0xFE00 && code[k] <= 0xFE0F) || FcCharSetHasChar(set, code[k]);
        if (all) return i;
      }
    return 0;
  }

  FT_Library library_ = nullptr;
  FcConfig * config_ = nullptr;
  FcFontSet * chain_ = nullptr;
  std::map<int, Face> faces_;
  std::vector<Glyph> glyphs_;
  double px_ = 0;
};

}  // namespace

std::unique_ptr<Provider> makeProvider() { return std::make_unique<Direct>(); }

}  // namespace trial
