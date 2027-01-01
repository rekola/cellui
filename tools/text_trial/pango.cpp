// PangoFT2, or PangoCairo with -DTRIAL_CAIRO: both shape with Pango, and differ in who draws.
#include "trial.h"

#include <algorithm>

#ifdef TRIAL_CAIRO
#include <pango/pangocairo.h>
#else
#include <pango/pangoft2.h>
#endif

namespace trial {

#ifdef TRIAL_CAIRO
const char * const kName = "PangoCairo";
#else
const char * const kName = "PangoFT2";
#endif

namespace {

class Pango final : public Provider {
 public:
  Pango() {
#ifdef TRIAL_CAIRO
    map_ = pango_cairo_font_map_new();
#else
    map_ = pango_ft2_font_map_new();
    pango_ft2_font_map_set_resolution(PANGO_FT2_FONT_MAP(map_), 72, 72);
    // Unhinted, as the other candidates are.
    pango_ft2_font_map_set_default_substitute(
        PANGO_FT2_FONT_MAP(map_),
        [](FcPattern * pattern, gpointer) {
          FcPatternDel(pattern, FC_HINTING);
          FcPatternAddBool(pattern, FC_HINTING, FcFalse);
        },
        nullptr, nullptr);
#endif
    context_ = pango_font_map_create_context(map_);
#ifdef TRIAL_CAIRO
    // Unhinted metrics and positions, so that an advance does not depend on where the text is drawn.
    cairo_font_options_t * options = cairo_font_options_create();
    cairo_font_options_set_hint_metrics(options, CAIRO_HINT_METRICS_OFF);
    cairo_font_options_set_hint_style(options, CAIRO_HINT_STYLE_NONE);
    cairo_font_options_set_antialias(options, CAIRO_ANTIALIAS_GRAY);
    pango_cairo_context_set_font_options(context_, options);
    cairo_font_options_destroy(options);
#endif
    pango_context_set_round_glyph_positions(context_, FALSE);
    layout_ = pango_layout_new(context_);
  }
  ~Pango() override {
    g_object_unref(layout_);
    g_object_unref(context_);
    g_object_unref(map_);
  }

  Line shape(const std::string & text, double px) override {
    PangoFontDescription * font = pango_font_description_from_string("sans");
    pango_font_description_set_absolute_size(font, px * PANGO_SCALE);
    pango_layout_set_font_description(layout_, font);
    pango_font_description_free(font);
    pango_layout_set_text(layout_, text.c_str(), static_cast<int>(text.size()));
    Line line;
    PangoRectangle logical;
    pango_layout_get_extents(layout_, nullptr, &logical);
    line.advance = logical.width / double(PANGO_SCALE);
    line.missing = pango_layout_get_unknown_glyphs_count(layout_);
    for (GSList * r = pango_layout_get_line_readonly(layout_, 0)->runs; r; r = r->next) {
      const auto * run = static_cast<PangoGlyphItem *>(r->data);
      for (int i = 0; i < run->glyphs->num_glyphs; i++) line.clusters.push_back(run->item->offset + run->glyphs->log_clusters[i]);
    }
    return line;
  }

  void draw(Image & image, double x, double y) override {
    const double top = y - pango_layout_get_baseline(layout_) / double(PANGO_SCALE);
#ifdef TRIAL_CAIRO
    cairo_surface_t * surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, image.width, image.height);
    cairo_t * cr = cairo_create(surface);
    cairo_set_source_rgb(cr, 1, 1, 1);
    cairo_move_to(cr, x, top);
    pango_cairo_show_layout(cr, layout_);
    cairo_surface_flush(surface);
    for (int row = 0; row < image.height; row++) {
      const unsigned char * from = cairo_image_surface_get_data(surface) + row * cairo_image_surface_get_stride(surface);
      for (int col = 0; col < image.width; col++, from += 4) {
        unsigned char * to = image.at(col, row);
        to[0] = from[2], to[1] = from[1], to[2] = from[0], to[3] = from[3];
      }
    }
    cairo_destroy(cr);
    cairo_surface_destroy(surface);
#else
    std::vector<unsigned char> grey(static_cast<size_t>(image.width) * static_cast<size_t>(image.height), 0);
    FT_Bitmap bitmap{};
    bitmap.width = static_cast<unsigned>(image.width);
    bitmap.rows = static_cast<unsigned>(image.height);
    bitmap.pitch = image.width;
    bitmap.buffer = grey.data();
    bitmap.num_grays = 256;
    bitmap.pixel_mode = FT_PIXEL_MODE_GRAY;
    pango_ft2_render_layout_subpixel(&bitmap, layout_, static_cast<int>(x * PANGO_SCALE), static_cast<int>(top * PANGO_SCALE));
    for (size_t i = 0; i < grey.size(); i++) std::fill_n(&image.rgba[i * 4], 4, grey[i]);
#endif
  }

 private:
  PangoFontMap * map_;
  PangoContext * context_;
  PangoLayout * layout_;
};

}  // namespace

std::unique_ptr<Provider> makeProvider() { return std::make_unique<Pango>(); }

}  // namespace trial
