#include "TextParts.h"
#include <cellui/HdrBloom.h>
#include <cellui/HdrSplit.h>
#include <cellui/gtk/Window.h>
#include <cellui/StageStats.h>

#include <cellui/FrameGate.h>
#include <format>
#include <cctype>

#include <cellui/CellRasterizer.h>
#include <cellui/Utf8.h>
#include <cellui/gtk/GlibEventLoop.h>
#include "X11CapsLock.h"
#include "TextMargin.h"
#include "FontSpans.h"

#include <gtk/gtk.h>
#include <pango/pangocairo.h>

#include <hb.h>

#include <sys/eventfd.h>
#include <unistd.h>

#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <functional>
#include <map>
#include <set>
#include <tuple>
#include <utility>

namespace cellui::gtk {

namespace {

// Names an application's font over the characters of `text` it is for.
void addApplicationFonts(PangoAttrList * attrs, const std::string & text, double em) {
  size_t from = 0;
  for (const FontSpan & span : fontSpans(text, [](uint32_t) { return std::string(); })) {
    const size_t to = from + span.text.size();
    if (!span.family.empty()) {
      PangoAttribute * family = pango_attr_family_new(span.family.c_str());
      family->start_index = static_cast<guint>(from);
      family->end_index = static_cast<guint>(to);
      pango_attr_list_insert(attrs, family);
      if (span.raise != 0) {
        PangoAttribute * rise = pango_attr_rise_new(static_cast<int>(std::lround(span.raise * em * PANGO_SCALE)));
        rise->start_index = static_cast<guint>(from);
        rise->end_index = static_cast<guint>(to);
        pango_attr_list_insert(attrs, rise);
      }
    }
    from = to;
  }
}

// The em of a font in pixels.
double emOf(const PangoFontDescription * font) {
  const double size = static_cast<double>(pango_font_description_get_size(font)) / PANGO_SCALE;
  return pango_font_description_get_size_is_absolute(font) ? size : size * 96.0 / 72.0;
}

// The same on a layout that has no other attributes.
void addApplicationFonts(PangoLayout * layout, const std::string & text, const PangoFontDescription * font) {
  if (!usesApplicationFont(text)) return;
  PangoAttrList * attrs = pango_attr_list_new();
  addApplicationFonts(attrs, text, emOf(font));
  pango_layout_set_attributes(layout, attrs);
  pango_attr_list_unref(attrs);
}


using Clock = std::chrono::steady_clock;

double msSince(Clock::time_point t) { return std::chrono::duration<double, std::milli>(Clock::now() - t).count(); }

GskBlendMode gskBlendMode(BlendMode mode) {
  switch (mode) {
    case BlendMode::MULTIPLY: return GSK_BLEND_MODE_MULTIPLY;
    case BlendMode::SCREEN: return GSK_BLEND_MODE_SCREEN;
    case BlendMode::OVERLAY: return GSK_BLEND_MODE_OVERLAY;
    case BlendMode::DARKEN: return GSK_BLEND_MODE_DARKEN;
    case BlendMode::LIGHTEN: return GSK_BLEND_MODE_LIGHTEN;
    case BlendMode::DIFFERENCE: return GSK_BLEND_MODE_DIFFERENCE;
    case BlendMode::EXCLUSION: return GSK_BLEND_MODE_EXCLUSION;
    case BlendMode::HUE: return GSK_BLEND_MODE_HUE;
    case BlendMode::SATURATION: return GSK_BLEND_MODE_SATURATION;
    case BlendMode::COLOR: return GSK_BLEND_MODE_COLOR;
    case BlendMode::LUMINOSITY: return GSK_BLEND_MODE_LUMINOSITY;
    case BlendMode::NORMAL: break;
  }
  return GSK_BLEND_MODE_DEFAULT;
}

unsigned modsFrom(GdkModifierType state) {
  unsigned mods = 0;
  if (state & GDK_SHIFT_MASK) mods |= kModShift;
  if (state & GDK_CONTROL_MASK) mods |= kModCtrl;
  if (state & GDK_ALT_MASK) mods |= kModAlt;
  if (state & GDK_SUPER_MASK) mods |= kModSuper;
  if (state & GDK_META_MASK) mods |= kModMeta;
  return mods;
}

// The key id for a GDK keyval: a codepoint for a key that produces a
// character, a Key:: id for the others, 0 for one that is ignored (a
// modifier other than Shift on its own).
int keyFor(guint keyval, unsigned & mods) {
  if (keyval >= GDK_KEY_F1 && keyval <= GDK_KEY_F35) return Key::F1 + static_cast<int>(keyval - GDK_KEY_F1);
  if (keyval >= GDK_KEY_KP_0 && keyval <= GDK_KEY_KP_9) return '0' + static_cast<int>(keyval - GDK_KEY_KP_0);
  switch (keyval) {
    case GDK_KEY_Up: case GDK_KEY_KP_Up: return Key::Up;
    case GDK_KEY_Down: case GDK_KEY_KP_Down: return Key::Down;
    case GDK_KEY_Left: case GDK_KEY_KP_Left: return Key::Left;
    case GDK_KEY_Right: case GDK_KEY_KP_Right: return Key::Right;
    case GDK_KEY_Home: case GDK_KEY_KP_Home: return Key::Home;
    case GDK_KEY_End: case GDK_KEY_KP_End: return Key::End;
    case GDK_KEY_Page_Up: case GDK_KEY_KP_Page_Up: return Key::PageUp;
    case GDK_KEY_Page_Down: case GDK_KEY_KP_Page_Down: return Key::PageDown;
    case GDK_KEY_Insert: case GDK_KEY_KP_Insert: return Key::Insert;
    case GDK_KEY_Delete: case GDK_KEY_KP_Delete: return Key::Delete;
    case GDK_KEY_BackSpace: return Key::Backspace;
    case GDK_KEY_Return: case GDK_KEY_KP_Enter: case GDK_KEY_ISO_Enter: return Key::Enter;
    case GDK_KEY_Tab: return Key::Tab;
    case GDK_KEY_ISO_Left_Tab:
      mods |= kModShift;
      return Key::Tab;
    case GDK_KEY_Escape: return Key::Escape;
    case GDK_KEY_Menu: return Key::Menu;
    case GDK_KEY_KP_Divide: return Key::KpDivide;
    case GDK_KEY_KP_Multiply: return Key::KpMultiply;
    case GDK_KEY_KP_Add: return '+';
    case GDK_KEY_KP_Subtract: return '-';
    case GDK_KEY_KP_Decimal: return '.';
    case GDK_KEY_KP_Space: return ' ';
    default: break;
  }
  // A dead key makes no character of its own: the input method joins it to the next key.
  if (keyval >= GDK_KEY_dead_grave && keyval <= GDK_KEY_dead_greek) return 0;
  // Caps Lock is a key of its own (an application may bind it), and Shift is one to hold; the other locks and modifiers are not.
  if (keyval == GDK_KEY_Caps_Lock) return Key::CapsLock;
  if (keyval == GDK_KEY_Shift_L) return Key::LeftShift;
  if (keyval == GDK_KEY_Shift_R) return Key::RightShift;
  // Modifiers, locks and the other keys that make no character.
  if (keyval >= GDK_KEY_Shift_L && keyval <= GDK_KEY_Hyper_R) return 0;
  if (keyval == GDK_KEY_ISO_Level3_Shift || keyval == GDK_KEY_ISO_Level5_Shift || keyval == GDK_KEY_Mode_switch) return 0;
  return static_cast<int>(gdk_keyval_to_unicode(keyval));
}

// A numpad key as the keyboard's Num Lock says, whatever keyval the translation gave: the digit
// and the navigation key of one physical key are a pair, and the lock picks between them. GDK's own
// translation can lag behind the lock (the LED toggles, the keyval does not).
guint keypadForNumLock(guint keyval, bool num_lock) {
  struct Pair { guint digit, nav; };
  static constexpr Pair pairs[] = {
      {GDK_KEY_KP_0, GDK_KEY_KP_Insert}, {GDK_KEY_KP_1, GDK_KEY_KP_End},       {GDK_KEY_KP_2, GDK_KEY_KP_Down},
      {GDK_KEY_KP_3, GDK_KEY_KP_Page_Down}, {GDK_KEY_KP_4, GDK_KEY_KP_Left},   {GDK_KEY_KP_6, GDK_KEY_KP_Right},
      {GDK_KEY_KP_7, GDK_KEY_KP_Home},   {GDK_KEY_KP_8, GDK_KEY_KP_Up},       {GDK_KEY_KP_9, GDK_KEY_KP_Page_Up},
      {GDK_KEY_KP_Decimal, GDK_KEY_KP_Delete}};
  for (const Pair & pair : pairs)
    if (keyval == pair.digit || keyval == pair.nav) return num_lock ? pair.digit : pair.nav;
  return keyval;
}

}  // namespace

// The widget: a GtkWidget subclass whose snapshot() shows the frame.
struct _CelluiView {
  GtkWidget parent;
  Window::Impl * impl;
};
struct _CelluiViewClass {
  GtkWidgetClass parent_class;
};
using CelluiView = _CelluiView;
using CelluiViewClass = _CelluiViewClass;

}  // namespace cellui::gtk

namespace cellui::gtk {

constexpr int kBandRows = 4;

struct Window::Impl {
  Window * owner = nullptr;
  GlibEventLoop loop;
  // Frame pacing: the handler runs in a tick callback, which is on the view
  // only while a frame is wanted.
  FrameHandler frame_handler;
  NativeFrameGate frame_gate;
  GdkMonitor * cadence_monitor = nullptr;
  // Ticks since one asked for another; the tick callback goes on for a few so
  // that a stream of requests (the scopes' results, between two ticks) finds
  // it still there, instead of adding it again each frame and paying the frame
  // clock's start-up for every one.
  int idle_ticks = 0;
  static constexpr int kLingerTicks = 8;
  bool in_tick = false;
  bool presented_in_tick = false;
  guint tick_id = 0;
  static gboolean onTick(GtkWidget *, GdkFrameClock * clock, gpointer data);
  void noteTick(GdkFrameClock * clock, bool drew);
  void refreshCadence(GdkFrameClock * clock);
  // The frame clock's paint phase, which holds the snapshot and GSK's rendering of it: FrameStats::paint_ms_*.
  bool paint_watched = false;
  gint64 paint_start_us = 0;
  void watchPaint(GdkFrameClock * clock);
  // Presentation information and diagnostic frame-clock readings, not quality evidence.
  LinkMonitor link{{}, graphicalCadence()};
  // Match a submitted cell frame to its snapshot. Repaints of an old frame
  // and coalesced-away submissions do not manufacture resource readings.
  std::optional<RenderingCostSample> next_preparation, queued_preparation;
  std::optional<std::pair<Clock::time_point, RenderingCostSample>> completed_cost;
  FrameRateMeter frame_rate;
  bool last_tick_drew = false;
  gint64 last_tick_us = 0;
  // The frame clock's running time at the last reading, in microseconds.
  int64_t link_last_reading_us = 0;
  // The current monitor, even while the frame clock is idle.
  GdkMonitor * monitorAtWindow() const;
  void watchMonitor(GdkMonitor * monitor);
  GtkWidget * window = nullptr;
  GtkWidget * view = nullptr;
  std::unique_ptr<CellRasterizer> rasterizer;
  // The cell font in the weights and slants shown (made on first use, by
  // weight * 2 + italic),
  // and one render node per glyph, colour and face, shared by every cell
  // that shows it, so a glyph is shaped once.
  PangoContext * text_context = nullptr;
  PangoFontDescription * cell_base = nullptr;
  std::map<int, PangoFontDescription *> cell_fonts;
  // The weight the cell font really draws a requested one in: its nearest face, or
  // the weight itself for a variable font. Weights that come out the same are one
  // to the caches, so a weight that looks like another costs nothing.
  std::map<int, int> shown_weights;
  int shownWeight(int weight);
  PangoFontDescription * cellFont(int style);
  struct Glyph {
    std::string text;
    uint32_t color;
    int style;
    bool operator<(const Glyph & o) const { return std::tie(text, color, style) < std::tie(o.text, o.color, o.style); }
  };
  std::map<Glyph, GskRenderNode *> glyph_nodes;
  // A glyph in a face, shaped once: the colour of a glyph is a node made from this one
  // (recolourText()), so a colour never shapes the text again.
  struct Shape {
    std::string text;
    int style;
    bool operator<(const Shape & o) const { return std::tie(text, style) < std::tie(o.text, o.style); }
  };
  std::map<Shape, GskRenderNode *> glyph_shapes;
  GskRenderNode * layoutGlyph(const std::string & text, int style, const GdkRGBA & color);
  GskRenderNode * glyphNode(const CellBuffer::Cell & cell, const Color & fg);
  // A laid-out run of text, in its box, as one node at the box's corner: everything that shapes it is the key, so a
  // table that scrolls or redraws lays out only the runs it did not show a frame ago. Two generations: a run not
  // asked for since the generation before last is let go, so what is kept is about a screenful, whatever scrolled by.
  struct RunKey {
    std::string text;
    uint32_t color, emphasis_color;
    int weight, w, h;
    std::vector<std::pair<int, int>> emphasis;
    bool italic, underline, ellipsis, has_emphasis_color, single_row;
    int align;
    std::vector<uint32_t> emphasis_colors;
    bool emphasis_bold;
    std::vector<std::pair<int, int>> italic_ranges;
    bool operator<(const RunKey & o) const {
      return std::tie(text, color, emphasis_color, weight, w, h, emphasis, italic, underline, ellipsis, has_emphasis_color, single_row, align,
                      emphasis_colors, emphasis_bold, italic_ranges) <
             std::tie(o.text, o.color, o.emphasis_color, o.weight, o.w, o.h, o.emphasis, o.italic, o.underline, o.ellipsis, o.has_emphasis_color,
                      o.single_row, o.align, o.emphasis_colors, o.emphasis_bold, o.italic_ranges);
    }
  };
  std::map<RunKey, GskRenderNode *> run_nodes, run_nodes_old;
  static constexpr size_t kRunNodesPerGeneration = 1024;
  GskRenderNode * runNode(const TextRun & run, int box_rows, int box_cols);
  void forgetRuns();
  GskRenderNode * textNode(const CellBuffer & cells, int r0, int r1);

  DisplayInfo display_info;
  int rows = 0, cols = 0;
  int cell_h = 0, cell_w = 0;
  // The cell font's own ascent and descent in pixels, not whole ones, where its baseline lies in a cell,
  // and the height Pango gives a line of it (Pango units).
  double font_ascent = 0, font_descent = 0;
  int cell_baseline = 0, font_line_height = 0;

  std::deque<BackendEvent> queue;

  // The frame being shown: what lies above the backdrops, and the layers
  // below each of them.
  CellBuffer frame{ 0, 0 };
  CursorRequest cursor;
  std::vector<ImagePlacement> images;
  std::vector<BackdropLayer> layers;
  std::vector<ElevatedArea> elevations;
  // The runs of text the display lays out, which cells are marked with.
  std::vector<TextRun> text_runs;
  // The proportional face: the system's own UI font, sized to a cell's height.
  PangoFontDescription * proportional = nullptr;
  float proportional_baseline = 0.0f;  // from the row's top
  // The areas planes asked a pointer shape for, and the one now set.
  std::vector<CursorArea> mouse_cursors;
  MouseCursor shown_cursor = MouseCursor::DEFAULT;
  // What a layer's cells are drawn from, kept while the cells it comes from
  // are unchanged, in bands of rows so a change in a few rows (the scopes,
  // while playing) redoes only those: the backgrounds as a render node of
  // colour rectangles, and the text as a see-through texture. Pictures are not
  // here: they are textures of their own (imageTexture()), laid over the
  // backgrounds each frame.
  struct Painted {
    struct Band {
      uint64_t bg_print = 0, text_print = 0;
      bool bg_valid = false, text_valid = false;
      GskRenderNode * bg = nullptr;
      GskRenderNode * text = nullptr;  // glyphs and underlines, from the band's top-left corner
    };
    uint64_t shape = 0;
    std::vector<Band> bands;
  };
  // The textures of the pictures cells show, by the picture they come from:
  // a picture is uploaded when it is new or has a new version.
  struct ImageTexture {
    std::shared_ptr<const Image> image;
    uint64_t version = 0;
    GdkTexture * texture = nullptr;
    // For a float picture, the light past white (HdrLayers::glow), to be blurred over the texture;
    // null when there is none.
    GdkTexture * glow = nullptr;
    // Whether every pixel of the picture is opaque.
    bool opaque = false;
    // The bloom of `glow`, blurred once on the GPU and kept, since it depends only on the picture, its size
    // on the screen and the cell height (bloomTextures()): `light`, the core and the halo with their alpha,
    // reaching past the picture's box by `spill_reach` on every side; and `lit`, an opaque picture with that
    // light screened over it (null for one with transparent pixels).
    GdkTexture * light = nullptr, * lit = nullptr;
    float bloom_w = 0, bloom_h = 0, spill_reach = 0;
    int bloom_cell_h = 0;
    bool used = false;
    void releaseBloom() {
      for (GdkTexture ** t : {&light, &lit}) {
        if (*t) g_object_unref(*t);
        *t = nullptr;
      }
      bloom_cell_h = 0;
    }
    void release() {
      if (texture) g_object_unref(texture);
      if (glow) g_object_unref(glow);
      texture = glow = nullptr;
      releaseBloom();
    }
  };
  std::map<const Image *, ImageTexture> image_textures;
  std::vector<Painted> painted;
  // Only the covered rectangle is frozen at a reduced temporal budget. Unlike
  // a live stack key, this key deliberately does not depend on the scene below.
  struct FrozenBackdropKey {
    uint64_t source_scene, source_node;
    int width, height, cell_w, cell_h, scale_factor;
    double display_scale;
    Color fg, bg;
    int row, col, rows, cols;
    Backdrop effect;
    bool operator==(const FrozenBackdropKey &) const = default;
  };
  // The full live stack is keyed by its contents and kept as a texture
  // when stable. A frozen backdrop instead holds only the affected region.
  struct StackCache {
    uint64_t key = 0;
    int same = 0;
    GdkTexture * texture = nullptr;
    std::optional<FrozenBackdropKey> frozen_key;
    GdkTexture * frozen = nullptr;
    void releaseLive() {
      if (texture) g_object_unref(texture);
      texture = nullptr;
      key = 0;
      same = 0;
    }
    void releaseFrozen() {
      if (frozen) g_object_unref(frozen);
      frozen = nullptr;
      frozen_key.reset();
    }
    void release() {
      releaseLive();
      releaseFrozen();
    }
  };
  std::vector<StackCache> stack_cache;
  FrameStats stats;


  std::set<guint> held_keys;
  // Joins dead keys and compose sequences into the character they make. Only a dead key, and the
  // keys that follow it until the sequence ends, go through it: the other keys' presses and releases
  // are wanted as they are.
  GtkIMContext * im_context = nullptr;
  bool composing = false;
  // The keys whose press the input method took: their release is nothing too.
  std::set<guint> consumed_keys;
  int last_row = -1, last_col = -1;
  // The pointer's position in cells, with the fraction.
  float last_fy = -1, last_fx = -1;
  bool pointer_position_valid = false;
  double scroll_x = 0, scroll_y = 0;

  void push(BackendEvent event) { queue.push_back(std::move(event)); }
  // The cell under a pixel, clamped to the grid.
  void cellAt(double x, double y, int & row, int & col) const {
    col = std::clamp(static_cast<int>(std::floor(x / cell_w)), 0, std::max(0, cols - 1));
    row = std::clamp(static_cast<int>(std::floor(y / cell_h)), 0, std::max(0, rows - 1));
  }

