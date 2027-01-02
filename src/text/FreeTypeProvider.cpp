// Text on Linux with FreeType (faces and coverage), HarfBuzz (shaping), FriBidi (direction) and fontconfig (which face).

#include "TextProvider.h"

#include "ApplicationFontRegistry.h"

#include <algorithm>
#include <cstdlib>
#include <cmath>
#include <map>
#include <tuple>
#include <utility>

#include <fontconfig/fontconfig.h>
#include <fribidi.h>
#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_BITMAP_H
#include FT_OUTLINE_H
#include <hb-ft.h>
#include <utf8proc.h>

namespace cellui::text {

class FontSetup {
 public:
  FontSetup() : config(FcInitLoadConfigAndFonts()) {}
  ~FontSetup() {
    if (config) FcConfigDestroy(config);
  }
  FontSetup(const FontSetup &) = delete;
  FontSetup & operator=(const FontSetup &) = delete;
  FcConfig * const config;
};

std::shared_ptr<const FontSetup> loadFontSetup() { return std::make_shared<const FontSetup>(); }

namespace {

// The shear of a made-up italic, 16.16.
constexpr FT_Fixed kSlant = 0x3400;

// How much wider a made-up bold sets each glyph, in pixels: as FreeType's FT_GlyphSlot_Embolden.
double boldBy(double pixels) { return pixels / 24.0; }

struct Code {
  std::vector<FriBidiChar> points;
  std::vector<size_t> bytes;  // where each starts, and the text's size after the last
};

// A byte that is no UTF-8 is one U+FFFD; a control character is a space.
Code decode(std::string_view text) {
  Code code;
  for (size_t i = 0; i < text.size();) {
    utf8proc_int32_t c = 0;
    auto n = utf8proc_iterate(reinterpret_cast<const utf8proc_uint8_t *>(text.data()) + i,
                              static_cast<utf8proc_ssize_t>(text.size() - i), &c);
    if (n <= 0) {
      c = 0xFFFD;
      n = 1;
    }
    if (c < 0x20 || c == 0x7F) c = 0x20;
    code.points.push_back(static_cast<FriBidiChar>(c));
    code.bytes.push_back(i);
    i += static_cast<size_t>(n);
  }
  code.bytes.push_back(text.size());
  return code;
}

// Selectors, joiners and tags are the shaper's to apply: a face need not have them.
bool ignorable(FriBidiChar c) {
  return c == 0x200C || c == 0x200D || (c >= 0xFE00 && c <= 0xFE0F) || (c >= 0xE0000 && c <= 0xE01EF);
}

bool wantsColour(const FriBidiChar * code, size_t n) {
  for (size_t i = 0; i < n; i++) {
    if (code[i] == 0xFE0F) return true;
    if (code[i] == 0xFE0E) return false;
  }
  if (code[0] >= 0x1F1E6 && code[0] <= 0x1F1FF) return true;
  const utf8proc_property_t * p = utf8proc_get_property(static_cast<utf8proc_int32_t>(code[0]));
  return p->boundclass == UTF8PROC_BOUNDCLASS_EXTENDED_PICTOGRAPHIC && p->charwidth == 2;
}

// The pixels of one glyph: a byte of coverage each, or premultiplied RGBA.
struct Pixels {
  int left = 0, top = 0, width = 0, height = 0;
  bool colour = false;
  std::vector<uint8_t> data;
};

// A BGRA bitmap brought to `scale` of its size with its corner at (left, top): each pixel the average over what it
// covers.
Pixels scaled(const FT_Bitmap & b, double left, double top, double scale) {
  Pixels out;
  out.colour = true;
  out.left = static_cast<int>(std::floor(left));
  out.top = static_cast<int>(std::floor(top));
  out.width = static_cast<int>(std::ceil(left + b.width * scale)) - out.left;
  out.height = static_cast<int>(std::ceil(top + b.rows * scale)) - out.top;
  out.data.assign(static_cast<size_t>(out.width) * static_cast<size_t>(out.height) * 4, 0);
  for (int y = 0; y < out.height; y++)
    for (int x = 0; x < out.width; x++) {
      const double u0 = std::max(0.0, (out.left + x - left) / scale);
      const double u1 = std::min<double>(b.width, (out.left + x + 1 - left) / scale);
      const double v0 = std::max(0.0, (out.top + y - top) / scale);
      const double v1 = std::min<double>(b.rows, (out.top + y + 1 - top) / scale);
      double sum[4] = {0, 0, 0, 0};
      for (int v = static_cast<int>(v0); v < v1; v++)
        for (int u = static_cast<int>(u0); u < u1; u++) {
          const double area = (std::min<double>(u + 1, u1) - std::max<double>(u, u0)) *
                              (std::min<double>(v + 1, v1) - std::max<double>(v, v0));
          const unsigned char * p = b.buffer + v * b.pitch + u * 4;
          sum[0] += p[2] * area, sum[1] += p[1] * area, sum[2] += p[0] * area, sum[3] += p[3] * area;
        }
      uint8_t * to = &out.data[static_cast<size_t>(y * out.width + x) * 4];
      for (int i = 0; i < 4; i++) to[i] = static_cast<uint8_t>(std::min(255L, std::lround(sum[i] * scale * scale)));
    }
  return out;
}

// The glyphs over one another, in one box.
Coverage combine(const std::vector<Pixels> & glyphs) {
  Coverage out;
  if (glyphs.empty()) return out;
  out.left = glyphs[0].left;
  out.top = glyphs[0].top;
  int right = out.left, bottom = out.top;
  bool colour = false;
  for (const Pixels & p : glyphs) {
    out.left = std::min(out.left, p.left);
    out.top = std::min(out.top, p.top);
    right = std::max(right, p.left + p.width);
    bottom = std::max(bottom, p.top + p.height);
    colour = colour || p.colour;
  }
  out.width = right - out.left;
  out.height = bottom - out.top;
  const size_t size = static_cast<size_t>(out.width) * static_cast<size_t>(out.height);
  out.mask.assign(size, 0);
  if (colour) out.colour.assign(size * 4, 0);
  for (const Pixels & p : glyphs)
    for (int r = 0; r < p.height; r++)
      for (int c = 0; c < p.width; c++) {
        const size_t from = static_cast<size_t>(r * p.width + c);
        const size_t to = static_cast<size_t>((p.top - out.top + r) * out.width + (p.left - out.left + c));
        if (!p.colour) {
          out.mask[to] = static_cast<uint8_t>(p.data[from] + out.mask[to] * (255 - p.data[from]) / 255);
        } else {
          const int alpha = p.data[from * 4 + 3];
          for (size_t i = 0; i < 4; i++)
            out.colour[to * 4 + i] = static_cast<uint8_t>(p.data[from * 4 + i] + out.colour[to * 4 + i] * (255 - alpha) / 255);
        }
      }
  return out;
}

class FreeTypeProvider final : public TextProvider {
 public:
  FreeTypeProvider(std::shared_ptr<const FontSetup> setup, FT_Library library) : setup_(std::move(setup)), library_(library) {}
  ~FreeTypeProvider() override {
    for (auto & [key, face] : open_) {
      if (face.hb) hb_font_destroy(face.hb);
      if (face.ft) FT_Done_Face(face.ft);
    }
    for (auto & [key, fonts] : chains_)
      if (fonts) FcFontSetDestroy(fonts);
    FT_Done_FreeType(library_);
  }
  FreeTypeProvider(const FreeTypeProvider &) = delete;
  FreeTypeProvider & operator=(const FreeTypeProvider &) = delete;

