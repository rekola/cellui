#pragma once

#include <cellui/Viewport.h>
#include <cellui/Color.h>
#include <cellui/Grow.h>
#include <cellui/Input.h>
#include <cellui/InputEvents.h>
#include <cellui/Plane.h>
#include <cellui/Semantics.h>

#include <chrono>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace cellui {

// A menu bar drawn into a plane of its own that spans its parent's width at
// the top: a header row of section names, and below it the open section as
// an opaque panel of items, with no border, on a child plane floating at the
// theme's overlay elevation. The plane is the header row while closed; open,
// it is as tall as the header plus the longest section and its padding row,
// and cells nothing is drawn in stay transparent, so only the header and the
// open section show.
//
//   - Alt+<mnemonic>, or a click on a section's name, opens it; a click on
//     the open one closes it.
//   - While one is open: Left/Right move between sections, Up/Down between
//     items (both wrap, skipping separators and disabled items), Escape
//     closes, Enter or a click on an item activates it.
//   - A section taller than the parent scrolls, by the wheel or to keep the
//     highlight in view. The wheel never moves the highlight.
//
// A section opens out of its name in the header, downward, and closes back into it; tick() moves that along (the owner
// calls it each frame while animating() and asks for the next), by whole cells on every display. Switching from one open
// section to another does not animate, and nothing does under reduced motion.
//
// An item with a command shows its effective shortcut and invokes the command after closing the menu.
// Items without a command are reported by takeActivated().
class MenuBar {
 public:
  struct Item {
    std::string label;     // empty with `separator`
    bool separator = false;
    bool enabled = true;
    Command command{};  // application command, or empty for an index-only item
  };
  struct Section {
    std::string name;
    int mnemonic = 0;  // Alt+this opens the section; its first occurrence in the name is marked
    std::vector<Item> items;
  };
  struct Colors {
    Color header_fg = Color(255, 255, 255), header_bg = Color(0x7f, 0x34, 0x7f);
    Color section_fg = Color(255, 255, 255), section_bg = Color(0, 0, 0);
    Color disabled_fg = Color(0xdd, 0xdd, 0xdd);
    // The highlighted item.
    Color selected_fg = Color(0, 0, 0), selected_bg = Color(255, 255, 255);
  };

  explicit MenuBar(Plane & plane) : plane_(plane), context_(plane.uiContext()) { }
  MenuBar(Plane & plane, Colors colors) : plane_(plane), context_(plane.uiContext()), colors_(colors) { }

  // Replaces the sections; nothing stays open.
  void setSections(std::vector<Section> sections);
  const std::vector<Section> & sections() const { return sections_; }

  // Sizes the plane to its parent's width and draws.
  void layout(int parent_cols);
  void draw();
  // Takes effect on the next draw().
  void setColors(const Colors & colors) { colors_ = colors; }

  // Whether the event was the menu's.
  bool mouseUp(int screen_y, int screen_x);
  bool keyDown(const KeyDown & e);
  // The wheel scrolls an open section that does not fit; it is taken whenever one is open.
  bool wheel(bool up);

  void open(int section);
  void close();
  bool isOpen() const { return open_ >= 0; }
  int openSection() const { return open_; }
  // The highlighted item of the open section, -1 if none.
  int selectedItem() const { return open_ >= 0 ? selected_ : -1; }
  // The (section, item) of the last activation without a command name; cleared by the read.
  std::optional<std::pair<int, int>> takeActivated();

  // Whether a section is still opening or closing, so another frame is due.
  bool animating() const { return grow_ != Grow::NONE; }
  // Moves the opening or closing along to `now` and draws it.
  void tick() { tick(context_->now()); }
  void tick(std::chrono::steady_clock::time_point now);
  void setGrowDuration(std::chrono::milliseconds duration) { grow_duration_ = duration; }

  // For the widget that owns the bar to hand on as its semantic parts: a Menu for each section (named by it, expanded while it
  // is open; Expand opens it, Collapse closes it) with a MenuItem for each item that is not a separator (selected at the
  // highlight, none of its actions where it is disabled; Select moves the highlight of the open section, Press chooses it as
  // Enter does, the command or the takeActivated() index following). Ids are "s<section>" and "s<section>/<item>".
  std::vector<SemanticPart> semanticParts() const;
  ActionResult performPart(const std::string & id, const ActionRequest & request);

  // Where each section's name starts on the header row.
  int sectionColumn(int section) const;

 private:
  // A section opening or, once it is closed, still shrinking into its name.
  enum class Grow { NONE, OPENING, CLOSING };
  void startGrow(Grow direction);
  bool selectable(int section, int item) const;
  void activate(int section, int item);
  void step(int delta);
  void stepSection(int delta);
  void select(int item);

  Plane & plane_;
  std::shared_ptr<UiContext> context_;
  std::unique_ptr<Plane> panel_;  // the open section's
  Colors colors_;
  std::vector<Section> sections_;
  int cols_ = 0;
  int open_ = -1;
  int selected_ = -1;
  ScrollAxis list_;  // the open section's
  std::optional<std::pair<int, int>> activated_;
  Grow grow_ = Grow::NONE;
  int growing_section_ = -1;
  std::optional<CellRect> visible_window_;
  double progress_ = 1.0;  // 0: at the name, 1: whole
  std::chrono::steady_clock::time_point last_tick_;
  std::chrono::milliseconds grow_duration_{160};
};

}  // namespace cellui