  // The position under a pixel in cells, with the fraction, clamped to the grid.
  void cellPosition(double x, double y, float & fy, float & fx) const {
    float max_x = std::max(0.0f, static_cast<float>(cols) - 0.001f), max_y = std::max(0.0f, static_cast<float>(rows) - 0.001f);
    fx = std::clamp(static_cast<float>(x / cell_w), 0.0f, max_x);
    fy = std::clamp(static_cast<float>(y / cell_h), 0.0f, max_y);
  }

  void measure(const WindowOptions & options);
  void snapshot(GtkSnapshot * snapshot);
  const Painted & paint(size_t slot, const CellBuffer & cells, bool transparent);
  // A layer: backgrounds, then the pictures its cells show (`cells`, null for
  // none), then the text; at cell (row, col) of the screen.
  void appendPainted(GtkSnapshot * snapshot, const Painted & painted, const CellBuffer * cells, int row = 0, int col = 0);
  void appendImages(GtkSnapshot * snapshot, const CellBuffer & cells, const Painted & layer_bands);
  void appendTextRuns(GtkSnapshot * snapshot, const CellBuffer & cells);
  GdkTexture * imageTexture(const ImagePlacement & placement);
  bool bloomTextures(ImageTexture & entry, GdkTexture * texture, float w, float h, GskScalingFilter filter);
  GdkTexture * renderTexture(GskRenderNode * node, const graphene_rect_t & area);
  static void release(Painted & p) {
    for (Painted::Band & band : p.bands) releaseBand(band);
    p = {};
  }
  static void releaseBand(Painted::Band & band) {
    if (band.bg) gsk_render_node_unref(band.bg);
    if (band.text) gsk_render_node_unref(band.text);
    band = {};
  }
  GskRenderNode * paintedNode(const Painted & painted, const CellBuffer & cells);
  void appendShadows(GtkSnapshot * snap, GskRenderNode * top, GskRenderNode * below, const std::vector<GskRenderNode *> & stacks);
  void forgetTextures() {
    for (Painted & p : painted) release(p);
    for (StackCache & c : stack_cache) c.release();
    stack_cache.clear();
    for (auto & [key, entry] : image_textures) entry.release();
    image_textures.clear();
  }
  void allocated(int width, int height);
  void pasteClipboard(bool shortcut);
  // The display's own text selection (Backend::setNativeSelection): a drag with the left button selects the cells
  // between where it began and where it is, in reading order, and Ctrl+C copies their text. The application is
  // told nothing of the pointer or the selection meanwhile.
  // A selection begins only on a raised plane (a dialog) and stays inside it: the rows between its ends run from that
  // plane's left edge to its right, not the window's. A press on what lies behind it begins none.
  struct Selection {
    bool has = false, dragging = false;
    int from_row = 0, from_col = 0, to_row = 0, to_col = 0;
    int min_row = 0, min_col = 0, max_row = 0, max_col = 0;  // the cells it can reach, ends included
  };
  Selection beginSelection(int row, int col) const;
  // Calls `fn(row, from, to)` for each row of the selection with the columns it covers there, top to bottom.
  void forEachSelectedRow(const std::function<void(int, int, int)> & fn) const;
  struct Spot {
    const CellBuffer * cells = nullptr;
    int row = 0, col = 0;
  };
  bool native_selection = false;
  CellArea selection_exclusion;  // a press here is the application's all the same
  bool excluded_drag = false;
  Selection selection;
  void clearSelection();
  Spot spotAt(int row, int col) const;
  std::string runPiece(const TextRun & run, int box_cols, int from, int to) const;
  std::string rowText(int row, int from, int to) const;
  std::string selectedText() const;
  bool keyEvent(GtkEventController * controller, guint keyval, GdkModifierType state, bool pressed, guint keycode);
  void commitText(const char * text);
  void buttonEvent(int button, double x, double y, bool pressed, GdkModifierType state);
  void motionEvent(double x, double y, GdkModifierType state);
  void updateMouseCursor();
  bool scrollEvent(double dx, double dy, bool surface_units, GdkModifierType state);
};

}  // namespace cellui::gtk

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wcast-qual"
#pragma GCC diagnostic ignored "-Wcast-align"
#pragma GCC diagnostic ignored "-Wold-style-cast"
#pragma GCC diagnostic ignored "-Wmissing-declarations"
#pragma GCC diagnostic ignored "-Wsign-conversion"
#pragma GCC diagnostic ignored "-Wpedantic"
#pragma GCC diagnostic ignored "-Wshadow"

using cellui::gtk::CelluiView;
using cellui::gtk::CelluiViewClass;

G_DEFINE_TYPE(CelluiView, cellui_view, GTK_TYPE_WIDGET)

static void cellui_view_snapshot(GtkWidget * widget, GtkSnapshot * snapshot) {
  auto * self = reinterpret_cast<CelluiView *>(widget);
  if (self->impl) self->impl->snapshot(snapshot);
}

static void cellui_view_size_allocate(GtkWidget * widget, int width, int height, int) {
  auto * self = reinterpret_cast<CelluiView *>(widget);
  if (self->impl) self->impl->allocated(width, height);
}

static void cellui_view_measure(GtkWidget * widget, GtkOrientation orientation, int, int * minimum, int * natural, int * minimum_baseline,
                                int * natural_baseline) {
  auto * self = reinterpret_cast<CelluiView *>(widget);
  int cells = 1, wanted = 1;
  if (self->impl) {
    bool horizontal = orientation == GTK_ORIENTATION_HORIZONTAL;
    int cell = horizontal ? self->impl->cell_w : self->impl->cell_h;
    cells = horizontal ? 20 : 6;
    wanted = (horizontal ? self->impl->cols : self->impl->rows);
    *minimum = cells * cell;
    *natural = wanted * cell;
  } else {
    *minimum = *natural = 1;
  }
  *minimum_baseline = *natural_baseline = -1;
}

static void cellui_view_class_init(CelluiViewClass * klass) {
  auto * widget_class = GTK_WIDGET_CLASS(klass);
  widget_class->snapshot = cellui_view_snapshot;
  widget_class->size_allocate = cellui_view_size_allocate;
  widget_class->measure = cellui_view_measure;
}

static void cellui_view_init(CelluiView * self) {
  self->impl = nullptr;
  gtk_widget_set_focusable(GTK_WIDGET(self), TRUE);
  gtk_widget_set_can_focus(GTK_WIDGET(self), TRUE);
}

#pragma GCC diagnostic pop

namespace cellui::gtk {

GdkMonitor * Window::Impl::monitorAtWindow() const {
  if (window) {
    if (GdkSurface * surface = gtk_native_get_surface(GTK_NATIVE(window)))
      return gdk_display_get_monitor_at_surface(gtk_widget_get_display(window), surface);
  }
  return nullptr;
}

void Window::Impl::watchMonitor(GdkMonitor * monitor) {
  if (monitor == cadence_monitor) return;
  if (cadence_monitor) {
    g_signal_handlers_disconnect_by_data(cadence_monitor, this);
    g_object_unref(cadence_monitor);
  }
  cadence_monitor = monitor;
  next_preparation.reset();
  queued_preparation.reset();
  completed_cost.reset();
  link.invalidateRenderingCostHistory();
  frame_gate.resetPhase();
  if (cadence_monitor) {
    g_object_ref(cadence_monitor);
    g_signal_connect(cadence_monitor, "notify::refresh-rate", G_CALLBACK(+[](GObject *, GParamSpec *, gpointer data) {
      auto * self = static_cast<Impl *>(data);
      self->refreshCadence(gtk_widget_get_frame_clock(self->view));
    }), this);
  }
}

void Window::Impl::refreshCadence(GdkFrameClock * clock) {
  watchMonitor(monitorAtWindow());
  const int milli_hz = cadence_monitor ? gdk_monitor_get_refresh_rate(cadence_monitor) : 0;
  double hz = milli_hz > 0 ? milli_hz / 1000.0 : 0.0;
  RefreshSource source = hz > 0 ? RefreshSource::MODE : RefreshSource::UNKNOWN;
  if (source == RefreshSource::UNKNOWN && clock) {
    gint64 refresh_us = 0;
    gdk_frame_clock_get_refresh_info(clock, gdk_frame_clock_get_frame_time(clock), &refresh_us, nullptr);
    if (refresh_us > 0) {
      hz = 1e6 / static_cast<double>(refresh_us);
      source = RefreshSource::ESTIMATED;
    }
  }
  const auto & cadence = link.status().cadence;
  // Do not turn tiny fluctuations of the clock-period estimate into mode changes.
  if (source == cadence.refresh_source && cadence.refresh_hz &&
      (hz == *cadence.refresh_hz || (source == RefreshSource::ESTIMATED && std::abs(hz / *cadence.refresh_hz - 1) < 0.001))) return;
  if (source == RefreshSource::UNKNOWN && cadence.refresh_source == RefreshSource::UNKNOWN) return;
  frame_rate = FrameRateMeter{};
  link_last_reading_us = 0;
  last_tick_us = 0;
  last_tick_drew = false;
  next_preparation.reset();
  queued_preparation.reset();
  completed_cost.reset();
  link.setDescription(refreshRateText(hz, source == RefreshSource::ESTIMATED));
  link.setGraphicalRefresh(hz, source);
  frame_gate.setCadence(link.status().cadence);
}

void Window::Impl::noteTick(GdkFrameClock * clock, bool drew) {
  gint64 time = gdk_frame_clock_get_frame_time(clock);
  gint64 since_last = time - last_tick_us;
  if (last_tick_drew && last_tick_us > 0 && since_last > 25000 && since_last < 200000) stats.late_ticks++;
  last_tick_drew = drew;
  last_tick_us = time;
  frame_rate.tick(time, drew);
  // A reading a second of running time, diagnostic only.
  int64_t running = frame_rate.runningUs();
  if (running - link_last_reading_us < 1'000'000) return;
  auto fps = frame_rate.rate();
  if (!fps) return;
  link_last_reading_us = running;
  const auto & cadence = link.status().cadence;
  stats.link_readings++;
  link.setDescription(refreshRateText(cadence.refresh_hz.value_or(0), cadence.refresh_source == RefreshSource::ESTIMATED, fps), true);
}

void Window::Impl::watchPaint(GdkFrameClock * clock) {
  if (paint_watched) return;
  paint_watched = true;
  g_signal_connect(clock, "before-paint", G_CALLBACK(+[](GdkFrameClock *, gpointer data) { static_cast<Impl *>(data)->paint_start_us = g_get_monotonic_time(); }), this);
  g_signal_connect(clock, "after-paint", G_CALLBACK(+[](GdkFrameClock *, gpointer data) {
    auto * self = static_cast<Impl *>(data);
    if (self->paint_start_us == 0) return;  // the clock was already painting when it was watched
    const double ms = static_cast<double>(g_get_monotonic_time() - self->paint_start_us) / 1000.0;
    self->stats.paints++;
    self->stats.paint_ms_total += ms;
    self->stats.paint_ms_max = std::max(self->stats.paint_ms_max, ms);
    self->paint_start_us = 0;
  }), this);
}

gboolean Window::Impl::onTick(GtkWidget *, GdkFrameClock * clock, gpointer data) {
  auto * self = static_cast<Impl *>(data);
  // Publish outside GTK's snapshot/paint callback: the quality handler may
  // change widget state. This is the preceding frame's work, not the wait.
  self->watchPaint(clock);
  self->refreshCadence(clock);
  if (auto cost = std::exchange(self->completed_cost, std::nullopt))
    self->link.observeRenderingCost(cost->first, cost->second);
  // A tick that nobody asked for (one of the few that linger) runs nothing.
  self->frame_gate.setCadence(self->link.status().cadence);
  gint64 frame_time = gdk_frame_clock_get_frame_time(clock);
  if (GdkFrameTimings * timings = gdk_frame_clock_get_current_timings(clock)) {
    const gint64 predicted = gdk_frame_timings_get_predicted_presentation_time(timings);
    if (predicted > 0) frame_time = predicted;
  }
  const bool wanted = self->frame_gate.take(frame_time);
  self->in_tick = true;
  self->presented_in_tick = false;
  if (wanted) {
    self->stats.ticks++;
    if (self->frame_handler) self->frame_handler(frame_time);
  }
  self->in_tick = false;
  bool keep = wanted || self->frame_gate.dirty() || ++self->idle_ticks <= kLingerTicks;
  if (wanted || self->frame_gate.dirty()) self->idle_ticks = 0;
  self->noteTick(clock, self->presented_in_tick);
  // Only a frame the handler presented is drawn; a tick that found nothing
  // new draws nothing.
  if (self->presented_in_tick) {
    self->frame_gate.presented(frame_time);
    gtk_widget_queue_draw(self->view);
  }
  if (keep) return G_SOURCE_CONTINUE;
  self->tick_id = 0;
  self->frame_rate.pause();
  self->frame_gate.resetPhase();
  return G_SOURCE_REMOVE;
}

void Window::Impl::measure(const WindowOptions & options) {
  PangoFontDescription * desc = pango_font_description_from_string(options.font.c_str());
  PangoContext * context = gtk_widget_create_pango_context(view);
  PangoLayout * layout = pango_layout_new(context);
  pango_layout_set_font_description(layout, desc);
  pango_layout_set_text(layout, "M", -1);
  // A cell is whole pixels and the font's advance is not: the font is sized so that its advance is
  // exactly the cell's, or a glyph as wide as a cell ends inside a pixel, which shows as a seam.
  // (Pango rounds the advances it reports unless told not to.)
  pango_context_set_round_glyph_positions(context, FALSE);
  pango_layout_context_changed(layout);
  int size = 0;
  if (PangoFont * font = pango_context_load_font(context, desc)) {
    PangoFontDescription * real = pango_font_describe_with_absolute_size(font);
    size = pango_font_description_get_size(real);
    pango_font_description_free(real);
    g_object_unref(font);
  }
  PangoRectangle logical;
  pango_layout_get_extents(layout, nullptr, &logical);
  cell_w = std::max(static_cast<int>(std::lround(static_cast<double>(logical.width) / PANGO_SCALE)), 4);
  if (size > 0 && logical.width > 0) {
    pango_font_description_set_absolute_size(desc, static_cast<double>(size) * cell_w * PANGO_SCALE / logical.width);
    pango_layout_set_font_description(layout, desc);
  }
  pango_layout_get_extents(layout, nullptr, &logical);
  font_line_height = logical.height;
  font_ascent = static_cast<double>(pango_layout_get_baseline(layout)) / PANGO_SCALE;
  font_descent = static_cast<double>(logical.height) / PANGO_SCALE - font_ascent;
  // Pango's ascent and descent are each rounded up; the font's own are not.
  if (PangoFont * font = pango_context_load_font(context, desc)) {
    hb_font_extents_t extents;
    if (hb_font_get_h_extents(pango_font_get_hb_font(font), &extents) && extents.ascender > 0) {
      font_ascent = static_cast<double>(extents.ascender) / PANGO_SCALE;
      font_descent = -static_cast<double>(extents.descender) / PANGO_SCALE;
    }
    g_object_unref(font);
  }
  cell_h = std::max(static_cast<int>(std::lround(font_ascent + font_descent)), 8);
  cell_baseline = static_cast<int>(std::lround(font_ascent + (cell_h - font_ascent - font_descent) / 2.0));
  const char * family = pango_font_description_get_family(desc);
  rasterizer = canvasRasterizer(family ? family : "monospace");
  text_context = gtk_widget_create_pango_context(view);
  cell_base = pango_font_description_copy(desc);
  g_object_unref(layout);
  g_object_unref(context);
  pango_font_description_free(desc);

  // The proportional face, sized so that its capitals stand as tall as the
  // cell font's (the faces' line heights differ, so matching those would
  // make one look smaller), and a line of it still fits a cell's height.
  {
    PangoContext * ui = gtk_widget_get_pango_context(view);
    proportional = pango_font_description_copy(pango_context_get_font_description(ui));
    auto capHeight = [](PangoContext * pc, PangoFontDescription * font) {
      PangoLayout * probe = pango_layout_new(pc);
      pango_layout_set_font_description(probe, font);
      pango_layout_set_text(probe, "H", -1);
      PangoRectangle ink;
      pango_layout_get_pixel_extents(probe, &ink, nullptr);
      g_object_unref(probe);
      return std::max(ink.height, 1);
    };
    int target = capHeight(text_context, cell_base);
    double px = cell_h * 0.72;
    for (int i = 0; i < 4; i++) {
      pango_font_description_set_absolute_size(proportional, px * PANGO_SCALE);
      px = std::min(px * target / capHeight(ui, proportional), cell_h * 1.0);
    }
    PangoLayout * probe = pango_layout_new(ui);
    pango_layout_set_text(probe, "Mgjy", -1);
    for (int i = 0; i < 12; i++) {
      pango_font_description_set_absolute_size(proportional, px * PANGO_SCALE);
      pango_layout_set_font_description(probe, proportional);
      int w = 0, h = 0;
      pango_layout_get_pixel_size(probe, &w, &h);
      if (h <= cell_h) break;
      px *= 0.97;
    }
    // Where the face's own baseline lies in a row, so text keeps it whatever fallback font a glyph needs.
    int ref_h = 0;
    pango_layout_get_pixel_size(probe, nullptr, &ref_h);
    double ref_baseline = static_cast<double>(pango_layout_get_baseline(probe)) / PANGO_SCALE;
    proportional_baseline = static_cast<float>(std::max(0.0, (cell_h - ref_h) / 2.0) + ref_baseline);
    g_object_unref(probe);
  }

  // The colours cells without one are drawn in follow the theme's text; the
  // background is dark when that text is light.
  GdkRGBA text;
  gtk_widget_get_color(view, &text);
  auto byte = [](float v) { return static_cast<uint8_t>(std::clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f); };
  Color fg(byte(text.red), byte(text.green), byte(text.blue));
  float luminance = 0.2126f * text.red + 0.7152f * text.green + 0.0722f * text.blue;
  Color bg = luminance > 0.5f ? Color(0x1e, 0x1e, 0x1e) : Color(0xfa, 0xfa, 0xfa);
  display_info.cell_px_height = cell_h;
  display_info.cell_px_width = cell_w;
  display_info.pictures = rasterizer != nullptr;
  display_info.default_fg = fg;
  display_info.default_bg = bg;
  display_info.display_scale = 1.0;
  display_info.hdr_pictures = true;
  display_info.smooth_scroll = true;
  display_info.proportional_text = true;
  display_info.frosted_popups = true;
  display_info.caps_lock_key = true;
  display_info.keymap_profile = KeymapProfile::DESKTOP;
  display_info.escape_as_meta = false;
  display_info.key_release = true;
  display_info.precise_mouse = true;
  display_info.hover = true;
  display_info.drag_drop = true;
  display_info.fullscreen = true;
}

void Window::Impl::allocated(int width, int height) {
  int new_cols = std::max(1, width / cell_w), new_rows = std::max(1, height / cell_h);
  if (new_cols == cols && new_rows == rows) return;
  cols = new_cols;
  rows = new_rows;
  push(BackendEvent::makeResize(rows, cols));
}

namespace {

// What cells and pictures look like, as one number.
class Print {
 public:
  void add(uint64_t v) { value_ = (value_ ^ v) * 1099511628211ull; }
  void add(const std::string & text) {
    for (char c : text) add(static_cast<uint64_t>(static_cast<unsigned char>(c)));
    add(static_cast<uint64_t>(text.size()));
  }
  void add(const std::optional<Color> & c) {
    uint64_t packed = 0;
    if (c) {
      auto rgb = c->toSrgb8();
      packed = uint64_t{ 1 } << 32 | static_cast<uint64_t>(rgb[0]) << 16 | static_cast<uint64_t>(rgb[1]) << 8 | static_cast<uint64_t>(rgb[2]);
    }
    add(packed);
  }
  uint64_t value() const { return value_; }