  Shaped shape(std::string_view text, const Font & font, const std::vector<Span> & spans, Direction direction) override;
  Coverage draw(const Shaped & line, double x, double y, int group) override;

 private:
  struct Open {
    FT_Face ft = nullptr;
    hb_font_t * hb = nullptr;
  };

  // fontconfig's order of faces for a family, weight and slant.
  const FcFontSet * chain(const std::string & family, int weight, bool italic);
  // The face of a chain for one grapheme: the first, the asked-for one, where none has it.
  static int pick(const FcFontSet & fonts, const FriBidiChar * code, size_t n, bool colour_wanted);
  static Face faceOf(const FcFontSet & fonts, int i, int weight, bool italic);
  Open & open(const Face & face);
  // Sets the size; returns what the face's pixels are multiplied by: 1, or what brings a bitmap font's strike to it.
  static double setSize(FT_Face face, double pixels);

  std::shared_ptr<const FontSetup> setup_;
  FT_Library library_;
  std::map<std::tuple<std::string, int, bool>, FcFontSet *> chains_;
  std::map<std::pair<std::string, int>, Open> open_;
};

const FcFontSet * FreeTypeProvider::chain(const std::string & family, int weight, bool italic) {
  auto [it, fresh] = chains_.try_emplace({family, weight, italic}, nullptr);
  if (fresh) {
    FcPattern * want = FcPatternCreate();
    FcPatternAddString(want, FC_FAMILY, reinterpret_cast<const FcChar8 *>(family.c_str()));
    FcPatternAddInteger(want, FC_WEIGHT, FcWeightFromOpenType(weight));
    FcPatternAddInteger(want, FC_SLANT, italic ? FC_SLANT_ITALIC : FC_SLANT_ROMAN);
    FcConfigSubstitute(setup_->config, want, FcMatchPattern);
    FcDefaultSubstitute(want);
    FcResult result;
    it->second = FcFontSort(setup_->config, want, FcTrue, nullptr, &result);
    FcPatternDestroy(want);
  }
  return it->second;
}

int FreeTypeProvider::pick(const FcFontSet & fonts, const FriBidiChar * code, size_t n, bool colour_wanted) {
  // Looked at first: faces with colour for an emoji, faces without for a caller that takes a mask. Then all of them.
  const bool with_colour = colour_wanted && wantsColour(code, n);
  for (int pass = with_colour || !colour_wanted ? 0 : 1; pass < 2; pass++)
    for (int i = 0; i < fonts.nfont; i++) {
      FcBool colour = FcFalse;
      FcPatternGetBool(fonts.fonts[i], FC_COLOR, 0, &colour);
      if (pass == 0 && (colour == FcTrue) != with_colour) continue;
      FcCharSet * set = nullptr;
      if (FcPatternGetCharSet(fonts.fonts[i], FC_CHARSET, 0, &set) != FcResultMatch) continue;
      bool all = true;
      for (size_t k = 0; k < n && all; k++) all = ignorable(code[k]) || FcCharSetHasChar(set, code[k]);
      if (all) return i;
    }
  return 0;
}

Face FreeTypeProvider::faceOf(const FcFontSet & fonts, int i, int weight, bool italic) {
  FcPattern * p = fonts.fonts[i];
  Face face;
  FcChar8 * file = nullptr;
  if (FcPatternGetString(p, FC_FILE, 0, &file) == FcResultMatch) face.file = reinterpret_cast<const char *>(file);
  FcPatternGetInteger(p, FC_INDEX, 0, &face.index);
  int has = FC_WEIGHT_REGULAR, slant = FC_SLANT_ROMAN;
  FcPatternGetInteger(p, FC_WEIGHT, 0, &has);
  FcPatternGetInteger(p, FC_SLANT, 0, &slant);
  FcBool colour = FcFalse;
  FcPatternGetBool(p, FC_COLOR, 0, &colour);
  face.embolden = !colour && weight >= 600 && has < FC_WEIGHT_DEMIBOLD;
  face.slant = !colour && italic && slant == FC_SLANT_ROMAN;
  return face;
}

FreeTypeProvider::Open & FreeTypeProvider::open(const Face & face) {
  auto [it, fresh] = open_.try_emplace({face.file, face.index});
  if (fresh && !FT_New_Face(library_, face.file.c_str(), face.index, &it->second.ft)) {
    setSize(it->second.ft, 16);
    it->second.hb = hb_ft_font_create_referenced(it->second.ft);
    hb_ft_font_set_load_flags(it->second.hb, FT_LOAD_NO_HINTING | FT_LOAD_COLOR);
  }
  return it->second;
}

double FreeTypeProvider::setSize(FT_Face face, double pixels) {
  FT_Set_Transform(face, nullptr, nullptr);
  if (FT_IS_SCALABLE(face)) {
    FT_Set_Char_Size(face, 0, static_cast<FT_F26Dot6>(std::lround(pixels * 64)), 72, 72);
    return 1.0;
  }
  // The smallest strike that is no smaller than asked, else the largest.
  int best = 0;
  for (int i = 1; i < face->num_fixed_sizes; i++) {
    const double have = static_cast<double>(face->available_sizes[best].y_ppem) / 64.0;
    const double size = static_cast<double>(face->available_sizes[i].y_ppem) / 64.0;
    if (have < pixels ? size > have : size >= pixels && size < have) best = i;
  }
  FT_Select_Size(face, best);
  const double ppem = face->size->metrics.y_ppem;
  return ppem > 0 ? pixels / ppem : 1.0;
}

Shaped FreeTypeProvider::shape(std::string_view text, const Font & font, const std::vector<Span> & spans, Direction direction) {
  Shaped line;
  line.pixels = font.pixels;
  if (!(font.pixels > 0)) return line;

  // The line's height is the asked-for face's, whatever the text is.
  const FcFontSet * primary = chain(font.family, font.weight, font.italic);
  if (!primary || primary->nfont == 0) return line;
  if (Open & o = open(faceOf(*primary, 0, font.weight, font.italic)); o.ft) {
    const double scale = setSize(o.ft, font.pixels);
    line.ascent = static_cast<double>(o.ft->size->metrics.ascender) * scale / 64.0;
    line.descent = -static_cast<double>(o.ft->size->metrics.descender) * scale / 64.0;
  }

  const Code code = decode(text);
  const size_t count = code.points.size();
  if (count == 0) return line;
  const auto length = static_cast<FriBidiStrIndex>(count);

  std::vector<FriBidiCharType> types(count);
  std::vector<FriBidiBracketType> brackets(count);
  std::vector<FriBidiLevel> levels(count, 0);
  fribidi_get_bidi_types(code.points.data(), length, types.data());
  fribidi_get_bracket_types(code.points.data(), length, types.data(), brackets.data());
  FriBidiParType base = direction == Direction::LTR ? FRIBIDI_PAR_LTR
                        : direction == Direction::RTL ? FRIBIDI_PAR_RTL
                                                      : FRIBIDI_PAR_ON;
  (void)!fribidi_get_par_embedding_levels_ex(types.data(), brackets.data(), length, &base, levels.data());
  // Trailing spaces go to the line's direction (rule L1).
  (void)!fribidi_reorder_line(0, types.data(), length, 0, base, levels.data(), nullptr, nullptr);

  // Where graphemes start.
  std::vector<bool> starts(count, true);
  utf8proc_int32_t state = 0;
  for (size_t i = 1; i < count; i++)
    starts[i] = utf8proc_grapheme_break_stateful(static_cast<utf8proc_int32_t>(code.points[i - 1]),
                                                 static_cast<utf8proc_int32_t>(code.points[i]), &state);

  // A script for every code point: common and inherited ones take the one before, or the first there is.
  hb_unicode_funcs_t * unicode = hb_unicode_funcs_get_default();
  std::vector<hb_script_t> scripts(count);
  hb_script_t last = HB_SCRIPT_COMMON;
  auto own = [](hb_script_t s) { return s != HB_SCRIPT_COMMON && s != HB_SCRIPT_INHERITED && s != HB_SCRIPT_UNKNOWN; };
  for (size_t i = 0; i < count; i++) {
    const hb_script_t s = hb_unicode_script(unicode, code.points[i]);
    if (own(s)) {
      if (!own(last)) std::fill(scripts.begin(), scripts.begin() + static_cast<long>(i), s);
      last = s;
    }
    scripts[i] = last;
  }

  // A face and a group for every grapheme.
  std::vector<size_t> faces(count);
  std::vector<int> groups(count, 0);
  for (size_t from = 0; from < count;) {
    size_t to = from + 1;
    while (to < count && !starts[to]) to++;
    int weight = font.weight, group = 0;
    bool italic = font.italic;
    for (const Span & s : spans)
      if (code.bytes[from] >= s.from && code.bytes[from] < s.to) weight = s.weight, italic = s.italic, group = s.group;
    Face face;
    if (const ApplicationFont * shipped = applicationFontFor(code.points[from])) {
      face.file = shipped->path;
      face.embolden = weight >= 600;
      face.slant = italic;
    } else {
      const FcFontSet * fonts = chain(font.family, weight, italic);
      if (!fonts || fonts->nfont == 0) return line;
      face = faceOf(*fonts, pick(*fonts, &code.points[from], to - from, font.colour), weight, italic);
    }
    const auto known = std::find(line.faces.begin(), line.faces.end(), face);
    const auto index = static_cast<size_t>(known - line.faces.begin());
    if (known == line.faces.end()) line.faces.push_back(face);
    for (size_t i = from; i < to; i++) faces[i] = index, groups[i] = group;
    from = to;
  }

  // Items of one direction, face and script, then into visual order (rule L2). A change of group alone does not cut, so
  // a pair is kerned across a change of colour; each glyph takes the group of its cluster. Where one cluster (a
  // ligature) has two groups, the item is cut there after all.
  struct Item {
    size_t from, to;
  };
  std::vector<Item> items;
  for (size_t i = 0; i < count; i++) {
    if (i > 0 && levels[i] == levels[i - 1] && faces[i] == faces[i - 1] && scripts[i] == scripts[i - 1])
      items.back().to = i + 1;
    else
      items.push_back({i, i + 1});
  }
  FriBidiLevel highest = 0;
  for (const Item & it : items) highest = std::max(highest, levels[it.from]);
  for (int level = highest; level > 0; level--)
    for (size_t i = 0; i < items.size();) {
      size_t j = i;
      while (j < items.size() && levels[items[j].from] >= level) j++;
      std::reverse(items.begin() + static_cast<long>(i), items.begin() + static_cast<long>(j));
      i = j + 1;
    }

  // The pen's extent over each of HarfBuzz's clusters, by its first code point.
  struct Extent {
    double left, right;
    bool rtl;
  };
  std::map<size_t, Extent> extents;
  bool inked = false;
  for (size_t k = 0; k < items.size(); k++) {
    const Item item = items[k];
    const Face & face = line.faces[faces[item.from]];
    Open & o = open(face);
    if (!o.hb) continue;
    const double scale = setSize(o.ft, font.pixels);
    const bool rtl = levels[item.from] & 1;
    hb_buffer_t * buffer = hb_buffer_create();
    hb_buffer_add_utf32(buffer, code.points.data(), static_cast<int>(count), static_cast<unsigned>(item.from),
                        static_cast<int>(item.to - item.from));
    hb_buffer_set_direction(buffer, rtl ? HB_DIRECTION_RTL : HB_DIRECTION_LTR);
    hb_buffer_set_script(buffer, scripts[item.from]);
    if (!font.language.empty()) hb_buffer_set_language(buffer, hb_language_from_string(font.language.c_str(), -1));
    hb_buffer_guess_segment_properties(buffer);
    hb_ft_font_changed(o.hb);
    hb_shape(o.hb, buffer, nullptr, 0);
    unsigned n = 0;
    const hb_glyph_info_t * info = hb_buffer_get_glyph_infos(buffer, &n);
    const hb_glyph_position_t * at = hb_buffer_get_glyph_positions(buffer, &n);
    std::vector<bool> begins(item.to - item.from, false);
    for (unsigned g = 0; g < n; g++) begins[info[g].cluster - item.from] = true;
    size_t cut = item.from + 1;
    while (cut < item.to && (groups[cut] == groups[cut - 1] || begins[cut - item.from])) cut++;
    if (cut < item.to) {
      hb_buffer_destroy(buffer);
      // The two halves in the order they stand on the line.
      const Item first{item.from, cut}, second{cut, item.to};
      items[k] = rtl ? second : first;
      items.insert(items.begin() + static_cast<long>(k) + 1, rtl ? first : second);
      k--;  // back to the first half (the increment makes up for it at 0 too)
      continue;
    }
    for (unsigned g = 0; g < n; g++) {
      const double x = line.advance + at[g].x_offset * scale / 64.0;
      // A symbol font's glyph may be moved off its baseline (GlyphPlacement::CENTERED).
      const double y = -at[g].y_offset * scale / 64.0 - applicationFontRaise(code.points[info[g].cluster]) * font.pixels;
      double step = at[g].x_advance * scale / 64.0;
      if (face.embolden && step > 0) step += boldBy(font.pixels);
      line.glyphs.push_back({info[g].codepoint, faces[item.from], groups[info[g].cluster], x, y});
      if (info[g].codepoint == 0) line.missing++;
      hb_glyph_extents_t e;
      if (hb_font_get_glyph_extents(o.hb, info[g].codepoint, &e) && e.width != 0) {
        double left = x + e.x_bearing * scale / 64.0, right = left + e.width * scale / 64.0;
        const double top = y - e.y_bearing * scale / 64.0, bottom = top - e.height * scale / 64.0;
        if (face.slant) {
          const double shear = static_cast<double>(kSlant) / 65536.0;
          left += std::min(0.0, -bottom) * shear;
          right += std::max(0.0, -top) * shear;
        }
        if (face.embolden) right += boldBy(font.pixels);
        if (inked) {
          line.ink = {std::min(line.ink.left, left), std::min(line.ink.top, top), std::max(line.ink.right, right),
                      std::max(line.ink.bottom, bottom)};
        } else {
          line.ink = {left, top, right, bottom};
          inked = true;
        }
      }
      const auto [extent, fresh] = extents.try_emplace(info[g].cluster, Extent{line.advance, line.advance + step, rtl});
      if (!fresh) extent->second.right = line.advance + step;
      line.advance += step;
    }
    hb_buffer_destroy(buffer);
  }

  for (auto it = extents.begin(); it != extents.end(); ++it) {
    const size_t from = it->first;
    const size_t to = std::next(it) == extents.end() ? count : std::next(it)->first;
    Cluster c;
    c.from = code.bytes[from];
    c.to = code.bytes[to];
    c.left = it->second.left;
    c.width = it->second.right - it->second.left;
    c.rtl = it->second.rtl;
    for (size_t i = from; i < to; i++)
      if (i == from || starts[i]) c.graphemes.push_back(code.bytes[i]);
    line.clusters.push_back(std::move(c));
  }
  return line;
}

Coverage FreeTypeProvider::draw(const Shaped & line, double x, double y, int group) {
  std::vector<Pixels> glyphs;
  for (const Glyph & g : line.glyphs) {
    if (group >= 0 && g.group != group) continue;
    const Face & face = line.faces[g.face];
    Open & o = open(face);
    if (!o.ft) continue;
    const double scale = setSize(o.ft, line.pixels);
    const double left = x + g.x, base = y + g.y;
    const int col = static_cast<int>(std::floor(left)), row = static_cast<int>(std::lround(base));
    FT_Vector shift{static_cast<FT_Pos>(std::lround((left - col) * 64)), 0};
    FT_Matrix shear{0x10000, face.slant ? kSlant : 0, 0, 0x10000};
    FT_Set_Transform(o.ft, &shear, &shift);
    if (FT_Load_Glyph(o.ft, g.id, FT_LOAD_TARGET_LIGHT | FT_LOAD_COLOR)) continue;
    const FT_GlyphSlot slot = o.ft->glyph;
    if (face.embolden && slot->format == FT_GLYPH_FORMAT_OUTLINE)
      FT_Outline_Embolden(&slot->outline, static_cast<FT_Pos>(std::lround(boldBy(line.pixels) * 64)));
    if (FT_Render_Glyph(slot, FT_RENDER_MODE_NORMAL)) continue;
    const FT_Bitmap & b = slot->bitmap;
    if (b.width == 0 || b.rows == 0) continue;
    if (b.pixel_mode == FT_PIXEL_MODE_BGRA) {
      // A strike ignores the transform: its place is the whole position. A scalable colour glyph has the shift in it.
      const bool strike = !FT_IS_SCALABLE(o.ft);
      glyphs.push_back(scaled(b, (strike ? left : col) + slot->bitmap_left * scale,
                              row - slot->bitmap_top * scale, scale));
    } else if (b.pixel_mode == FT_PIXEL_MODE_GRAY) {
      Pixels p{col + slot->bitmap_left, row - slot->bitmap_top, static_cast<int>(b.width), static_cast<int>(b.rows), false, {}};
      for (int r = 0; r < p.height; r++) p.data.insert(p.data.end(), b.buffer + r * b.pitch, b.buffer + r * b.pitch + p.width);
      glyphs.push_back(std::move(p));
    }
  }
  return combine(glyphs);
}

}  // namespace

std::shared_ptr<const FontSetup> sharedFontSetup() {
  static const std::shared_ptr<const FontSetup> fonts = loadFontSetup();
  return fonts;
}

std::unique_ptr<TextProvider> switchedTextProvider() {
  const char * asked = std::getenv("CELLUI_TEXT");
  if (asked && std::string_view(asked) == "canvas") return nullptr;
  return makeTextProvider(sharedFontSetup());
}

std::unique_ptr<TextProvider> makeTextProvider(std::shared_ptr<const FontSetup> fonts) {
  if (!fonts || !fonts->config) return nullptr;
  FT_Library library = nullptr;
  if (FT_Init_FreeType(&library)) return nullptr;
  return std::make_unique<FreeTypeProvider>(std::move(fonts), library);
}

}  // namespace cellui::text