 private:
  uint64_t value_ = 14695981039346656037ull;
};

// What a cell's background is drawn as: none (see-through or the window's
// own), else a colour. A picture sits on the window's background, or on the glass; the second half
// of a wide character has the colour of the first (a selected row's tint runs under
// the whole glyph).
std::optional<Color> backgroundOf(const CellBuffer::Cell & cell, bool transparent, const Color & window_bg) {
  if (transparent && (CellBuffer::isBlank(cell) || cell.see_through)) return std::nullopt;
  if (cell.image > 0) return window_bg;
  return cell.bg.value_or(window_bg);
}

// Whether a cell has anything to draw as text: a glyph or an underline, and is
// not under a picture or the second half of a wide character.
bool hasText(const CellBuffer::Cell & cell) {
  if (cell.image > 0 || cell.continuation) return false;
  return cell.underline || (!cell.text.empty() && cell.text != " ");
}

// How much larger a glyph with the full zoom (Cell::zoom of 255) is drawn, and the factor for a
// zoom. A transform about the cell's centre on the glyph's cached node, so no node is made again.
constexpr double kZoomMax = 0.25;
double zoomFactor(uint8_t zoom) { return 1.0 + kZoomMax * static_cast<double>(zoom) / 255.0; }
// The piece of cells that zoom as one with the cell at (row, col): from the cell that is not
// joined to the one before it, through the joined cells after it. Its zoom is the first cell's.
struct ZoomRun {
  int first, last;
  uint8_t zoom;
};
ZoomRun zoomRun(const CellBuffer & cells, int row, int col) {
  int first = col, last = col;
  while (first > 0 && cells.at(row, first).zoom_joined) first--;
  while (last + 1 < cells.cols() && cells.at(row, last + 1).zoom_joined) last++;
  uint8_t zoom = cells.at(row, first).zoom > 0 ? cells.at(row, first).zoom : cells.at(row, col).zoom;
  return { first, last, zoom };
}

}  // namespace

// The backgrounds of rows [r0, r1) as colour rectangles, one for each run of
// cells of one colour. In the opaque layer the window's own background is
// already drawn, so cells of that colour need none.
static GskRenderNode * backgroundNode(const CellBuffer & cells, int r0, int r1, bool transparent, const Color & window_bg, int cell_w, int cell_h) {
  GtkSnapshot * s = gtk_snapshot_new();
  auto window_rgb = window_bg.toSrgb8();
  for (int r = r0; r < r1; r++) {
    for (int c = 0; c < cells.cols();) {
      auto color = backgroundOf(cells.at(r, c), transparent, window_bg);
      int end = c + 1;
      if (color) {
        auto rgb = color->toSrgb8();
        while (end < cells.cols()) {
          auto next = backgroundOf(cells.at(r, end), transparent, window_bg);
          if (!next || next->toSrgb8() != rgb) break;
          end++;
        }
        if (transparent || rgb != window_rgb) {
          GdkRGBA rgba = { rgb[0] / 255.0f, rgb[1] / 255.0f, rgb[2] / 255.0f, 1.0f };
          graphene_rect_t rect = GRAPHENE_RECT_INIT(static_cast<float>(c * cell_w), static_cast<float>(r * cell_h), static_cast<float>((end - c) * cell_w),
                                                    static_cast<float>(cell_h));
          gtk_snapshot_append_color(s, &rgba, &rect);
        }
      }
      c = end;
    }
  }
  return gtk_snapshot_free_to_node(s);
}

// A layer's cells as bands of rows, each redone only when what it is made of
// changed: its backgrounds when a cell's colour did, its text when a glyph,
// colour or style did. A picture changing redoes neither.
const Window::Impl::Painted & Window::Impl::paint(size_t slot, const CellBuffer & cells, bool transparent) {
  if (painted.size() <= slot) painted.resize(slot + 1);
  Painted & p = painted[slot];
  size_t count = static_cast<size_t>((cells.rows() + kBandRows - 1) / kBandRows);
  uint64_t shape = static_cast<uint64_t>(cells.rows()) << 32 | static_cast<uint32_t>(cells.cols());
  if (p.bands.size() != count || p.shape != shape) {
    for (Painted::Band & band : p.bands) releaseBand(band);
    p.bands.assign(count, Painted::Band());
    p.shape = shape;
  }
  const Color & window_bg = *display_info.default_bg;
  for (size_t i = 0; i < count; i++) {
    int r0 = static_cast<int>(i) * kBandRows, r1 = std::min(r0 + kBandRows, cells.rows());
    Painted::Band & band = p.bands[i];

    Print bg_print, text_print;
    bg_print.add(static_cast<uint64_t>(r0) << 32 | static_cast<uint32_t>(cells.cols()));
    bg_print.add(transparent);
    text_print.add(static_cast<uint64_t>(r0) << 32 | static_cast<uint32_t>(cells.cols()));
    for (int r = r0; r < r1; r++) {
      for (int c = 0; c < cells.cols(); c++) {
        const CellBuffer::Cell & cell = cells.at(r, c);
        bg_print.add(backgroundOf(cell, transparent, window_bg));
        if (!hasText(cell)) {
          text_print.add(static_cast<uint64_t>(0));
          continue;
        }
        text_print.add(cell.text);
        text_print.add(cell.fg);
        text_print.add(static_cast<uint64_t>(cell.zoom) << 1 | static_cast<uint64_t>(cell.zoom_joined));
        text_print.add(static_cast<uint64_t>(shownWeight(cell.weight)) << 2 | static_cast<uint64_t>(cell.italic) << 1 | static_cast<uint64_t>(cell.underline));
      }
    }

    if (!band.bg_valid || band.bg_print != bg_print.value()) {
      if (band.bg) gsk_render_node_unref(band.bg);
      band.bg = backgroundNode(cells, r0, r1, transparent, window_bg, cell_w, cell_h);
      band.bg_print = bg_print.value();
      band.bg_valid = true;
    }

    if (!band.text_valid || band.text_print != text_print.value()) {
      if (band.text) gsk_render_node_unref(band.text);
      band.text_print = text_print.value();
      band.text_valid = true;
      auto start = Clock::now();
      band.text = textNode(cells, r0, r1);
      double ms = msSince(start);
      stats.raster_ms_total += ms;
      stats.raster_ms_max = std::max(stats.raster_ms_max, ms);
    }
  }
  return p;
}

// One layer of a bloom: `source` is drawn blurred by `radius` pixels, its alpha multiplied by `gain` after the
// blur with `threshold` taken off (the colour is left as it is), and the whole added at `strength`. A thin line's
// light is thin once blurred, which the gain brings back; the threshold keeps a weak glow from making a core at all.
static void glowLayer(GtkSnapshot * snap, const std::function<void()> & source, double radius, double gain, double threshold, double strength) {
  float v[16] = {};
  v[0] = v[5] = v[10] = 1.0f;  // the colour as it is
  v[15] = static_cast<float>(gain);
  graphene_matrix_t matrix;
  graphene_matrix_init_from_float(&matrix, v);
  graphene_vec4_t offset;
  graphene_vec4_init(&offset, 0.0f, 0.0f, 0.0f, -static_cast<float>(threshold));
  gtk_snapshot_push_opacity(snap, strength);
  gtk_snapshot_push_color_matrix(snap, &matrix, &offset);
  gtk_snapshot_push_blur(snap, radius);
  source();
  gtk_snapshot_pop(snap);
  gtk_snapshot_pop(snap);
  gtk_snapshot_pop(snap);
}

int Window::Impl::shownWeight(int weight) {
  if (weight == 400) return weight;
  auto found = shown_weights.find(weight);
  if (found != shown_weights.end()) return found->second;
  int shown = weight;
  PangoFontDescription * font = pango_font_description_copy(cell_base);
  pango_font_description_set_weight(font, static_cast<PangoWeight>(weight));
  if (PangoFont * loaded = pango_context_load_font(text_context, font)) {
    PangoFontDescription * real = pango_font_describe(loaded);
    shown = static_cast<int>(pango_font_description_get_weight(real));
    pango_font_description_free(real);
    g_object_unref(loaded);
  }
  pango_font_description_free(font);
  shown_weights[weight] = shown;
  return shown;
}

PangoFontDescription * Window::Impl::cellFont(int style) {
  auto found = cell_fonts.find(style);
  if (found != cell_fonts.end()) return found->second;
  PangoFontDescription * font = pango_font_description_copy(cell_base);
  pango_font_description_set_weight(font, static_cast<PangoWeight>(style / 2));
  if (style & 1) pango_font_description_set_style(font, PANGO_STYLE_ITALIC);
  cell_fonts[style] = font;
  return font;
}

// `node` with every text in it drawn in `color`, built from the same glyphs without
// shaping; null if there is anything else in it.
static GskRenderNode * recolourText(GskRenderNode * node, const GdkRGBA & color) {
  switch (gsk_render_node_get_node_type(node)) {
    case GSK_TEXT_NODE: {
      guint count = 0;
      const PangoGlyphInfo * infos = gsk_text_node_get_glyphs(node, &count);
      PangoGlyphString * glyphs = pango_glyph_string_new();
      pango_glyph_string_set_size(glyphs, static_cast<gint>(count));
      std::copy(infos, infos + count, glyphs->glyphs);
      GskRenderNode * out = gsk_text_node_new(gsk_text_node_get_font(node), glyphs, &color, gsk_text_node_get_offset(node));
      pango_glyph_string_free(glyphs);
      return out;
    }
    case GSK_TRANSFORM_NODE: {
      GskRenderNode * child = recolourText(gsk_transform_node_get_child(node), color);
      if (!child) return nullptr;
      GskRenderNode * out = gsk_transform_node_new(child, gsk_transform_node_get_transform(node));
      gsk_render_node_unref(child);
      return out;
    }
    case GSK_CLIP_NODE: {
      GskRenderNode * child = recolourText(gsk_clip_node_get_child(node), color);
      if (!child) return nullptr;
      GskRenderNode * out = gsk_clip_node_new(child, gsk_clip_node_get_clip(node));
      gsk_render_node_unref(child);
      return out;
    }
    case GSK_CONTAINER_NODE: {
      std::vector<GskRenderNode *> children;
      bool ok = true;
      for (guint i = 0; i < gsk_container_node_get_n_children(node) && ok; i++) {
        GskRenderNode * child = recolourText(gsk_container_node_get_child(node, i), color);
        if (child) children.push_back(child);
        else ok = false;
      }
      GskRenderNode * out = ok ? gsk_container_node_new(children.data(), static_cast<guint>(children.size())) : nullptr;
      for (GskRenderNode * child : children) gsk_render_node_unref(child);
      return out;
    }
    default:
      return nullptr;
  }
}

// One glyph in a cell's size, at the cell's corner: shaped by Pango, which
// finds a font for a character the cell font lacks; one that comes out wider
// than its cells is shrunk to them. One whose ink is as tall as the font's line is
// drawn to join the rows above and below, but the cell is that line in whole pixels:
// it is cut at the cell's edges, and its first and last rows of pixels, which the ink
// may cover in part, are repeated from just inside. (A scale would blur its sides.)
GskRenderNode * Window::Impl::layoutGlyph(const std::string & text, int style, const GdkRGBA & color) {
  stats.glyphs_shaped++;
  PangoLayout * layout = pango_layout_new(text_context);
  pango_layout_set_font_description(layout, cellFont(style));
  pango_layout_set_text(layout, text.c_str(), -1);
  const bool own_font = usesApplicationFont(text);
  if (own_font) addApplicationFonts(layout, text, cellFont(style));
  PangoRectangle ink, logical;
  pango_layout_get_extents(layout, &ink, &logical);
  const float w = static_cast<float>(logical.width) / PANGO_SCALE, h = static_cast<float>(logical.height) / PANGO_SCALE;
  int wide = std::max(1, utf8::displayWidth(text));
  GtkSnapshot * snap = gtk_snapshot_new();
  const float room = static_cast<float>(wide * cell_w);
  float scale = w > room + 0.05f ? room / w : 1.0f;
  float top = std::max(0.0f, (static_cast<float>(cell_h) - h * scale) / 2.0f);
  const double baseline = static_cast<double>(pango_layout_get_baseline(layout)) / PANGO_SCALE;
  // A line of the cell font itself sits on the cells' baseline; a fallback font's is centred.
  if (logical.height == font_line_height && scale == 1.0f) top = static_cast<float>(cell_baseline - baseline);
  // An application's font too: its line may be far taller than the cells', and its glyphs narrower.
  float left = 0.0f;
  if (own_font) {
    top = static_cast<float>(cell_baseline - baseline * scale);
    left = std::max(0.0f, (room - w * scale) / 2.0f);
  }
  const double above = baseline - static_cast<double>(ink.y) / PANGO_SCALE;
  const double below = static_cast<double>(ink.y + ink.height) / PANGO_SCALE - baseline;
  const bool joins = scale == 1.0f && above >= font_ascent - 0.05 && below >= font_descent - 0.05;
  if (joins) {
    const float h_px = static_cast<float>(cell_h);
    auto part = [&](float x, float y, float width, float height, float dx, float dy) {
      graphene_rect_t box = GRAPHENE_RECT_INIT(x, y, width, height);
      gtk_snapshot_push_clip(snap, &box);
      gtk_snapshot_save(snap);
      graphene_point_t at = GRAPHENE_POINT_INIT(dx, top + dy);
      gtk_snapshot_translate(snap, &at);
      gtk_snapshot_append_layout(snap, layout, &color);
      gtk_snapshot_restore(snap);
      gtk_snapshot_pop(snap);
    };
    part(0.0f, 0.0f, room, h_px, 0.0f, 0.0f);
    part(0.0f, 0.0f, room, 1.0f, 0.0f, -2.0f);
    part(0.0f, h_px - 1.0f, room, 1.0f, 0.0f, 2.0f);
    // The same for the side columns of a glyph as wide as its cells: a rasteriser may leave its edge just short.
    if (ink.x <= 0 && ink.x + ink.width >= wide * cell_w * PANGO_SCALE) {
      part(0.0f, 0.0f, 1.0f, h_px, -2.0f, 0.0f);
      part(room - 1.0f, 0.0f, 1.0f, h_px, 2.0f, 0.0f);
    }
  } else {
    graphene_point_t at = GRAPHENE_POINT_INIT(left, top);
    gtk_snapshot_translate(snap, &at);
    if (scale < 1.0f) gtk_snapshot_scale(snap, scale, scale);
    gtk_snapshot_append_layout(snap, layout, &color);
  }
  GskRenderNode * node = gtk_snapshot_free_to_node(snap);
  g_object_unref(layout);
  return node;
}

GskRenderNode * Window::Impl::glyphNode(const CellBuffer::Cell & cell, const Color & fg) {
  auto rgb = fg.toSrgb8();
  Glyph key{ cell.text, static_cast<uint32_t>(rgb[0]) << 16 | static_cast<uint32_t>(rgb[1]) << 8 | rgb[2],
             shownWeight(cell.weight) * 2 + (cell.italic ? 1 : 0) };
  auto found = glyph_nodes.find(key);
  if (found != glyph_nodes.end()) return found->second;
  if (glyph_nodes.size() > 4096) {
    for (auto & entry : glyph_nodes) {
      if (entry.second) gsk_render_node_unref(entry.second);
    }
    glyph_nodes.clear();
  }
  GdkRGBA color = { rgb[0] / 255.0f, rgb[1] / 255.0f, rgb[2] / 255.0f, 1.0f };
  Shape shape{ cell.text, key.style };
  auto shaped = glyph_shapes.find(shape);
  if (shaped == glyph_shapes.end()) {
    if (glyph_shapes.size() > 1024) {
      for (auto & entry : glyph_shapes) {
        if (entry.second) gsk_render_node_unref(entry.second);
      }
      glyph_shapes.clear();
    }
    GdkRGBA white = { 1.0f, 1.0f, 1.0f, 1.0f };
    shaped = glyph_shapes.emplace(shape, layoutGlyph(cell.text, key.style, white)).first;
  }
  GskRenderNode * node = shaped->second ? recolourText(shaped->second, color) : nullptr;
  if (!node) node = layoutGlyph(cell.text, key.style, color);
  glyph_nodes[key] = node;
  return node;
}

// The glyphs and underlines of rows [r0, r1), a cell at a time so each sits
// on the grid whatever the font's advances are.
GskRenderNode * Window::Impl::textNode(const CellBuffer & cells, int r0, int r1) {
  GtkSnapshot * snap = gtk_snapshot_new();
  const Color & default_fg = *display_info.default_fg;
  bool any = false;
  for (int r = r0; r < r1; r++) {
    for (int c = 0; c < cells.cols(); c++) {
      const CellBuffer::Cell & cell = cells.at(r, c);
      if (!hasText(cell)) continue;
      any = true;
      Color fg = cell.fg.value_or(default_fg);
      gtk_snapshot_save(snap);
      graphene_point_t at = GRAPHENE_POINT_INIT(static_cast<float>(c * cell_w), static_cast<float>((r - r0) * cell_h));
      gtk_snapshot_translate(snap, &at);
      if (!cell.text.empty() && cell.text != " ") {
        if (GskRenderNode * glyph = glyphNode(cell, fg)) {
          if (cell.zoom > 0) {
            // Larger by the zoom, about the centre of the piece it is in (this cell's own coordinates).
            ZoomRun run = zoomRun(cells, r, c);
            graphene_point_t centre = GRAPHENE_POINT_INIT(static_cast<float>(run.first + run.last + 1) * cell_w / 2.0f - static_cast<float>(c * cell_w), static_cast<float>(cell_h) / 2.0f);
            graphene_point_t back = GRAPHENE_POINT_INIT(-centre.x, -centre.y);
            float zoom = static_cast<float>(zoomFactor(run.zoom));
            if (!cell.zoom_joined) stats.zoom_runs++;
            gtk_snapshot_save(snap);
            gtk_snapshot_translate(snap, &centre);
            gtk_snapshot_scale(snap, zoom, zoom);
            gtk_snapshot_translate(snap, &back);
            gtk_snapshot_append_node(snap, glyph);
            gtk_snapshot_restore(snap);
            stats.glyphs_zoomed++;
          } else {
            gtk_snapshot_append_node(snap, glyph);
          }
        }
      }
      if (cell.underline) {
        auto rgb = fg.toSrgb8();
        GdkRGBA color = { rgb[0] / 255.0f, rgb[1] / 255.0f, rgb[2] / 255.0f, 1.0f };
        float thickness = std::max(1.0f, static_cast<float>(cell_h) / 14.0f);
        int wide = cell.text.empty() ? 1 : std::max(1, utf8::displayWidth(cell.text));
        graphene_rect_t line = GRAPHENE_RECT_INIT(0.0f, static_cast<float>(cell_h) - 2.0f * thickness, static_cast<float>(wide * cell_w), thickness);
        gtk_snapshot_append_color(snap, &color, &line);
      }
      gtk_snapshot_restore(snap);
    }
  }
  GskRenderNode * node = gtk_snapshot_free_to_node(snap);
  if (!any && node) {
    gsk_render_node_unref(node);
    return nullptr;
  }
  return node;
}

// The texture of a picture, uploaded when it is new or has changed. A float picture is cut into
// what the display shows of it and the light past white (HdrLayers), once, here: the first is the
// texture, the second the entry's glow.
GdkTexture * Window::Impl::imageTexture(const ImagePlacement & placement) {
  if (!placement.image || placement.image->width <= 0 || placement.image->height <= 0) return nullptr;
  ImageTexture & entry = image_textures[placement.image.get()];
  entry.used = true;
  if (!entry.texture || entry.version != placement.image->version || entry.image != placement.image) {
    entry.release();
    const Image & image = *placement.image;
    StageTimer update(image.optional_feature);
    auto upload = [&](const std::vector<uint32_t> & pixels) {
      GBytes * bytes = g_bytes_new(pixels.data(), pixels.size() * sizeof(uint32_t));
      GdkTexture * texture = gdk_memory_texture_new(image.width, image.height, GDK_MEMORY_R8G8B8A8, bytes, static_cast<gsize>(image.width) * 4);
      g_bytes_unref(bytes);
      return texture;
    };
    if (image.isHdr()) {
      HdrLayers cut = splitHdr(image.hdr, image.width, image.height, image.hdr_scale, image.hdr_peak);
      if (!cut.base.empty()) entry.texture = upload(cut.base);
      entry.opaque = std::all_of(cut.base.begin(), cut.base.end(), [](uint32_t p) { return Image::alpha(p) == 255; });
      if (!cut.glow.empty()) entry.glow = upload(cut.glow);
    } else {
      entry.texture = upload(image.pixels);
    }
    entry.image = placement.image;
    entry.version = image.version;
  }
  return entry.texture;
}

// The rectangles of cells marked by `mark` (an image's or a text run's index +
// 1), by mark: runs along a row, the same run right below one growing it.
namespace {
struct MarkedRun {
  int row, col, rows, cols;
};
// The boxes of the cells marked with each index: a run of one row, and, when `stack`, the same run in the rows
// below joined to it (a picture over a rectangle). Text is never stacked: each row's is its own.
template <typename Mark>
std::map<int, std::vector<MarkedRun>> markedRuns(const CellBuffer & cells, Mark mark, bool stack = true) {
  std::map<int, std::vector<MarkedRun>> runs;
  for (int r = 0; r < cells.rows(); r++) {
    for (int c = 0; c < cells.cols();) {
      int index = mark(cells.at(r, c));
      if (index <= 0) {
        c++;
        continue;
      }
      int end = c + 1;
      while (end < cells.cols() && mark(cells.at(r, end)) == index) end++;
      auto & list = runs[index];
      auto above = stack ? std::find_if(list.begin(), list.end(), [&](const MarkedRun & run) { return run.col == c && run.cols == end - c && run.row + run.rows == r; }) : list.end();
      if (above != list.end()) above->rows++;
      else list.push_back(MarkedRun{ r, c, 1, end - c });
      c = end;
    }
  }
  return runs;
}
}  // namespace

// `node`, whose content lies in `area`, drawn into a texture of that area at the window's scale, by the window's own
// renderer (on the GPU); null before the window is realized.
GdkTexture * Window::Impl::renderTexture(GskRenderNode * node, const graphene_rect_t & area) {
  GtkNative * native = view ? gtk_widget_get_native(view) : nullptr;
  GskRenderer * renderer = native ? gtk_native_get_renderer(native) : nullptr;
  if (!renderer || !node || area.size.width <= 0.0f || area.size.height <= 0.0f) return nullptr;
  const float scale = static_cast<float>(std::max(1, gtk_widget_get_scale_factor(view)));
  GskRenderNode * scaled = scale == 1.0f ? gsk_render_node_ref(node) : gsk_transform_node_new(node, gsk_transform_scale(nullptr, scale, scale));
  graphene_rect_t viewport = GRAPHENE_RECT_INIT(area.origin.x * scale, area.origin.y * scale, std::ceil(area.size.width * scale), std::ceil(area.size.height * scale));
  GdkTexture * texture = gsk_renderer_render_texture(renderer, scaled, &viewport);
  gsk_render_node_unref(scaled);
  return texture;
}

// The area a picture's light texture covers: `reach` past its box on every side, a whole number of pixels each way
// from the box's corner, so the texture is drawn at the size it was rendered and not resampled.
static graphene_rect_t lightArea(float x, float y, float w, float h, float reach) {
  return GRAPHENE_RECT_INIT(x - reach, y - reach, std::ceil(w) + 2.0f * reach, std::ceil(h) + 2.0f * reach);
}

// The bloom of a picture's light past white, made when the picture, its size on the screen (`w` x `h`) or the cell
// height is new: the light in the colour of that light. A halo, the glow blurred wide, and over it a core, blurred
// a little, which thickens what is brightest: a bright line is wider than it is drawn because its glow, added to
// its neighbours, takes them past white too, and the brighter the light, the further out. In both the glow's alpha
// (how much light) is multiplied after the blur - a thin line's light is thin once blurred, and would not show -
// and the colour is left as it is. What is taken off the core's alpha keeps a weak glow from making a core at all.
// The two are blurred once, into one texture: around the picture it is laid as it is, and inside the picture's
// box it is screened onto the picture over black (black adds no light, so over it the light is opaque and
// screening it is the same sum as screening the light with its alpha, which the GL renderers do twice for a layer
// that is not opaque). False when the picture has no light or the bloom cannot be drawn.
bool Window::Impl::bloomTextures(ImageTexture & entry, GdkTexture * texture, float w, float h, GskScalingFilter filter) {
  if (!entry.glow) return false;
  if (entry.bloom_cell_h == cell_h && entry.bloom_w == w && entry.bloom_h == h) return entry.light != nullptr;
  StageTimer update(entry.image ? entry.image->optional_feature : std::nullopt);
  entry.releaseBloom();
  entry.bloom_cell_h = cell_h, entry.bloom_w = w, entry.bloom_h = h;
  stats.blooms++;
  // The picture's own box, from the origin; its light reaches past it by `reach` on every side.
  const graphene_rect_t box = GRAPHENE_RECT_INIT(0.0f, 0.0f, w, h);
  const float reach = static_cast<float>(std::ceil(kPictureHaloRadius * cell_h * 2.5));
  const graphene_rect_t wide = lightArea(0.0f, 0.0f, w, h, reach);
  auto render = [&](const graphene_rect_t & area, const std::function<void(GtkSnapshot *)> & draw) {
    GtkSnapshot * s = gtk_snapshot_new();
    draw(s);
    GskRenderNode * node = gtk_snapshot_free_to_node(s);
    GdkTexture * made = renderTexture(node, area);
    if (node) gsk_render_node_unref(node);
    return made;
  };
  entry.spill_reach = reach;
  entry.light = render(wide, [&](GtkSnapshot * s) {
    auto layer = [&](double radius, double gain, double threshold, double strength) {
      glowLayer(s, [&]() { gtk_snapshot_append_scaled_texture(s, entry.glow, filter, &box); }, radius * cell_h, gain, threshold, strength);
    };
    gtk_snapshot_push_clip(s, &wide);
    layer(kPictureHaloRadius, kPictureHaloGain, 0.0, kPictureHaloStrength);
    layer(kPictureCoreRadius, kPictureCoreGain, kPictureCoreThreshold, kPictureCoreStrength);
    gtk_snapshot_pop(s);
  });
  if (entry.light && entry.opaque) {
    entry.lit = render(box, [&](GtkSnapshot * s) {
      const GdkRGBA black = { 0.0f, 0.0f, 0.0f, 1.0f };
      gtk_snapshot_push_clip(s, &box);
      gtk_snapshot_push_blend(s, GSK_BLEND_MODE_SCREEN);
      gtk_snapshot_append_scaled_texture(s, texture, filter, &box);
      gtk_snapshot_pop(s);  // the picture, the bottom of the blend
      gtk_snapshot_append_color(s, &black, &box);
      gtk_snapshot_append_scaled_texture(s, entry.light, GSK_SCALING_FILTER_LINEAR, &wide);
      gtk_snapshot_pop(s);  // the light, the top
      gtk_snapshot_pop(s);  // the clip
    });
  }
  if (!entry.light || (entry.opaque && !entry.lit)) {
    entry.releaseBloom();
    entry.bloom_cell_h = cell_h;  // tried: not again for this size
    return false;
  }
  return true;
}

// The pictures the cells show, each over the cells marked with it: the whole
// texture at its place, cut to those cells.
void Window::Impl::appendImages(GtkSnapshot * snap, const CellBuffer & cells, const Painted & layer_bands) {
  auto runs = markedRuns(cells, [](const CellBuffer::Cell & cell) { return cell.image; });
  // The light each picture spills past its box, and where: drawn once every picture is, or a picture drawn
  // later (the one below, in a table) would cover the light of the one before it.
  struct Spill {
    GdkTexture * light;
    graphene_rect_t box;  // the picture's, which is left out
    float reach;
  };
  std::vector<Spill> spills;
  for (const auto & [index, list] : runs) {
    if (static_cast<size_t>(index) > images.size()) continue;
    const ImagePlacement & placement = images[static_cast<size_t>(index - 1)];
    GdkTexture * texture = imageTexture(placement);
    if (!texture) continue;
    GdkTexture * glow = image_textures[placement.image.get()].glow;
    const Image & image = *placement.image;
    // A picture stretched over cells shows its middle, the edge there only to
    // scale with.
    float x = static_cast<float>(placement.col * cell_w), y = static_cast<float>(placement.row * cell_h);
    float w = static_cast<float>(image.width), h = static_cast<float>(image.height);
    GskScalingFilter filter = GSK_SCALING_FILTER_NEAREST;
    if (image.stretched()) {
      float inner_w = static_cast<float>(std::max(1, image.width - 2 * image.pad)), inner_h = static_cast<float>(std::max(1, image.height - 2 * image.pad));
      float sx = static_cast<float>(image.cols * cell_w) / inner_w, sy = static_cast<float>(image.rows * cell_h) / inner_h;
      x -= static_cast<float>(image.pad) * sx;
      y -= static_cast<float>(image.pad) * sy;
      w *= sx;
      h *= sy;
      filter = GSK_SCALING_FILTER_LINEAR;
    }
    graphene_rect_t bounds = GRAPHENE_RECT_INIT(x, y, w, h);
    auto cutTo = [&](const MarkedRun & run) {
      return GRAPHENE_RECT_INIT(static_cast<float>(run.col * cell_w), static_cast<float>(run.row * cell_h),
                                static_cast<float>(run.cols * cell_w), static_cast<float>(run.rows * cell_h));
    };
    if (!glow) {
      for (const MarkedRun & run : list) {
        graphene_rect_t clip = cutTo(run);
        gtk_snapshot_push_clip(snap, &clip);
        gtk_snapshot_append_scaled_texture(snap, texture, filter, &bounds);
        gtk_snapshot_pop(snap);
      }
      continue;
    }
    // The picture with its light past white spread around it (bloomTextures()). The light is blurred once per
    // version of the picture, not every frame: a table shows dozens of traces, and the blurs, blends and masks
    // of each, done again for every frame, were most of a frame's work on the GPU.
    ImageTexture & entry = image_textures[placement.image.get()];
    if (!bloomTextures(entry, texture, w, h, filter)) {
      for (const MarkedRun & run : list) {
        graphene_rect_t clip = cutTo(run);
        gtk_snapshot_push_clip(snap, &clip);
        gtk_snapshot_append_scaled_texture(snap, texture, filter, &bounds);
        gtk_snapshot_pop(snap);
      }
      continue;
    }
    if (entry.lit) {
      for (const MarkedRun & run : list) {
        graphene_rect_t clip = cutTo(run);
        gtk_snapshot_push_clip(snap, &clip);
        gtk_snapshot_append_scaled_texture(snap, entry.lit, filter, &bounds);
        gtk_snapshot_pop(snap);
      }
    } else {
      // The bottom of the blend is drawn on its own, so it holds the backgrounds under the picture too: a
      // picture with transparent pixels would otherwise leave the light to be laid over the cells, not added.
      // Only under the picture's own cells: the backgrounds of the cells around it would cover the pictures
      // drawn before this one. The light is over black, so outside the cells, where the bottom is empty, it
      // must not be drawn at all.
      gtk_snapshot_push_blend(snap, GSK_BLEND_MODE_SCREEN);
      for (const MarkedRun & run : list) {
        graphene_rect_t under = cutTo(run);
        gtk_snapshot_push_clip(snap, &under);
        for (const Painted::Band & band : layer_bands.bands) {
          if (band.bg) gtk_snapshot_append_node(snap, band.bg);
        }
        gtk_snapshot_append_scaled_texture(snap, texture, filter, &bounds);
        gtk_snapshot_pop(snap);
      }
      gtk_snapshot_pop(snap);  // the picture, the bottom of the blend
      // Over black, and only within the picture's box: past it the light is the spill's.
      const float reach = entry.spill_reach;
      const graphene_rect_t wide = lightArea(x, y, w, h, reach);
      const GdkRGBA black = { 0.0f, 0.0f, 0.0f, 1.0f };
      for (const MarkedRun & run : list) {
        graphene_rect_t cells_of_run = cutTo(run), clip;
        if (!graphene_rect_intersection(&cells_of_run, &bounds, &clip)) continue;
        gtk_snapshot_push_clip(snap, &clip);
        gtk_snapshot_append_color(snap, &black, &clip);
        gtk_snapshot_append_scaled_texture(snap, entry.light, GSK_SCALING_FILTER_LINEAR, &wide);
        gtk_snapshot_pop(snap);
      }
      gtk_snapshot_pop(snap);  // the light, the top of the blend
    }
    spills.push_back({entry.light, bounds, entry.spill_reach});
  }
  // The light that spills past each picture is laid over what is around it, its neighbours too (drawn before it,
  // so there is nothing under it to screen onto).
  // Its light texture, cut to the four strips around its box.
  for (const Spill & spill : spills) {
    const float x = spill.box.origin.x, y = spill.box.origin.y, w = spill.box.size.width, h = spill.box.size.height, reach = spill.reach;
    const graphene_rect_t wide = lightArea(x, y, w, h, reach);
    const graphene_rect_t strips[] = {
        GRAPHENE_RECT_INIT(x - reach, y - reach, w + 2.0f * reach, reach), GRAPHENE_RECT_INIT(x - reach, y + h, w + 2.0f * reach, reach),
        GRAPHENE_RECT_INIT(x - reach, y, reach, h), GRAPHENE_RECT_INIT(x + w, y, reach, h)};
    for (const graphene_rect_t & strip : strips) {
      gtk_snapshot_push_clip(snap, &strip);
      gtk_snapshot_append_scaled_texture(snap, spill.light, GSK_SCALING_FILTER_LINEAR, &wide);
      gtk_snapshot_pop(snap);
    }
  }
}

template <typename Map>
static void forgetRunsOf(Map & nodes) {
  for (auto & entry : nodes)
    if (entry.second) gsk_render_node_unref(entry.second);
  nodes.clear();
}

// The text the display lays out, each run over the cells marked with it: set
// in the proportional face, centred in the rows, cut to the box (with an
// ellipsis when asked, by the layout itself).
void Window::Impl::appendTextRuns(GtkSnapshot * snap, const CellBuffer & cells) {
  if (text_runs.empty() || !proportional) return;
  auto runs = markedRuns(cells, [](const CellBuffer::Cell & cell) { return cell.text_run; }, false);
  for (const auto & [index, list] : runs) {
    if (static_cast<size_t>(index) > text_runs.size()) continue;
    const TextRun & run = text_runs[static_cast<size_t>(index - 1)];
    for (const MarkedRun & box : list) {
      const bool placed = run.box_cols > 0;
      GskRenderNode * node = runNode(run, placed ? 1 : box.rows, placed ? run.box_cols : box.cols);
      if (!node) continue;
      graphene_rect_t visible = GRAPHENE_RECT_INIT(static_cast<float>(box.col * cell_w), static_cast<float>(box.row * cell_h),
                                                  static_cast<float>(box.cols * cell_w), static_cast<float>(box.rows * cell_h));
      gtk_snapshot_push_clip(snap, &visible);
      graphene_point_t at = GRAPHENE_POINT_INIT(static_cast<float>((placed ? run.box_col : box.col) * cell_w), static_cast<float>((placed ? run.box_row : box.row) * cell_h));
      gtk_snapshot_save(snap);
      gtk_snapshot_translate(snap, &at);
      gtk_snapshot_append_node(snap, node);
      gtk_snapshot_restore(snap);
      gtk_snapshot_pop(snap);
    }
  }
}

// The run laid out in its box, clipped to it, with the box's corner as the origin.
GskRenderNode * Window::Impl::runNode(const TextRun & run, int box_rows, int box_cols) {
  const float w = static_cast<float>(box_cols * cell_w), h = static_cast<float>(box_rows * cell_h);
  const auto rgb = run.fg.value_or(*display_info.default_fg).toSrgb8();
  RunKey key{run.text, static_cast<uint32_t>(rgb[0]) << 16 | static_cast<uint32_t>(rgb[1]) << 8 | rgb[2], 0, run.weight, static_cast<int>(w), static_cast<int>(h),
             run.emphasis, run.italic, run.underline, run.overflow == TextOverflow::ELLIPSIS, run.emphasis_fg.has_value(), box_rows == 1,
             static_cast<int>(run.align), {}, run.emphasis_bold, run.italic_ranges};
  for (const Color & c : run.emphasis_colors) {
    const auto e = c.toSrgb8();
    key.emphasis_colors.push_back(static_cast<uint32_t>(e[0]) << 16 | static_cast<uint32_t>(e[1]) << 8 | e[2]);
  }
  if (run.emphasis_fg) {
    const auto e = run.emphasis_fg->toSrgb8();
    key.emphasis_color = static_cast<uint32_t>(e[0]) << 16 | static_cast<uint32_t>(e[1]) << 8 | e[2];
  }
  if (auto found = run_nodes.find(key); found != run_nodes.end()) return found->second;
  if (auto old = run_nodes_old.find(key); old != run_nodes_old.end()) {
    GskRenderNode * node = old->second;  // asked for again: it moves to this generation
    run_nodes_old.erase(old);
    run_nodes.emplace(std::move(key), node);
    return node;
  }
  stats.text_runs_laid_out++;
  GdkRGBA color = { rgb[0] / 255.0f, rgb[1] / 255.0f, rgb[2] / 255.0f, 1.0f };
  PangoFontDescription * font = pango_font_description_copy(proportional);
  pango_font_description_set_weight(font, static_cast<PangoWeight>(run.weight));
  if (run.italic) pango_font_description_set_style(font, PANGO_STYLE_ITALIC);
  PangoLayout * layout = gtk_widget_create_pango_layout(view, run.text.c_str());
  pango_layout_set_font_description(layout, font);
  pango_font_description_free(font);
  pango_layout_set_single_paragraph_mode(layout, TRUE);
  if (run.underline || !run.emphasis.empty() || !run.italic_ranges.empty() || usesApplicationFont(run.text)) {
    PangoAttrList * attrs = pango_attr_list_new();
    addApplicationFonts(attrs, run.text, emOf(proportional));
    if (run.underline) pango_attr_list_insert(attrs, pango_attr_underline_new(PANGO_UNDERLINE_SINGLE));
    // The emphasised parts, by byte, bold and in their colour.
    auto mark = [&](PangoAttribute * attribute, int from, int to) {
      attribute->start_index = static_cast<guint>(from);
      attribute->end_index = static_cast<guint>(to);
      pango_attr_list_insert(attrs, attribute);
    };
    for (size_t r = 0; r < run.emphasis.size(); r++) {
      const auto [from, to] = run.emphasis[r];
      if (run.emphasis_bold) mark(pango_attr_weight_new(PANGO_WEIGHT_BOLD), from, to);
      if (run.emphasis_fg) {
        auto e = (r < run.emphasis_colors.size() ? run.emphasis_colors[r] : *run.emphasis_fg).toSrgb8();
        mark(pango_attr_foreground_new(static_cast<guint16>(e[0] * 257), static_cast<guint16>(e[1] * 257), static_cast<guint16>(e[2] * 257)), from, to);
      }
    }
    for (const auto & [from, to] : run.italic_ranges) mark(pango_attr_style_new(PANGO_STYLE_ITALIC), from, to);
    pango_layout_set_attributes(layout, attrs);
    pango_attr_list_unref(attrs);
  }
  int text_w = 0, text_h = 0;
  pango_layout_get_pixel_size(layout, &text_w, &text_h);
  const TextRoom room = textRoom(w, text_w, run.align, textMargin(display_info.display_scale));
  if (run.overflow == TextOverflow::ELLIPSIS && text_w > room.width) {
    pango_layout_set_width(layout, static_cast<int>(room.width) * PANGO_SCALE);
    pango_layout_set_ellipsize(layout, PANGO_ELLIPSIZE_END);
    pango_layout_get_pixel_size(layout, &text_w, &text_h);
  }
  // Shorter text sits in its box as asked; longer is cut where its room ends.
  graphene_rect_t clip = GRAPHENE_RECT_INIT(static_cast<float>(room.left), 0.0f, static_cast<float>(room.width), h);
  float slack = std::max(0.0f, static_cast<float>(room.width) - static_cast<float>(text_w));
  float dx = static_cast<float>(room.left) + (run.align == TextAlign::RIGHT ? slack : run.align == TextAlign::CENTER ? slack / 2.0f : 0.0f);
  // The baseline stays where the face puts it; a fallback font's taller line must not move it.
  float baseline = static_cast<float>(pango_layout_get_baseline(layout)) / PANGO_SCALE;
  float row_top = box_rows == 1 ? proportional_baseline - baseline : std::max(0.0f, (h - static_cast<float>(text_h)) / 2.0f);
  graphene_point_t at = GRAPHENE_POINT_INIT(dx, row_top);
  GtkSnapshot * snap = gtk_snapshot_new();
  gtk_snapshot_push_clip(snap, &clip);
  gtk_snapshot_translate(snap, &at);
  gtk_snapshot_append_layout(snap, layout, &color);
  gtk_snapshot_pop(snap);
  GskRenderNode * node = gtk_snapshot_free_to_node(snap);
  g_object_unref(layout);
  if (run_nodes.size() >= kRunNodesPerGeneration) {
    forgetRunsOf(run_nodes_old);
    run_nodes_old.swap(run_nodes);
  }
  run_nodes.emplace(std::move(key), node);
  return node;
}

void Window::Impl::forgetRuns() {
  forgetRunsOf(run_nodes);
  forgetRunsOf(run_nodes_old);
}

void Window::Impl::appendPainted(GtkSnapshot * snap, const Painted & p, const CellBuffer * cells, int row, int col) {
  bool shifted = row != 0 || col != 0;
  if (shifted) {
    graphene_point_t at = GRAPHENE_POINT_INIT(static_cast<float>(col * cell_w), static_cast<float>(row * cell_h));
    gtk_snapshot_save(snap);
    gtk_snapshot_translate(snap, &at);
  }
  for (const Painted::Band & band : p.bands) {
    if (band.bg) gtk_snapshot_append_node(snap, band.bg);
  }
  if (cells) appendImages(snap, *cells, p);
  for (size_t i = 0; i < p.bands.size(); i++) {
    const Painted::Band & band = p.bands[i];
    if (!band.text) continue;
    graphene_point_t top = GRAPHENE_POINT_INIT(0.0f, static_cast<float>(static_cast<int>(i) * kBandRows * cell_h));
    gtk_snapshot_save(snap);
    gtk_snapshot_translate(snap, &top);
    gtk_snapshot_append_node(snap, band.text);
    gtk_snapshot_restore(snap);
  }
  if (cells) appendTextRuns(snap, *cells);
  if (shifted) gtk_snapshot_restore(snap);
}

// A layer's cells as one node, for what draws them more than once in a frame; null when
// they show nothing.
GskRenderNode * Window::Impl::paintedNode(const Painted & p, const CellBuffer & cells) {
  GtkSnapshot * s = gtk_snapshot_new();
  appendPainted(s, p, &cells);
  return gtk_snapshot_free_to_node(s);
}

// A soft shadow around every plane above the base that nothing blurs, the
// higher the softer and the further down: drawn over the frame, outside the
// plane, and under every plane higher than it, which is drawn again over it.
// `top` is the frame's own cells as a node (paintedNode()), so drawing an area
// again is that node under a clip and never a walk over the cells: a screen of
// cards has many areas.
void Window::Impl::appendShadows(GtkSnapshot * snap, GskRenderNode * top, GskRenderNode * below, const std::vector<GskRenderNode *> & stacks) {
  const Color & bg = *display_info.default_bg;
  bool dark = bg.luminance() < 0.21f;
  stats.shadows = 0;
  // Two shadows, as many design systems draw them: a key light from the upper
  // left, offset down by half the height (and right by a little less, so the
  // corner below right is shaded too) and blurred by all of it, and a faint
  // ambient one all around. Height is in cell widths.
  GdkRGBA key = { 0, 0, 0, dark ? 0.65f : 0.18f };
  GdkRGBA ambient = { 0, 0, 0, dark ? 0.4f : 0.12f };
  GdkRGBA highlight = { 1, 1, 1, dark ? 0.14f : 0.55f };
  GdkRGBA edge = { 0, 0, 0, dark ? 0.3f : 0.1f };
  auto rectOf = [&](const ElevatedArea & a) {
    return GRAPHENE_RECT_INIT(static_cast<float>((a.col - a.shift_col) * cell_w), static_cast<float>((a.row - a.shift_row) * cell_h), static_cast<float>(a.cols * cell_w),
                              static_cast<float>(a.rows * cell_h));
  };
  // The part of it in view: what casts the shadow, and all that is drawn of the area itself.
  auto visibleOf = [&](const ElevatedArea & a) {
    const auto v = visibleOutline(a);
    return GRAPHENE_RECT_INIT(static_cast<float>(v[1] * cell_w), static_cast<float>(v[0] * cell_h), static_cast<float>(v[3] * cell_w),
                              static_cast<float>(v[2] * cell_h));
  };
  // An area's corner radius in pixels: its logical one by the display's scale,
  // at most half the shorter side.
  auto radiusOf = [&](const ElevatedArea & a) {
    float limit = 0.5f * static_cast<float>(std::min(a.cols * cell_w, a.rows * cell_h));
    return std::clamp(static_cast<float>(a.radius * display_info.display_scale), 0.0f, limit);
  };
  // Only a backdrop at or above an area's layer, over some of its cells, covers it (areaCovered()).
  auto shown = [&](const ElevatedArea & a) { return !areaCovered(layers, a); };
  // Its shadow, border and edges lie at its rim: only a backdrop that reaches the rim covers them.
  auto edgeShown = [&](const ElevatedArea & a) { return !areaEdgeCovered(layers, a); };
  // An area's cells again: from the frame, or, when they were composed into a
  // layer below it, from the stack so far with the frame over it.
  auto redraw = [&](const ElevatedArea & a) {
    // The stack under it first even for cells of the frame when they are text over glass: with no background to
    // cover what they are drawn over, drawn twice they are bold.
    if (below && (a.layer < layers.size() || a.see_through)) gtk_snapshot_append_node(snap, below);
    if (top) gtk_snapshot_append_node(snap, top);
  };
  // What shows in the corners a radius cuts away: what lay under them (the
  // stack below, or the cell's colour) with the area's shadow over it. Drawn
  // after the cells of every area of its height, which cover the corners.
  auto fillCorners = [&](const ElevatedArea & a, const GskRoundedRect & outline, float dx, float dy, float blur, float ambient_blur) {
    float r = radiusOf(a);
    if (r <= 0.0f) return;
    graphene_rect_t rect = rectOf(a);
    for (int k = 0; k < 4; k++) {
      graphene_rect_t ear = GRAPHENE_RECT_INIT(k % 2 ? rect.origin.x + rect.size.width - r : rect.origin.x,
                                               k / 2 ? rect.origin.y + rect.size.height - r : rect.origin.y, r, r);
      const auto & under = a.corner_bg[static_cast<size_t>(k)];
      gtk_snapshot_push_clip(snap, &ear);
      // Without an opaque cell under it, the stack as it was before the area's
      // own cells were composed (never the final one, which holds them).
      if (a.layer > 0 && a.layer <= stacks.size()) {
        gtk_snapshot_append_node(snap, stacks[a.layer - 1]);
      } else {
        const Color & c = under ? *under : bg;
        auto rgb = c.toSrgb8();
        GdkRGBA fill = { rgb[0] / 255.0f, rgb[1] / 255.0f, rgb[2] / 255.0f, 1.0f };
        gtk_snapshot_append_color(snap, &fill, &ear);
      }
      if (a.shadow) {
        gtk_snapshot_append_outset_shadow(snap, &outline, &ambient, 0, 0, 0, ambient_blur);
        gtk_snapshot_append_outset_shadow(snap, &outline, &key, dx, dy, 0, blur);
      }
      gtk_snapshot_pop(snap);
    }
  };
  // The lifted bands of scrolled planes, which are drawn in the layers below.
  struct LiftedBand {
    graphene_rect_t rect;
    float elevation;
  };
  std::vector<LiftedBand> bands;
  for (const BackdropLayer & layer : layers) {
    if (!below || !layer.scroll || !layer.scroll->band || layer.scroll->band->lift <= 0.0f) continue;
    const ScrollContent & content = *layer.scroll;
    const Band & band = *content.band;
    graphene_rect_t plane = GRAPHENE_RECT_INIT(static_cast<float>(content.col * cell_w), static_cast<float>(content.row * cell_h),
                                               static_cast<float>(content.cols * cell_w), static_cast<float>(content.rows * cell_h));
    graphene_rect_t strip = GRAPHENE_RECT_INIT(static_cast<float>((content.col + band.col) * cell_w), static_cast<float>((content.row + band.row) * cell_h),
                                               static_cast<float>(band.cols * cell_w), static_cast<float>(band.rows * cell_h));
    LiftedBand lifted{ {}, content.elevation + band.lift };
    if (graphene_rect_intersection(&plane, &strip, &lifted.rect)) bands.push_back(lifted);
  }
  // Height by height, lowest first: each one's shadows, then everything as
  // high or higher drawn again over them, so a shadow falls only on what is
  // lower (neighbours of one height included).
  size_t i = 0;
  while (i < elevations.size()) {
    float e = elevations[i].elevation;
    size_t level_end = i;
    while (level_end < elevations.size() && elevations[level_end].elevation == e) level_end++;
    float px = e * static_cast<float>(cell_w);
    float dx = 0.3f * px, dy = 0.5f * px, blur = px, ambient_blur = std::max(2.0f, 0.25f * px);
    graphene_rect_t reach = GRAPHENE_RECT_INIT(0, 0, 0, 0);
    bool any = false;
    for (size_t k = i; k < level_end; k++) {
      if (!elevations[k].shadow) continue;
      graphene_rect_t rect = visibleOf(elevations[k]);
      GskRoundedRect outline;
      gsk_rounded_rect_init_from_rect(&outline, &rect, radiusOf(elevations[k]));
      // The shadow falls beyond the rectangle, so glass near it covers part of it even where it overlaps the area not at all.
      const int reach_rows = static_cast<int>(std::ceil((2 * blur + dy) / cell_h)) + 1, reach_cols = static_cast<int>(std::ceil((2 * blur + dx) / cell_w)) + 1;
      if (edgeShown(elevations[k]) && !areaReachCovered(layers, elevations[k], reach_rows, reach_cols)) {
        gtk_snapshot_append_outset_shadow(snap, &outline, &ambient, 0, 0, 0, ambient_blur);
        gtk_snapshot_append_outset_shadow(snap, &outline, &key, dx, dy, 0, blur);
      } else {
        // A backdrop over the area (a menu crossing its rim): the shadow goes only where no glass lies over it.
        const ElevatedArea & ar = elevations[k];
        const int mr = static_cast<int>(std::ceil((2 * blur + dy) / cell_h)) + 1, mc = static_cast<int>(std::ceil((2 * blur + dx) / cell_w)) + 1;
        // Only the screen's own cells count: a shadow beyond the window shows nothing.
        const int r0 = std::max(0, ar.row - mr), c0 = std::max(0, ar.col - mc);
        const int r1 = std::min(frame.rows(), ar.row + ar.rows + mr), c1 = std::min(frame.cols(), ar.col + ar.cols + mc);
        const auto pieces = areaUncoveredPieces(layers, ar, { r0, c0, std::max(0, r1 - r0), std::max(0, c1 - c0) });
        if (pieces.empty()) continue;
        for (const std::array<int, 4> & piece : pieces) {
          graphene_rect_t part = GRAPHENE_RECT_INIT(static_cast<float>(piece[1] * cell_w), static_cast<float>(piece[0] * cell_h),
                                                    static_cast<float>(piece[3] * cell_w), static_cast<float>(piece[2] * cell_h));
          gtk_snapshot_push_clip(snap, &part);
          gtk_snapshot_append_outset_shadow(snap, &outline, &ambient, 0, 0, 0, ambient_blur);
          gtk_snapshot_append_outset_shadow(snap, &outline, &key, dx, dy, 0, blur);
          gtk_snapshot_pop(snap);
        }
      }
      stats.shadows++;
      graphene_rect_t r = GRAPHENE_RECT_INIT(rect.origin.x - 2 * blur, rect.origin.y - 2 * ambient_blur, rect.size.width + 4 * blur + dx,
                                             rect.size.height + 2 * ambient_blur + dy + 2 * blur);
      if (any) graphene_rect_union(&reach, &r, &reach);
      else reach = r;
      any = true;
    }
    if (any) {
      // A lifted band again, with what lies below and above it.
      for (const LiftedBand & band : bands) {
        graphene_rect_t meet;
        if (band.elevation < e || !graphene_rect_intersection(&band.rect, &reach, &meet)) continue;
        gtk_snapshot_push_clip(snap, &band.rect);
        gtk_snapshot_append_node(snap, below);
        if (top) gtk_snapshot_append_node(snap, top);
        gtk_snapshot_pop(snap);
      }
      for (size_t j = i; j < elevations.size(); j++) {
        if (!shown(elevations[j]) || elevations[j].scrim) continue;
        graphene_rect_t above = visibleOf(elevations[j]), meet;
        if (!graphene_rect_intersection(&above, &reach, &meet)) continue;
        GskRoundedRect shape;
        gsk_rounded_rect_init_from_rect(&shape, &above, radiusOf(elevations[j]));
        gtk_snapshot_push_rounded_clip(snap, &shape);
        redraw(elevations[j]);
        gtk_snapshot_pop(snap);
      }
      for (size_t k = i; k < level_end; k++) {
        if (!edgeShown(elevations[k]) || !elevations[k].shadow || radiusOf(elevations[k]) <= 0.0f) continue;
        graphene_rect_t rect = rectOf(elevations[k]);
        GskRoundedRect outline;
        gsk_rounded_rect_init_from_rect(&outline, &rect, radiusOf(elevations[k]));
        fillCorners(elevations[k], outline, dx, dy, blur, ambient_blur);
        // The ears are squares; the area's own rounded body goes back over them.
        gtk_snapshot_push_rounded_clip(snap, &outline);
        redraw(elevations[k]);
        gtk_snapshot_pop(snap);
      }
      // A light top edge and a darker bottom one, so pieces side by side
      // or stacked read apart; a border that thins to nothing at the sides
      // follows a rounded corner. Neither a scrim (a backdrop over the screen)
      // nor an area with a border of its own has one: the border is its edge.
      for (size_t k = i; k < level_end; k++) {
        if (!edgeShown(elevations[k]) || !elevations[k].shadow || elevations[k].scrim || elevations[k].border_px > 0) continue;
        graphene_rect_t rect = rectOf(elevations[k]);
        GskRoundedRect outline;
        gsk_rounded_rect_init_from_rect(&outline, &rect, radiusOf(elevations[k]));
        float widths[4] = { 1, 0, 1, 0 };
        GdkRGBA colors[4] = { highlight, highlight, edge, edge };
        // The outline's own edges, not ones along the line where the view cuts it.
        const graphene_rect_t seen = visibleOf(elevations[k]);
        if (elevations[k].scroll_clip) gtk_snapshot_push_clip(snap, &seen);
        gtk_snapshot_append_border(snap, &outline, widths, colors);
        if (elevations[k].scroll_clip) gtk_snapshot_pop(snap);
      }
    }
    // A rounded area that casts no shadow (a bordered chart box) still has its corners cut: what lay under them shows, the body is clipped.
    for (size_t k = i; k < level_end; k++) {
      if (!edgeShown(elevations[k]) || elevations[k].shadow || elevations[k].scrim || radiusOf(elevations[k]) <= 0.0f) continue;
      graphene_rect_t rect = rectOf(elevations[k]);
      GskRoundedRect outline;
      gsk_rounded_rect_init_from_rect(&outline, &rect, radiusOf(elevations[k]));
      fillCorners(elevations[k], outline, dx, dy, blur, ambient_blur);
      gtk_snapshot_push_rounded_clip(snap, &outline);
      redraw(elevations[k]);
      gtk_snapshot_pop(snap);
    }
    i = level_end;
  }
  // Sunk areas (Plane::setInsetShadow()): a shadow inside the rim, from above, under the borders.
  for (const ElevatedArea & a : elevations) {
    if (!a.inset_shadow) continue;
    graphene_rect_t rect = rectOf(a);
    GskRoundedRect outline;
    gsk_rounded_rect_init_from_rect(&outline, &rect, radiusOf(a));
    const float scale = static_cast<float>(display_info.display_scale);
    const GdkRGBA shade = { 0.0f, 0.0f, 0.0f, 0.65f };
    for (const std::array<int, 4> & piece : areaUncoveredPieces(layers, a)) {
      graphene_rect_t part = GRAPHENE_RECT_INIT(static_cast<float>(piece[1] * cell_w), static_cast<float>(piece[0] * cell_h),
                                                static_cast<float>(piece[3] * cell_w), static_cast<float>(piece[2] * cell_h));
      gtk_snapshot_push_clip(snap, &part);
      gtk_snapshot_append_inset_shadow(snap, &outline, &shade, 0, 3.0f * scale, 0, 5.0f * scale);
      // Drawn again over the shadow: what is painted over the area, and its cells that stand above it (a cursor).
      auto again = [&](const graphene_rect_t & over) {
        gtk_snapshot_push_clip(snap, &over);
        redraw(a);
        gtk_snapshot_pop(snap);
      };
      for (const std::array<int, 4> & cover : a.covers) {
        again(GRAPHENE_RECT_INIT(static_cast<float>(cover[1] * cell_w), static_cast<float>(cover[0] * cell_h),
                                 static_cast<float>(cover[3] * cell_w), static_cast<float>(cover[2] * cell_h)));
      }
      for (const ElevatedArea & lifted : elevations) {
        if (lifted.shadow || lifted.inset_shadow || lifted.border_px > 0 || lifted.elevation <= a.elevation) continue;
        if (lifted.row < a.row || lifted.col < a.col || lifted.row + lifted.rows > a.row + a.rows || lifted.col + lifted.cols > a.col + a.cols) continue;
        again(visibleOf(lifted));
      }
      gtk_snapshot_pop(snap);
    }
  }
  // The planes' borders, inside each area's rectangle and rounded like it. They are drawn over what is
  // composed, so one a covered area has (under a backdrop) is left out with it.
  for (const ElevatedArea & a : elevations) {
    if (a.border_px <= 0 || a.border_alpha <= 0.0f) continue;
    graphene_rect_t rect = rectOf(a);
    GskRoundedRect outline;
    gsk_rounded_rect_init_from_rect(&outline, &rect, radiusOf(a));
    float width = std::max(1.0f, std::round(static_cast<float>(a.border_px * display_info.display_scale)));
    auto rgb = a.border_color.toSrgb8();
    GdkRGBA color = { rgb[0] / 255.0f, rgb[1] / 255.0f, rgb[2] / 255.0f, a.border_alpha };
    float widths[4] = { width, width, width, width };
    GdkRGBA colors[4] = { color, color, color, color };
    // Where a backdrop lies over the area (a menu opened over the dialog) the border is left out, under the
    // glass, and kept on the rest of the rim.
    for (const std::array<int, 4> & piece : areaUncoveredPieces(layers, a)) {
      graphene_rect_t part = GRAPHENE_RECT_INIT(static_cast<float>(piece[1] * cell_w), static_cast<float>(piece[0] * cell_h),
                                                static_cast<float>(piece[3] * cell_w), static_cast<float>(piece[2] * cell_h));
      gtk_snapshot_push_clip(snap, &part);
      gtk_snapshot_append_border(snap, &outline, widths, colors);
      // What a plane painted after this one shows over it goes back over the border.
      for (const std::array<int, 4> & cover : a.covers) {
        graphene_rect_t over = GRAPHENE_RECT_INIT(static_cast<float>(cover[1] * cell_w), static_cast<float>(cover[0] * cell_h),
                                                  static_cast<float>(cover[3] * cell_w), static_cast<float>(cover[2] * cell_h));
        gtk_snapshot_push_clip(snap, &over);
        redraw(a);
        gtk_snapshot_pop(snap);
      }
      gtk_snapshot_pop(snap);
    }
  }
}

void Window::Impl::snapshot(GtkSnapshot * snap) {
  auto start = Clock::now();
  FeatureStageCapture stages;
  int width = gtk_widget_get_width(view), height = gtk_widget_get_height(view);
  auto channel = [](const Color & c, float alpha = 1.0f) {
    auto rgb = c.toSrgb8();
    return GdkRGBA{ rgb[0] / 255.0f, rgb[1] / 255.0f, rgb[2] / 255.0f, alpha };
  };
  // A band's border, inside its rectangle.
  auto appendBandBorder = [&](GtkSnapshot * target, const Band & band, const ScrollContent & content, double w, double h) {
    if (band.border_px <= 0) return;
    GdkRGBA edge = channel(band.border_color, band.border_alpha);
    double bx = (content.col + band.col) * w, by = (content.row + band.row) * h;
    BandBorderShape shape = bandBorder(band, bx, by, (content.col + band.border_skip_col) * w, w, h);
    for (const BandBorderRect & r : shape.rects) {
      graphene_rect_t rect = GRAPHENE_RECT_INIT(static_cast<float>(r.x), static_cast<float>(r.y), static_cast<float>(r.w), static_cast<float>(r.h));
      gtk_snapshot_append_color(target, &edge, &rect);
    }
    // A round corner is the band's rounded outline cut to the square the arc
    // fills, so the pieces never overlap (a part-transparent border stays even).
    graphene_rect_t whole = GRAPHENE_RECT_INIT(static_cast<float>(bx), static_cast<float>(by), static_cast<float>(band.cols * w), static_cast<float>(band.rows * h));
    float widths[4] = { static_cast<float>(shape.thickness), static_cast<float>(shape.thickness), static_cast<float>(shape.thickness), static_cast<float>(shape.thickness) };
    GdkRGBA colors[4] = { edge, edge, edge, edge };
    for (const BandBorderCorner & corner : shape.corners) {
      graphene_size_t none = GRAPHENE_SIZE_INIT(0, 0), arc = GRAPHENE_SIZE_INIT(static_cast<float>(corner.size), static_cast<float>(corner.size));
      GskRoundedRect outline;
      gsk_rounded_rect_init(&outline, &whole, corner.which == BandCorner::TOP_LEFT ? &arc : &none, corner.which == BandCorner::TOP_RIGHT ? &arc : &none,
                            corner.which == BandCorner::BOTTOM_RIGHT ? &arc : &none, corner.which == BandCorner::BOTTOM_LEFT ? &arc : &none);
      graphene_rect_t square = GRAPHENE_RECT_INIT(static_cast<float>(corner.x), static_cast<float>(corner.y), static_cast<float>(corner.size), static_cast<float>(corner.size));
      gtk_snapshot_push_clip(target, &square);
      gtk_snapshot_append_border(target, &outline, widths, colors);
      gtk_snapshot_pop(target);
    }
  };
  Color fg = *display_info.default_fg, bg = *display_info.default_bg;

  graphene_rect_t all = GRAPHENE_RECT_INIT(0, 0, static_cast<float>(width), static_cast<float>(height));
  GdkRGBA background = channel(bg);
  size_t scrolls = 0;
  if (frame.rows() > 0 && frame.cols() > 0 && rasterizer) {
    if (layers.empty()) {
      gtk_snapshot_append_color(snap, &background, &all);
      GskRenderNode * top = paintedNode(paint(0, frame, false), frame);
      if (top) gtk_snapshot_append_node(snap, top);
      appendShadows(snap, top, nullptr, {});
      if (top) gsk_render_node_unref(top);
    } else {
      // Each backdrop blurs and dims everything below it, on the GPU: what
      // is composed so far is a node, drawn as it is and again, blurred,
      // inside the backdrop's cells.
      GskRenderNode * below = nullptr;
      std::vector<GskRenderNode *> stacks;
      // The slots paint() will be asked for are all there before any is held, so none moves.
      if (painted.size() < 2 * layers.size() + 2) painted.resize(2 * layers.size() + 2);
      if (stack_cache.size() < layers.size()) stack_cache.resize(layers.size());
      // A print of what a layer's cells show, pictures and runs of text included.
      std::vector<uint64_t> run_prints(text_runs.size());
      for (size_t k = 0; k < text_runs.size(); k++) {
        const TextRun & run = text_runs[k];
        Print p;
        p.add(run.text);
        p.add(static_cast<uint64_t>(static_cast<uint32_t>(run.box_row)));
        p.add(static_cast<uint64_t>(static_cast<uint32_t>(run.box_col)));
        p.add(static_cast<uint64_t>(run.box_cols));
        p.add(run.fg);
        p.add(static_cast<uint64_t>(run.weight) << 2 | static_cast<uint64_t>(run.italic) << 1 | static_cast<uint64_t>(run.underline));
        p.add(static_cast<uint64_t>(run.font) << 16 | static_cast<uint64_t>(run.overflow) << 8 | static_cast<uint64_t>(run.align));
        for (const auto & [from, to] : run.emphasis) p.add(static_cast<uint64_t>(from) << 32 | static_cast<uint32_t>(to));
        p.add(run.emphasis_fg);
        for (const Color & c : run.emphasis_colors) p.add(std::optional<Color>(c));
        p.add(static_cast<uint64_t>(run.emphasis_bold));
        // Counted, so these ranges are never read as emphasised ones.
        p.add(static_cast<uint64_t>(run.italic_ranges.size()));
        for (const auto & [from, to] : run.italic_ranges) p.add(static_cast<uint64_t>(from) << 32 | static_cast<uint32_t>(to));
        run_prints[k] = p.value();
      }
      auto cellsPrint = [&](Print & out, const Painted & pr, const CellBuffer & cells) {
        out.add(pr.shape);
        for (const Painted::Band & b : pr.bands) {
          out.add(b.bg_print);
          out.add(b.text_print);
        }
        for (int r = 0; r < cells.rows(); r++) {
          for (int c = 0; c < cells.cols(); c++) {
            const CellBuffer::Cell & cell = cells.at(r, c);
            if (cell.image > 0 && static_cast<size_t>(cell.image) <= images.size()) {
              const ImagePlacement & place = images[static_cast<size_t>(cell.image - 1)];
              out.add(static_cast<uint64_t>(r) << 32 | static_cast<uint32_t>(c));
              out.add(place.key);
              out.add(static_cast<uint64_t>(reinterpret_cast<uintptr_t>(place.image.get())));
            }
            if (cell.text_run > 0 && static_cast<size_t>(cell.text_run) <= run_prints.size()) {
              out.add(static_cast<uint64_t>(r) << 32 | static_cast<uint32_t>(c));
              out.add(run_prints[static_cast<size_t>(cell.text_run - 1)]);
            }
          }
        }
      };
      auto bits = [](double v) { return std::bit_cast<uint64_t>(v); };
      Print seed;
      seed.add(static_cast<uint64_t>(width) << 32 | static_cast<uint32_t>(height));
      seed.add(static_cast<uint64_t>(cell_w) << 32 | static_cast<uint32_t>(cell_h));
      seed.add(bits(display_info.display_scale));
      seed.add(display_info.default_bg);
      seed.add(display_info.default_fg);
      uint64_t chain = seed.value();
      // Only the layers up to the last backdrop can have their stack kept.
      size_t last_backdrop = 0;
      bool any_backdrop = false;
      for (size_t i = 0; i < layers.size(); i++) {
        if (!layers[i].backdrop.active()) continue;
        last_backdrop = i;
        any_backdrop = true;
      }
      bool has_frozen_stack = false;
      for (size_t i = 0; i < layers.size(); i++) {
        const BackdropLayer & layer = layers[i];
        StackCache & kept = stack_cache[i];
        graphene_rect_t region = GRAPHENE_RECT_INIT(static_cast<float>(layer.col * cell_w), static_cast<float>(layer.row * cell_h),
                                                    static_cast<float>(layer.cols * cell_w), static_cast<float>(layer.rows * cell_h));
        graphene_rect_t visible_region;
        // Pure dimming is cheap and stays live. Cadence alone never freezes an effect.
        const bool freeze = link.status().quality_level != QualityLevel::FULL && layer.backdrop.blur > 0 &&
                            layer.source_node && layer.source_scene && graphene_rect_intersection(&region, &all, &visible_region);
        // A live stack above a frozen region cannot be identified solely by
        // today's cells. Do not retain it across frames or quality changes.
        has_frozen_stack = has_frozen_stack || freeze;
        if (has_frozen_stack || !layer.backdrop.active()) kept.releaseLive();
        if (freeze) {
          const FrozenBackdropKey key{layer.source_scene, layer.source_node, width, height, cell_w, cell_h,
                                      gtk_widget_get_scale_factor(view), display_info.display_scale, fg, bg,
                                      layer.row, layer.col, layer.rows, layer.cols, layer.backdrop};
          if (kept.frozen_key != key) {
            kept.releaseFrozen();
            kept.frozen_key = key;
          }
        } else {
          kept.releaseFrozen();
        }
        const Painted & layer_painted = paint(i, layer.cells, i > 0);
        const Painted * scroll_painted = layer.scroll ? &paint(layers.size() + 1 + scrolls++, layer.scroll->cells, true) : nullptr;
        const bool keepable = !has_frozen_stack && any_backdrop && i <= last_backdrop;
        Print stack_print;
        if (keepable) {
          stack_print.add(chain);
          cellsPrint(stack_print, layer_painted, layer.cells);
          stack_print.add(static_cast<uint64_t>(layer.row) << 32 | static_cast<uint32_t>(layer.col));
          stack_print.add(static_cast<uint64_t>(layer.rows) << 32 | static_cast<uint32_t>(layer.cols));
          stack_print.add(static_cast<uint64_t>(layer.backdrop.blur) << 32 | std::bit_cast<uint32_t>(layer.backdrop.dim));
          stack_print.add(layer.backdrop.tint);
          if (scroll_painted) {
            const ScrollContent & content = *layer.scroll;
            cellsPrint(stack_print, *scroll_painted, content.cells);
            stack_print.add(static_cast<uint64_t>(content.row) << 32 | static_cast<uint32_t>(content.col));
            stack_print.add(static_cast<uint64_t>(content.rows) << 32 | static_cast<uint32_t>(content.cols));
            stack_print.add(bits(content.shift_rows));
            stack_print.add(bits(content.shift_cols));
            stack_print.add(static_cast<uint64_t>(content.blend) << 32 | std::bit_cast<uint32_t>(content.blend_alpha));
            if (content.band) {
              const Band & band = *content.band;
              stack_print.add(bits(band.row));
              stack_print.add(bits(band.col));
              stack_print.add(bits(band.rows));
              stack_print.add(bits(band.cols));
              stack_print.add(std::optional<Color>(band.color));
              stack_print.add(static_cast<uint64_t>(band.blend) << 32 | std::bit_cast<uint32_t>(band.alpha));
              stack_print.add(bits(band.border_px));
              stack_print.add(std::optional<Color>(band.border_color));
            }
          }
        }
        chain = stack_print.value();
        // A layer over a good part of the screen (a dialog's scrim) is the costly one to blur.
        const bool big = static_cast<long>(layer.rows) * layer.cols * 4 >= static_cast<long>(frame.rows()) * frame.cols();
        if (layer.backdrop.active() && kept.texture && kept.key == chain) {
          // The same as the last frames: the stack up to here, blurred, as it was drawn.
          stats.stack_hits++;
          below = gsk_texture_node_new(kept.texture, &all);
          stacks.push_back(below);
          continue;
        }
        GtkSnapshot * s = gtk_snapshot_new();
        if (below) gtk_snapshot_append_node(s, below);
        else gtk_snapshot_append_color(s, &background, &all);
        appendPainted(s, layer_painted, &layer.cells);
        if (layer.scroll) {
          // A plane scrolled by part of a cell: its own texture, kept while
          // its cells are unchanged, moved by the fraction and cut to the
          // plane. A scroll costs a translation, not a rasterization.
          const ScrollContent & content = *layer.scroll;
          graphene_rect_t shown = GRAPHENE_RECT_INIT(static_cast<float>(content.col * cell_w), static_cast<float>(content.row * cell_h),
                                                     static_cast<float>(content.cols * cell_w), static_cast<float>(content.rows * cell_h));
          graphene_point_t shift = GRAPHENE_POINT_INIT(static_cast<float>(-content.shift_cols * cell_w), static_cast<float>(-content.shift_rows * cell_h));
          if (content.blended()) {
            // A plane laid over what is below with a blend: that as a node, the
            // plane's texture blended with a copy of it inside the plane.
            GskRenderNode * under = gtk_snapshot_free_to_node(s);
            s = gtk_snapshot_new();
            gtk_snapshot_append_node(s, under);
            gtk_snapshot_push_clip(s, &shown);
            gtk_snapshot_push_blend(s, gskBlendMode(content.blend));
            gtk_snapshot_append_node(s, under);
            gtk_snapshot_pop(s);
            gtk_snapshot_push_opacity(s, content.blend_alpha);
            gtk_snapshot_save(s);
            gtk_snapshot_translate(s, &shift);
            appendPainted(s, *scroll_painted, &content.cells, content.row, content.col);
            gtk_snapshot_restore(s);
            gtk_snapshot_pop(s);
            gtk_snapshot_pop(s);
            gtk_snapshot_pop(s);
            gsk_render_node_unref(under);
          } else {
          gtk_snapshot_push_clip(s, &shown);
          gtk_snapshot_save(s);
          gtk_snapshot_translate(s, &shift);
          appendPainted(s, *scroll_painted, &content.cells, content.row, content.col);
          gtk_snapshot_restore(s);
          if (content.band && content.band->blend == BlendMode::NORMAL) {
            const Band & band = *content.band;
            GdkRGBA tint = channel(band.color, band.alpha);
            graphene_rect_t strip = GRAPHENE_RECT_INIT(static_cast<float>((content.col + band.col) * cell_w), static_cast<float>((content.row + band.row) * cell_h),
                                                       static_cast<float>(band.cols * cell_w), static_cast<float>(band.rows * cell_h));
            gtk_snapshot_append_color(s, &tint, &strip);
            appendBandBorder(s, band, content, cell_w, cell_h);
          }
          gtk_snapshot_pop(s);
          if (content.band && content.band->blend != BlendMode::NORMAL) {
            // A blended band needs what is below it as a node: the strip is drawn
            // blended with a copy of that, inside its own rectangle.
            const Band & band = *content.band;
            GdkRGBA tint = channel(band.color, band.alpha);
            graphene_rect_t strip = GRAPHENE_RECT_INIT(static_cast<float>((content.col + band.col) * cell_w), static_cast<float>((content.row + band.row) * cell_h),
                                                       static_cast<float>(band.cols * cell_w), static_cast<float>(band.rows * cell_h));
            GskRenderNode * under = gtk_snapshot_free_to_node(s);
            s = gtk_snapshot_new();
            gtk_snapshot_append_node(s, under);
            // The blend is drawn at full strength and cross-faded with what is
            // below by the band's alpha: a blend node with a part-transparent
            // top darkens instead of mixing.
            tint.alpha = 1.0f;
            gtk_snapshot_push_clip(s, &shown);
            gtk_snapshot_push_clip(s, &strip);
            gtk_snapshot_push_cross_fade(s, static_cast<double>(band.alpha));
            gtk_snapshot_append_node(s, under);
            gtk_snapshot_pop(s);
            gtk_snapshot_push_blend(s, gskBlendMode(band.blend));
            gtk_snapshot_append_node(s, under);
            gtk_snapshot_pop(s);
            gtk_snapshot_append_color(s, &tint, &strip);
            gtk_snapshot_pop(s);
            gtk_snapshot_pop(s);
            appendBandBorder(s, band, content, cell_w, cell_h);
            gtk_snapshot_pop(s);
            gtk_snapshot_pop(s);
            gsk_render_node_unref(under);
          }
          }
        }
        GskRenderNode * composed = gtk_snapshot_free_to_node(s);

        // Only live refresh work is optional; the first frozen blur is required.
        StageTimer backdrop_stage(Stage::OPTIONAL_BACKDROP, !freeze && layer.backdrop.blur > 0);
        s = gtk_snapshot_new();
        gtk_snapshot_append_node(s, composed);
        if (freeze && kept.frozen) {
          gtk_snapshot_append_texture(s, kept.frozen, &visible_region);
          stats.frozen_backdrop_hits++;
        } else if (layer.backdrop.blur > 0) {
          // A Gaussian whose spread grows with the backdrop's blur, as two
          // passes of half a row per step would (a blur node's radius is
          // twice its spread).
          double half_row = std::min(layer.backdrop.blur, Backdrop::kMaxBlur) * cell_h / 2.0;
          double radius = 2.0 * std::sqrt(2.0 * half_row * (half_row + 1.0) / 3.0);
          // Past the screen's edge the picture is mirrored, so the edge blurs
          // with its own colours: nothing there would darken or lighten it
          // toward a vignette.
          float margin = static_cast<float>(3.0 * radius);
          float fw = static_cast<float>(width), fh = static_cast<float>(height);
          gtk_snapshot_push_clip(s, &region);
          gtk_snapshot_push_blur(s, radius);
          gtk_snapshot_append_node(s, composed);
          for (int iy = -1; iy <= 1; iy++) {
            for (int ix = -1; ix <= 1; ix++) {
              if (ix == 0 && iy == 0) continue;
              // The strip outside the screen on that side, and the mirror
              // about the edge it borders.
              float x0 = ix < 0 ? -margin : ix > 0 ? fw : 0, x1 = ix < 0 ? 0 : ix > 0 ? fw + margin : fw;
              float y0 = iy < 0 ? -margin : iy > 0 ? fh : 0, y1 = iy < 0 ? 0 : iy > 0 ? fh + margin : fh;
              graphene_rect_t strip = GRAPHENE_RECT_INIT(x0, y0, x1 - x0, y1 - y0);
              gtk_snapshot_save(s);
              gtk_snapshot_push_clip(s, &strip);
              graphene_point_t about = GRAPHENE_POINT_INIT(ix > 0 ? 2 * fw : 0.0f, iy > 0 ? 2 * fh : 0.0f);
              gtk_snapshot_translate(s, &about);
              gtk_snapshot_scale(s, ix != 0 ? -1.0f : 1.0f, iy != 0 ? -1.0f : 1.0f);
              gtk_snapshot_append_node(s, composed);
              gtk_snapshot_pop(s);
              gtk_snapshot_restore(s);
            }
          }
          gtk_snapshot_pop(s);
          gtk_snapshot_pop(s);
        }
        if (!(freeze && kept.frozen) && layer.backdrop.dim > 0.0f) {
          GdkRGBA tint = channel(layer.backdrop.tint.value_or(bg), layer.backdrop.dim);
          gtk_snapshot_append_color(s, &tint, &region);
        }
        below = gtk_snapshot_free_to_node(s);
        if (freeze) {
          if (!kept.frozen) {
            if (GdkTexture * texture = renderTexture(below, visible_region)) {
              kept.frozen = texture;
              stats.frozen_backdrops_kept++;
              // Display the cached region immediately, avoiding a second blur
              // pass. Content outside the region continues to use the live stack.
              GtkSnapshot * cached = gtk_snapshot_new();
              gtk_snapshot_append_node(cached, composed);
              gtk_snapshot_append_texture(cached, texture, &visible_region);
              gsk_render_node_unref(below);
              below = gtk_snapshot_free_to_node(cached);
            }
          }
        } else if (layer.backdrop.active() && !has_frozen_stack) {
          // The same stack twice running is made into a texture, which later frames draw as it is; a big layer is made
          // one at its first frame.
          if (kept.key != chain) {
            kept.release();
            kept.key = chain;
            kept.same = 1;
          } else if (!kept.texture) {
            kept.same++;
          }
          if (!kept.texture && (kept.same >= 2 || big)) {
            if (GdkTexture * texture = renderTexture(below, all)) {
              kept.texture = texture;
              stats.stacks_kept++;
              GskRenderNode * kept_node = gsk_texture_node_new(texture, &all);
              gsk_render_node_unref(below);
              below = kept_node;
            }
          }
        }
        gsk_render_node_unref(composed);
        stacks.push_back(below);
      }
      gtk_snapshot_append_node(snap, below);
      GskRenderNode * top = paintedNode(paint(layers.size(), frame, true), frame);
      if (top) gtk_snapshot_append_node(snap, top);
      appendShadows(snap, top, below, stacks);
      if (top) gsk_render_node_unref(top);
      for (GskRenderNode * node : stacks) gsk_render_node_unref(node);
    }
    // Layers that are gone leave their textures.
    for (size_t i = layers.size(); i < stack_cache.size(); i++) stack_cache[i].release();
    stack_cache.resize(layers.size());
    size_t used = layers.size() + 1 + scrolls;
    for (size_t i = used; i < painted.size(); i++) release(painted[i]);
    painted.resize(used);
    // Pictures nothing shows any more give up their textures.
    for (auto it = image_textures.begin(); it != image_textures.end();) {
      if (it->second.used) {
        it->second.used = false;
        ++it;
        continue;
      }
      it->second.release();
      it = image_textures.erase(it);
    }
  }
  if (native_selection && selection.has) {
    // Over whatever the cells show, in the text's own colour so it reads on a light theme and a dark one.
    GdkRGBA tint = channel(fg, 0.28f);
    forEachSelectedRow([&](int row, int from, int to) {
      graphene_rect_t box = GRAPHENE_RECT_INIT(static_cast<float>(from * cell_w), static_cast<float>(row * cell_h), static_cast<float>((to - from + 1) * cell_w),
                                               static_cast<float>(cell_h));
      gtk_snapshot_append_color(snap, &tint, &box);
    });
  }
  if (cursor.visible) {
    graphene_rect_t bar = GRAPHENE_RECT_INIT(static_cast<float>(cursor.x * cell_w), static_cast<float>(cursor.y * cell_h), 2.0f, static_cast<float>(cell_h));
    GdkRGBA ink = channel(fg);
    gtk_snapshot_append_color(snap, &ink, &bar);
  }
  double ms = msSince(start);
  stats.frames++;
  stats.draw_ms_total += ms;
  stats.draw_ms_max = std::max(stats.draw_ms_max, ms);
  if (auto prep = std::exchange(queued_preparation, std::nullopt); prep && stages.valid()) {
    prep->ui_ms += ms;
    for (size_t i = 0; i < stages.costs().size(); ++i)
      if (auto cost = stages.costs()[i]) prep->optional_ui_ms[i] = prep->optional_ui_ms[i].value_or(0) + *cost;
    completed_cost = std::pair{Clock::now(), *prep};
  }
}

Window::Impl::Selection Window::Impl::beginSelection(int row, int col) const {
  Selection s;
  s.has = s.dragging = true;
  s.from_row = s.to_row = row;
  s.from_col = s.to_col = col;
  s.min_row = s.min_col = 0;
  s.max_row = std::max(0, rows - 1);
  s.max_col = std::max(0, cols - 1);
  // The highest plane that casts a shadow over the cell it began on. A dialog that asks for the selection is one,
  // and all of the screen behind it is disabled: a press anywhere else selects nothing.
  const ElevatedArea * top = nullptr;
  for (const ElevatedArea & area : elevations) {
    if (area.scrim || !area.shadow || row < area.row || row >= area.row + area.rows || col < area.col || col >= area.col + area.cols) continue;
    if (!top || area.elevation >= top->elevation) top = &area;
  }
  if (!top) return Selection{};
  s.min_row = std::max(s.min_row, top->row);
  s.min_col = std::max(s.min_col, top->col);
  s.max_row = std::min(s.max_row, top->row + top->rows - 1);
  s.max_col = std::min(s.max_col, top->col + top->cols - 1);
  return s;
}

void Window::Impl::forEachSelectedRow(const std::function<void(int, int, int)> & fn) const {
  if (!selection.has) return;
  int r0 = selection.from_row, c0 = selection.from_col, r1 = selection.to_row, c1 = selection.to_col;
  if (std::tie(r1, c1) < std::tie(r0, c0)) {
    std::swap(r0, r1);
    std::swap(c0, c1);
  }
  for (int row = r0; row <= r1; row++) fn(row, row == r0 ? c0 : selection.min_col, row == r1 ? c1 : selection.max_col);
}

void Window::Impl::clearSelection() {
  if (!selection.has && !selection.dragging) return;
  selection = Selection{};
  gtk_widget_queue_draw(view);
}

// Where the text shown at a cell is kept: the frame's own cells, then (lower) the planes that are drawn apart from it,
// whose cells are what the window shows by the nearest whole cell while they are shifted by part of one. What lies
// under a backdrop is the blurred screen behind a dialog, which has nothing to select.
Window::Impl::Spot Window::Impl::spotAt(int row, int col) const {
  auto live = [](const CellBuffer::Cell & cell) { return cell.text_run || cell.text != " "; };
  auto inside = [](const CellBuffer & cells, int r, int c) { return r >= 0 && c >= 0 && r < cells.rows() && c < cells.cols(); };
  if (inside(frame, row, col) && live(frame.at(row, col))) return {&frame, row, col};
  size_t first = 0;
  for (size_t i = layers.size(); i-- > 0;) {
    if (layers[i].backdrop.active()) {
      first = i + 1;
      break;
    }
  }
  for (size_t i = layers.size(); i-- > first;) {
    const BackdropLayer & layer = layers[i];
    if (layer.scroll) {
      const ScrollContent & s = *layer.scroll;
      if (row >= s.row && row < s.row + s.rows && col >= s.col && col < s.col + s.cols) {
        int r = static_cast<int>(std::floor(row - s.row + 0.5 + s.shift_rows)), c = static_cast<int>(std::floor(col - s.col + 0.5 + s.shift_cols));
        if (inside(s.cells, r, c) && live(s.cells.at(r, c))) return {&s.cells, r, c};
      }
    }
    if (inside(layer.cells, row, col) && live(layer.cells.at(row, col))) return {&layer.cells, row, col};
  }
  return {};
}

// The part of a laid-out run that lies over cells `from` to `to` (counted from the run's first cell, both ends
// included), by where the display puts each character.
std::string Window::Impl::runPiece(const TextRun & run, int box_cols, int from, int to) const {
  if (from <= 0 && to >= box_cols - 1) return run.text;
  if (!proportional) return run.text;
  PangoFontDescription * font = pango_font_description_copy(proportional);
  pango_font_description_set_weight(font, static_cast<PangoWeight>(run.weight));
  if (run.italic) pango_font_description_set_style(font, PANGO_STYLE_ITALIC);
  PangoLayout * layout = gtk_widget_create_pango_layout(view, run.text.c_str());
  pango_layout_set_font_description(layout, font);
  pango_layout_set_single_paragraph_mode(layout, TRUE);
  addApplicationFonts(layout, run.text, proportional);
  int text_w = 0, text_h = 0;
  pango_layout_get_pixel_size(layout, &text_w, &text_h);
  const TextRoom room = textRoom(static_cast<double>(box_cols) * cell_w, text_w, run.align, textMargin(display_info.display_scale));
  const double slack = std::max(0.0, room.width - text_w);
  const double dx = room.left + (run.align == TextAlign::RIGHT ? slack : run.align == TextAlign::CENTER ? slack / 2.0 : 0.0);
  auto indexAt = [&](double x) {
    int index = 0, trailing = 0;
    pango_layout_xy_to_index(layout, static_cast<int>((x - dx) * PANGO_SCALE), 0, &index, &trailing);
    // The nearer edge of the character: past its middle is after it.
    if (trailing > 0) index = static_cast<int>(g_utf8_offset_to_pointer(run.text.c_str() + index, trailing) - run.text.c_str());
    return std::clamp(index, 0, static_cast<int>(run.text.size()));
  };
  const int start = indexAt(static_cast<double>(from) * cell_w), end = indexAt(static_cast<double>(to + 1) * cell_w);
  g_object_unref(layout);
  pango_font_description_free(font);
  return end > start ? run.text.substr(static_cast<size_t>(start), static_cast<size_t>(end - start)) : std::string();
}

// The text of one screen row from column `from` to `to`, both included, without the blanks at its end.
std::string Window::Impl::rowText(int row, int from, int to) const {
  std::string out;
  for (int col = from; col <= to;) {
    Spot spot = spotAt(row, col);
    if (!spot.cells) {
      out += ' ';
      col++;
      continue;
    }
    const CellBuffer::Cell & cell = spot.cells->at(spot.row, spot.col);
    if (cell.text_run && static_cast<size_t>(cell.text_run) <= text_runs.size()) {
      auto same = [&](int c) { return spot.cells->at(spot.row, c).text_run == cell.text_run; };
      int start = spot.col, end = spot.col;
      while (start > 0 && same(start - 1)) start--;
      while (end + 1 < spot.cells->cols() && same(end + 1)) end++;
      const int last = std::min(end, spot.col + (to - col));
      const TextRun & run = text_runs[static_cast<size_t>(cell.text_run - 1)];
      const int origin = run.box_cols > 0 ? run.box_col : start;
      out += runPiece(run, run.box_cols > 0 ? run.box_cols : end - start + 1, spot.col - origin, last - origin);
      col += last - spot.col + 1;
      continue;
    }
    if (!cell.continuation) out += cell.text;
    col++;
  }
  while (!out.empty() && out.back() == ' ') out.pop_back();
  return out;
}

std::string Window::Impl::selectedText() const {
  if (!selection.has) return {};
  std::string out;
  bool first = true;
  forEachSelectedRow([&](int row, int from, int to) {
    if (!first) out += '\n';
    first = false;
    out += rowText(row, from, to);
  });
  return out;
}

void Window::Impl::pasteClipboard(bool shortcut) {
  GdkClipboard * clipboard = gtk_widget_get_clipboard(view);
  struct Request {
    Impl * self;
    bool shortcut;
  };
  gdk_clipboard_read_text_async(
      clipboard, nullptr,
      [](GObject * source, GAsyncResult * result, gpointer data) {
        std::unique_ptr<Request> request(static_cast<Request *>(data));
        char * text = gdk_clipboard_read_text_finish(GDK_CLIPBOARD(source), result, nullptr);
        // An empty clipboard still counts for the shortcut: the program's paste command decides what to do.
        BackendEvent event = BackendEvent::makePaste(text ? text : "");
        event.from_shortcut = request->shortcut;
        if (text || request->shortcut) request->self->push(std::move(event));
        g_free(text);
      },
      new Request{this, shortcut});
}

bool Window::Impl::keyEvent(GtkEventController * controller, guint keyval, GdkModifierType state, bool pressed, guint keycode) {
  unsigned mods = modsFrom(state);
  if (!pressed && consumed_keys.erase(keycode)) return true;
  bool dead = keyval >= GDK_KEY_dead_grave && keyval <= GDK_KEY_dead_greek;
  if (pressed && im_context && (dead || composing)) {
    // The input method takes it: a dead key starts a sequence and the next key ends it, with the
    // character as the commit.
    GdkEvent * event = gtk_event_controller_get_current_event(controller);
    if (event && gtk_im_context_filter_key(im_context, TRUE, gdk_event_get_surface(event), gdk_event_get_device(event), gdk_event_get_time(event), keycode,
                                           state, static_cast<int>(gdk_key_event_get_layout(event)))) {
      consumed_keys.insert(keycode);
      return true;
    }
  }
  if (pressed && ((keyval == GDK_KEY_Insert && (mods & kModShift)) || ((keyval == GDK_KEY_V || keyval == GDK_KEY_v) && (mods & kModCtrl) && !(mods & kModAlt)))) {
    pasteClipboard(true);
    return true;
  }
  if (pressed && native_selection && selection.has && (keyval == GDK_KEY_c || keyval == GDK_KEY_C) && (mods & kModCtrl) && !(mods & (kModAlt | kModMeta))) {
    const std::string text = selectedText();
    if (!text.empty()) gdk_clipboard_set_text(gtk_widget_get_clipboard(view), text.c_str());
    return true;
  }
  // These may scroll what shows under a selection.
  if (pressed && native_selection && (keyval == GDK_KEY_Up || keyval == GDK_KEY_Down || keyval == GDK_KEY_Page_Up || keyval == GDK_KEY_Page_Down ||
                                      keyval == GDK_KEY_Home || keyval == GDK_KEY_End)) {
    clearSelection();
  }
  // A latched Caps Lock changes the text a letter types but not which key it is: Shift alone does that, as
  // key bindings and note entry expect. The true-case id is what a text field is fed.
  if (GdkEvent * event = gtk_event_controller_get_current_event(controller)) {
    if (GdkDevice * device = gdk_event_get_device(event)) keyval = keypadForNumLock(keyval, gdk_device_get_num_lock_state(device));
  }
  const int typed = (state & GDK_LOCK_MASK) && keyval != GDK_KEY_Caps_Lock ? static_cast<int>(keyval) : 0;
  if (typed && gdk_keyval_is_upper(keyval) != gdk_keyval_is_lower(keyval)) keyval = (state & GDK_SHIFT_MASK) ? gdk_keyval_to_upper(keyval) : gdk_keyval_to_lower(keyval);
  int key = keyFor(keyval, mods);
  if (key == 0) return false;
  if (isShiftKey(key)) mods = pressed ? mods | kModShift : mods & ~kModShift; // GDK's state is the one before the event
  Input::Kind kind;
  if (pressed) kind = held_keys.insert(keycode).second ? Input::Kind::PRESS : Input::Kind::REPEAT;
  else {
    held_keys.erase(keycode);
    kind = Input::Kind::RELEASE;
  }
  Input input = keyInput(key, mods, kind);
  if (typed && typed < 0x80 && std::isalpha(typed) && !(mods & kModCtrl)) {
    // The letter as GDK typed it (Caps Lock included); the key is the one pressed, shifted or not.
    input = Input(std::tolower(typed), -1, -1, mods & kModAlt, mods & kModShift, false, mods & (kModMeta | kModSuper), kind, typed);
  }
  // With Shift held a key that makes another character (Shift+2 is '"' on a Finnish layout) also carries the symbol
  // its keycode makes without Shift, in the layout the event was made in, so a program can tell the key whatever the layout.
  if ((mods & kModShift) && !(mods & (kModCtrl | kModAlt | kModMeta | kModSuper))) {
    GdkEvent * event = gtk_event_controller_get_current_event(controller);
    guint plain = 0;
    const int layout = event ? static_cast<int>(gdk_key_event_get_layout(event)) : 0;
    if (gdk_display_translate_key(gtk_widget_get_display(view), keycode, static_cast<GdkModifierType>(state & ~(GDK_SHIFT_MASK | GDK_LOCK_MASK)), layout, &plain, nullptr, nullptr, nullptr)) {
      const guint32 base = gdk_keyval_to_unicode(plain);
      if (base >= 0x20 && base < 0x7F && static_cast<int>(base) != key) input.withBaseId(static_cast<int>(base));
    }
  }
  push(BackendEvent::makeInput(input));
  return true;
}

// The text the input method made of a dead key and the keys after it: each character as a key
// pressed and released.
void Window::Impl::commitText(const char * text) {
  for (const char * p = text; *p; p = g_utf8_next_char(p)) {
    int key = static_cast<int>(g_utf8_get_char(p));
    if (key <= 0) continue;
    push(BackendEvent::makeInput(keyInput(key, 0, Input::Kind::PRESS)));
    push(BackendEvent::makeInput(keyInput(key, 0, Input::Kind::RELEASE)));
  }
}

void Window::Impl::buttonEvent(int button, double x, double y, bool pressed, GdkModifierType state) {
  if (button < 1 || button > 3) return;
  int row, col;
  cellAt(x, y, row, col);
  float fy, fx;
  cellPosition(x, y, fy, fx);
  unsigned mods = modsFrom(state);
  last_row = row;
  last_col = col;
  last_fy = fy;
  last_fx = fx;
  if (button == 1 && pressed) excluded_drag = selection_exclusion.contains(row, col);
  const bool excluded = button == 1 && excluded_drag;
  if (button == 1 && !pressed) excluded_drag = false;
  if (native_selection && button == 1 && !excluded) {
    if (pressed) {
      selection = beginSelection(row, col);
    } else if (selection.dragging) {
      selection.dragging = false;
      // A click that went nowhere selects nothing.
      if (selection.from_row == selection.to_row && selection.from_col == selection.to_col) selection.has = false;
    }
    gtk_widget_queue_draw(view);
    return;
  }
  Input input(Key::Button1 + button - 1, row, col, mods & kModAlt, mods & kModShift, mods & kModCtrl, mods & (kModMeta | kModSuper),
              pressed ? Input::Kind::PRESS : Input::Kind::RELEASE);
  push(BackendEvent::makeInput(input.withPosition(fy, fx)));
}

// Sets the widget's pointer to the shape asked for over the pointer's cell.
void Window::Impl::updateMouseCursor() {
  MouseCursor shape = mouseCursorAt(mouse_cursors, last_row, last_col);
  if (shape == shown_cursor) return;
  shown_cursor = shape;
  gtk_widget_set_cursor_from_name(view, mouseCursorName(shape));
}

void Window::Impl::motionEvent(double x, double y, GdkModifierType state) {
  int row, col;
  cellAt(x, y, row, col);
  float fy, fx;
  cellPosition(x, y, fy, fx);
  if (pointer_position_valid && fy == last_fy && fx == last_fx) return;
  pointer_position_valid = true;
  // The pointer's place, for the wheel to be sent to.
  last_row = row;
  last_col = col;
  last_fy = fy;
  last_fx = fx;
  updateMouseCursor();
  if (native_selection && !excluded_drag) {
    if (selection.dragging) {
      selection.to_row = std::clamp(row, selection.min_row, selection.max_row);
      selection.to_col = std::clamp(col, selection.min_col, selection.max_col);
      gtk_widget_queue_draw(view);
    }
    return;
  }
  unsigned mods = modsFrom(state);
  // The pointer moving, with a button held or not: the dispatcher knows the held buttons.
  Input input(Key::Motion, row, col, mods & kModAlt, mods & kModShift, mods & kModCtrl, mods & (kModMeta | kModSuper), Input::Kind::RELEASE);
  push(BackendEvent::makeInput(input.withPosition(fy, fx)));
}

// Cells of finger travel that make one wheel notch, for devices that report surface units.
constexpr double kSurfaceCellsPerNotch = 1.0;

bool Window::Impl::scrollEvent(double dx, double dy, bool surface_units, GdkModifierType state) {
  // A wheel reports notches; a touchpad or a high-resolution wheel reports surface units
  // (about pixels), tens per event, which are notches only after dividing by how far a
  // notch is worth (taking them as notches scrolled a screenful at a touch).
  if (surface_units) {
    double per_notch = std::max(cell_h, 1) * kSurfaceCellsPerNotch;
    dx /= per_notch;
    dy /= per_notch;
  }
  // A notch is reported once half of it has come, so the first movement is not held back.
  // What shows under a selection moves or goes: it is not what was selected any more.
  if (native_selection) clearSelection();
  scroll_x += dx;
  scroll_y += dy;
  unsigned mods = modsFrom(state);
  int row = std::max(last_row, 0), col = std::max(last_col, 0);
  auto emit = [&](int button) {
    push(BackendEvent::makeInput(Input(button, row, col, mods & kModAlt, mods & kModShift, mods & kModCtrl, mods & (kModMeta | kModSuper), Input::Kind::PRESS)
                                     .withPosition(std::max(last_fy, 0.0f), std::max(last_fx, 0.0f))));
  };
  while (scroll_y >= 0.5) { emit(Key::Button5); scroll_y -= 1.0; }
  while (scroll_y <= -0.5) { emit(Key::Button4); scroll_y += 1.0; }
  while (scroll_x >= 0.5) { emit(Key::Button7); scroll_x -= 1.0; }
  while (scroll_x <= -0.5) { emit(Key::Button6); scroll_x += 1.0; }
  return true;
}

std::unique_ptr<Window> Window::open(const WindowOptions & options, std::string * error) {
  if (!gtk_init_check()) {
    if (error) *error = "GTK cannot open a display";
    return nullptr;
  }
  std::unique_ptr<Window> w(new Window());
  Impl & impl = *w->impl_;
  impl.owner = w.get();

  impl.window = gtk_window_new();
  gtk_window_set_title(GTK_WINDOW(impl.window), options.title.c_str());
  impl.view = GTK_WIDGET(g_object_new(cellui_view_get_type(), nullptr));
  reinterpret_cast<CelluiView *>(impl.view)->impl = &impl;
  impl.measure(options);
  if (!impl.rasterizer) {
    if (error) *error = "this build draws no pictures (no canvas pixel backend)";
    return nullptr;
  }
  impl.rows = options.rows;
  impl.cols = options.cols;
  impl.frame = CellBuffer(impl.rows, impl.cols);
  // A small margin round the cells (GTK scales it by the display scale), in the cells' own background.
  constexpr int kMarginPx = 2;
  gtk_widget_set_margin_start(impl.view, kMarginPx);
  gtk_widget_set_margin_end(impl.view, kMarginPx);
  gtk_widget_set_margin_top(impl.view, kMarginPx);
  gtk_widget_set_margin_bottom(impl.view, kMarginPx);
  {
    auto rgb = impl.display_info.default_bg->toSrgb8();
    char css[96];
    std::snprintf(css, sizeof css, "window.cellui-window { background-color: rgb(%d, %d, %d); }", rgb[0], rgb[1], rgb[2]);
    GtkCssProvider * provider = gtk_css_provider_new();
#if GTK_CHECK_VERSION(4, 12, 0)
    gtk_css_provider_load_from_string(provider, css);
#else
    gtk_css_provider_load_from_data(provider, css, -1);
#endif
    gtk_style_context_add_provider_for_display(gtk_widget_get_display(impl.window), GTK_STYLE_PROVIDER(provider), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(provider);
    gtk_widget_add_css_class(impl.window, "cellui-window");
  }
  gtk_window_set_child(GTK_WINDOW(impl.window), impl.view);
  gtk_window_set_default_size(GTK_WINDOW(impl.window), impl.cols * impl.cell_w + 2 * kMarginPx, impl.rows * impl.cell_h + 2 * kMarginPx);

  Impl * self = &impl;
  // The keys are taken in the capture phase: Tab and the arrows would move
  // the focus otherwise.
  GtkEventController * keys = gtk_event_controller_key_new();
  gtk_event_controller_set_propagation_phase(keys, GTK_PHASE_CAPTURE);
  g_signal_connect(keys, "key-pressed", G_CALLBACK(+[](GtkEventControllerKey * controller, guint keyval, guint keycode, GdkModifierType state, gpointer data) -> gboolean {
                     return static_cast<Impl *>(data)->keyEvent(GTK_EVENT_CONTROLLER(controller), keyval, state, true, keycode);
                   }),
                   self);
  g_signal_connect(keys, "key-released", G_CALLBACK(+[](GtkEventControllerKey * controller, guint keyval, guint keycode, GdkModifierType state, gpointer data) {
                     static_cast<Impl *>(data)->keyEvent(GTK_EVENT_CONTROLLER(controller), keyval, state, false, keycode);
                   }),
                   self);
  impl.im_context = gtk_im_context_simple_new();
  g_signal_connect(impl.im_context, "commit", G_CALLBACK(+[](GtkIMContext *, const char * text, gpointer data) {
                     static_cast<Impl *>(data)->commitText(text);
                   }),
                   self);
  g_signal_connect(impl.im_context, "preedit-start", G_CALLBACK(+[](GtkIMContext *, gpointer data) { static_cast<Impl *>(data)->composing = true; }), self);
  g_signal_connect(impl.im_context, "preedit-end", G_CALLBACK(+[](GtkIMContext *, gpointer data) { static_cast<Impl *>(data)->composing = false; }), self);
  gtk_widget_add_controller(impl.window, keys);
  gtk_im_context_set_client_widget(impl.im_context, impl.window);
  gtk_im_context_focus_in(impl.im_context);

  GtkGesture * click = gtk_gesture_click_new();
  gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(click), 0);
  g_signal_connect(click, "pressed", G_CALLBACK(+[](GtkGestureClick * gesture, gint, gdouble x, gdouble y, gpointer data) {
                     auto * g = GTK_GESTURE_SINGLE(gesture);
                     auto state = gtk_event_controller_get_current_event_state(GTK_EVENT_CONTROLLER(gesture));
                     static_cast<Impl *>(data)->buttonEvent(static_cast<int>(gtk_gesture_single_get_current_button(g)), x, y, true, state);
                   }),
                   self);
  g_signal_connect(click, "released", G_CALLBACK(+[](GtkGestureClick * gesture, gint, gdouble x, gdouble y, gpointer data) {
                     auto * g = GTK_GESTURE_SINGLE(gesture);
                     auto state = gtk_event_controller_get_current_event_state(GTK_EVENT_CONTROLLER(gesture));
                     static_cast<Impl *>(data)->buttonEvent(static_cast<int>(gtk_gesture_single_get_current_button(g)), x, y, false, state);
                   }),
                   self);
  gtk_widget_add_controller(impl.view, GTK_EVENT_CONTROLLER(click));

  GtkEventController * motion = gtk_event_controller_motion_new();
  auto pointer_motion = +[](GtkEventControllerMotion * controller, gdouble x, gdouble y, gpointer data) {
    auto state = gtk_event_controller_get_current_event_state(GTK_EVENT_CONTROLLER(controller));
    static_cast<Impl *>(data)->motionEvent(x, y, state);
  };
  g_signal_connect(motion, "enter", G_CALLBACK(pointer_motion), self);
  g_signal_connect(motion, "motion", G_CALLBACK(pointer_motion), self);
  g_signal_connect(motion, "leave", G_CALLBACK(+[](GtkEventControllerMotion *, gpointer data) {
                     auto * window_impl = static_cast<Impl *>(data);
                     window_impl->pointer_position_valid = false;
                     window_impl->push(BackendEvent::makePointerLeave());
                   }), self);
  gtk_widget_add_controller(impl.view, motion);

  GtkEventController * scroll = gtk_event_controller_scroll_new(GTK_EVENT_CONTROLLER_SCROLL_BOTH_AXES);
  g_signal_connect(scroll, "scroll", G_CALLBACK(+[](GtkEventControllerScroll * controller, gdouble dx, gdouble dy, gpointer data) -> gboolean {
                     auto state = gtk_event_controller_get_current_event_state(GTK_EVENT_CONTROLLER(controller));
                     bool surface = gtk_event_controller_scroll_get_unit(controller) == GDK_SCROLL_UNIT_SURFACE;
                     return static_cast<Impl *>(data)->scrollEvent(dx, dy, surface, state);
                   }),
                   self);
  gtk_widget_add_controller(impl.view, scroll);

  g_signal_connect(impl.window, "notify::is-active", G_CALLBACK(+[](GObject * window, GParamSpec *, gpointer data) {
                     static_cast<Impl *>(data)->push(BackendEvent::makeFocus(gtk_window_is_active(GTK_WINDOW(window))));
                   }),
                   self);
  g_signal_connect(impl.window, "close-request", G_CALLBACK(+[](GtkWindow *, gpointer data) -> gboolean {
                     static_cast<Impl *>(data)->push(BackendEvent::makeClose());
                     return TRUE;  // the application ends the window by ending
                   }),
                   self);

  gtk_window_present(GTK_WINDOW(impl.window));
  if (GdkSurface * surface = gtk_native_get_surface(GTK_NATIVE(impl.window))) {
    auto changed = +[](GdkSurface *, GdkMonitor *, gpointer data) {
      auto * state = static_cast<Impl *>(data);
      state->refreshCadence(gtk_widget_get_frame_clock(state->view));
    };
    g_signal_connect(surface, "enter-monitor", G_CALLBACK(changed), self);
    g_signal_connect(surface, "leave-monitor", G_CALLBACK(changed), self);
  }
  impl.refreshCadence(nullptr);
  gtk_widget_grab_focus(impl.view);
  return w;
}

Window::Window() : impl_(new Impl) { }

Window::~Window() {
  if (!impl_) return;
  // CELLUI_WINDOW_STATS=<file>: a line of what the frames cost, appended when the window closes.
  if (const char * path = std::getenv("CELLUI_WINDOW_STATS"); path && *path) {
    const FrameStats & st = impl_->stats;
    const double frames = static_cast<double>(std::max<size_t>(st.frames, 1)), paints = static_cast<double>(std::max<size_t>(st.paints, 1));
    if (FILE * out = std::fopen(path, "a")) {
      std::fprintf(out,
                   "frames %zu ticks %zu late_ticks %zu | snapshot ms avg %.2f max %.2f | paint ms (snapshot + render) avg %.2f max %.2f over %zu | raster ms avg %.2f | "
                   "text runs laid out %zu glyphs shaped %zu | link readings %zu\n",
                   st.frames, st.ticks, st.late_ticks, st.draw_ms_total / frames, st.draw_ms_max, st.paint_ms_total / paints, st.paint_ms_max, st.paints,
                   st.raster_ms_total / frames, st.text_runs_laid_out, st.glyphs_shaped, st.link_readings);
      std::fclose(out);
    }
  }
  if (impl_->window) {
    if (GdkSurface * surface = gtk_native_get_surface(GTK_NATIVE(impl_->window)))
      g_signal_handlers_disconnect_by_data(surface, impl_.get());
  }
  impl_->watchMonitor(nullptr);
  if (impl_->tick_id) gtk_widget_remove_tick_callback(impl_->view, impl_->tick_id);
  if (impl_->view) reinterpret_cast<CelluiView *>(impl_->view)->impl = nullptr;
  if (impl_->window) gtk_window_destroy(GTK_WINDOW(impl_->window));
  impl_->forgetTextures();
  if (impl_->proportional) pango_font_description_free(impl_->proportional);
  for (auto & entry : impl_->glyph_nodes) {
    if (entry.second) gsk_render_node_unref(entry.second);
  }
  for (auto & entry : impl_->glyph_shapes) {
    if (entry.second) gsk_render_node_unref(entry.second);
  }
  impl_->forgetRuns();
  for (auto & entry : impl_->cell_fonts) pango_font_description_free(entry.second);
  if (impl_->cell_base) pango_font_description_free(impl_->cell_base);
  if (impl_->text_context) g_object_unref(impl_->text_context);
  if (impl_->im_context) g_object_unref(impl_->im_context);
}

const DisplayInfo & Window::display() const { return impl_->display_info; }
int Window::rows() const { return impl_->rows; }
int Window::cols() const { return impl_->cols; }
EventLoop & Window::eventLoop() { return impl_->loop; }
const FrameStats & Window::stats() const { return impl_->stats; }

// GTK's events come in while the loop waits in its main context, which is where they are waited on.
std::optional<Backend::TimePoint> Window::prepareWait(std::vector<Wait> &) {
  return impl_->queue.empty() ? std::nullopt : std::optional<TimePoint>(TimePoint{});
}
bool Window::checkWait(std::span<const Wait>) { return !impl_->queue.empty(); }

std::vector<BackendEvent> Window::readEvents() {
  std::vector<BackendEvent> out(impl_->queue.begin(), impl_->queue.end());
  impl_->queue.clear();
  return out;
}

void Window::present(const CellBuffer & frame, const CursorRequest & cursor, const std::vector<ImagePlacement> & images, const FrameInfo * info) {
  if (info) {
    presentTaking(frame, cursor, images, FrameInfo(*info));
    return;
  }
  // A frame without its info keeps the pointer shapes it had.
  FrameInfo none;
  none.mouse_cursors = std::move(impl_->mouse_cursors);
  presentTaking(frame, cursor, images, std::move(none));
}

void Window::presentTaking(const CellBuffer & frame, const CursorRequest & cursor, const std::vector<ImagePlacement> & images, FrameInfo && info) {
  const auto start = Clock::now();
  impl_->queued_preparation = std::exchange(impl_->next_preparation, std::nullopt);
  impl_->frame = frame;
  impl_->cursor = cursor;
  impl_->images = images;
  impl_->layers = std::move(info.backdrops);
  impl_->elevations = std::move(info.elevations);
  const int pixels = std::max(1, gtk_widget_get_scale_factor(impl_->view));
  shiftByPixels(impl_->layers, impl_->elevations, impl_->cell_w * pixels, impl_->cell_h * pixels);
  impl_->text_runs = std::move(info.text_runs);
  std::stable_sort(impl_->elevations.begin(), impl_->elevations.end(),
                   [](const ElevatedArea & a, const ElevatedArea & b) { return a.elevation < b.elevation; });
  impl_->mouse_cursors = std::move(info.mouse_cursors);
  impl_->updateMouseCursor();
  if (impl_->queued_preparation) impl_->queued_preparation->ui_ms += msSince(start);
  // Inside a tick the tick draws; anywhere else the draw is asked for here
  // (GTK folds the requests of one frame into one).
  if (impl_->in_tick) impl_->presented_in_tick = true;
  else gtk_widget_queue_draw(impl_->view);
}

void Window::requestFrame() {
  impl_->frame_gate.request();
  impl_->idle_ticks = 0;
  if (!impl_->tick_id && impl_->view) impl_->tick_id = gtk_widget_add_tick_callback(impl_->view, Impl::onTick, impl_.get(), nullptr);
}

void Window::requestAutonomousFrame() {
  impl_->frame_gate.requestAutonomous();
  impl_->idle_ticks = 0;
  if (!impl_->tick_id && impl_->view) impl_->tick_id = gtk_widget_add_tick_callback(impl_->view, Impl::onTick, impl_.get(), nullptr);
}

void Window::setFrameHandler(FrameHandler handler) { impl_->frame_handler = std::move(handler); }

LinkStatus Window::linkStatus() const {
  LinkStatus status = impl_->link.status();
  if (status.description.empty()) status.description = refreshRateText(status.cadence.refresh_hz.value_or(0), status.cadence.refresh_source == RefreshSource::ESTIMATED);
  return status;
}
void Window::setLinkHandler(LinkHandler handler) { impl_->link.setHandler(std::move(handler)); }
void Window::recordFramePreparation(double ms) { recordFramePreparation(RenderingCostSample{ms, std::nullopt}); }
void Window::recordFramePreparation(RenderingCostSample sample) { impl_->next_preparation = sample; }
void Window::invalidateRenderingCostHistory() {
  impl_->next_preparation.reset();
  impl_->queued_preparation.reset();
  impl_->completed_cost.reset();
  impl_->link.invalidateRenderingCostHistory();
}
void Window::setQualityPin(std::optional<QualityLevel> pin) {
  impl_->next_preparation.reset();
  impl_->completed_cost.reset();
  impl_->queued_preparation.reset();
  impl_->link.pinQuality(pin);
}
void Window::setCadencePin(std::optional<CadenceDivisor> pin) {
  impl_->link.pinCadence(pin);
  impl_->frame_gate.setCadence(impl_->link.status().cadence);
}

std::unique_ptr<TextMeasure> Window::makeTextMeasure() const {
  struct Measure : TextMeasure {
    explicit Measure(const Window & w) : window(w) { }
    double width(const std::string & text, const TextFace & face) override { return window.textWidth(text, face); }
    // By parts, with the margin in it once.
    double width(const std::string & text, const TextStyle & style, const TextEmphasis & emphasis, double) override {
      const TextRun run = textRunOf(text, style, emphasis);
      double total = 0.0;
      for (const TextPart & p : textParts(run, text)) {
        const TextFace face{p.weight, p.italic ? TextSlant::ITALIC : TextSlant::UPRIGHT};
        total += window.textWidthWithoutMargin(text.substr(p.from, p.to - p.from), face);
      }
      return total > 0.0 ? total + window.textMarginCells() : 0.0;
    }
    const Window & window;
  };
  return std::make_unique<Measure>(*this);
}

double Window::textMarginCells() const {
  const Impl & i = *impl_;
  if (!i.proportional || i.cell_w <= 0) return 0.0;
  return static_cast<double>(textMargin(i.display_info.display_scale)) / i.cell_w;
}

double Window::textWidth(const std::string & text, const TextFace & face) const {
  // With the margin, so a box sized by this keeps all of it.
  const double width = textWidthWithoutMargin(text, face);
  return width > 0 ? width + textMarginCells() : width;
}

double Window::textWidthWithoutMargin(const std::string & text, const TextFace & face) const {
  const Impl & i = *impl_;
  if (!i.proportional || i.cell_w <= 0) return utf8::displayWidth(text);
  PangoFontDescription * font = pango_font_description_copy(i.proportional);
  pango_font_description_set_weight(font, static_cast<PangoWeight>(face.weight));
  if (face.slant == TextSlant::ITALIC) pango_font_description_set_style(font, PANGO_STYLE_ITALIC);
  PangoLayout * layout = gtk_widget_create_pango_layout(i.view, text.c_str());
  pango_layout_set_font_description(layout, font);
  pango_layout_set_single_paragraph_mode(layout, TRUE);
  addApplicationFonts(layout, text, i.proportional);
  int w = 0, h = 0;
  pango_layout_get_pixel_size(layout, &w, &h);
  g_object_unref(layout);
  pango_font_description_free(font);
  return static_cast<double>(w) / i.cell_w;
}

// The server toggles the lock (XKB latches it on the press) before the key reaches us, so the application asks for it
// to be turned off again once it has handled the press; the LED follows the server's state.
void Window::releaseCapsLock() {
  x11ClearCapsLock(gtk_widget_get_display(impl_->view));
}

void Window::setSelectionExclusion(const CellArea & area) { impl_->selection_exclusion = area; }

void Window::setNativeSelection(bool on) {
  if (on == impl_->native_selection) return;
  impl_->native_selection = on;
  // Whatever was selected goes with the dialog it was in, and the app is not left with a button it was told is held.
  impl_->clearSelection();
}

void Window::setClipboardText(const std::string & text) {
  if (!text.empty()) gdk_clipboard_set_text(gtk_widget_get_clipboard(impl_->view), text.c_str());
}

bool Window::setFullscreen(bool on) {
  if (on) gtk_window_fullscreen(GTK_WINDOW(impl_->window));
  else gtk_window_unfullscreen(GTK_WINDOW(impl_->window));
  return true;
}

bool Window::fullscreen() const { return gtk_window_is_fullscreen(GTK_WINDOW(impl_->window)); }

void Window::redraw() {
  impl_->forgetTextures();
  gtk_widget_queue_draw(impl_->view);
}


}  // namespace cellui::gtk
