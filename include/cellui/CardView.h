#pragma once

#include <cellui/Card.h>
#include <cellui/InputEvents.h>
#include <cellui/Plane.h>
#include <cellui/PlaneScroll.h>
#include <cellui/Scrollbar.h>
#include <cellui/Signal.h>
#include <cellui/StyleProvider.h>
#include <cellui/Viewport.h>
#include <cellui/WheelAcceleration.h>

#include <algorithm>
#include <chrono>
#include <memory>
#include <optional>
#include <string>
#include <vector>

// A page of cards in sections: a heading, then its cards in rows as many to a row as the width holds, each section under the one before.
// Like `TreeView` it is not a widget but a part of one: it has a plane of its own over the owner's, which scrolls by parts of a row where
// the display does, and the owner passes it keys, the wheel and the pointer as plain values.
//
// The sections are given whole (`setSections()`, which may be called every frame: it says whether anything differed). A card is named by its section and its
// place in it. The cursor is on one card (-1 until it is put on one): Left and Right go to the card before and after, across sections; Up and Down
// to the card above and below in the same column, and on from the last row of a section to the first of the next; Home and End to the first and last card;
// PageUp and PageDown by a screenful of rows of cards. Enter, and a click released over the card it went down on, say `activated`.
// The wheel scrolls the view and never the cursor. The last column of the area is the scrollbar's, drawn where the page is longer than the area.
namespace cellui {

struct CardSection {
  std::string heading;
  // Quiet text at the right end of the heading's row (what the section is of, or why it has no cards).
  std::string note;
  std::vector<CardContent> cards;
  // Where a second block of cards starts (0: there is none): it begins on a row of its own, so a section can say "these, and then those"
  // (the winners, and under them the losers) whatever the width.
  int break_at = 0;
  bool operator==(const CardSection &) const = default;
};

struct CardPos {
  int section = -1;
  int index = -1;
  bool operator==(const CardPos &) const = default;
  bool valid() const { return section >= 0 && index >= 0; }
};

class CardView {
 public:
  // The page's plane is made as a child of `parent` and shown on it. `charts` draw the cards' lines.
  CardView(Plane & parent, const Charts & charts);

  // --- The cards.
  // Replaces the sections; returns whether they differ from what was set before. The cursor stays on its place, or on the nearest card
  // if that is gone.
  bool setSections(std::vector<CardSection> sections);
  const std::vector<CardSection> & sections() const { return sections_; }
  const CardContent & card(CardPos pos) const { return sections_[static_cast<size_t>(pos.section)].cards[static_cast<size_t>(pos.index)]; }
  int cardCount() const;
  // How many cards are in a row at the width given by setArea().
  int columns() const { return columns_; }
  // How many there would be in a row on an area `area_cols` wide: what an owner that shows as many cards as fill two rows asks before it has laid the page out.
  static int columnsFor(int area_cols) { return std::max(1, (std::max(0, area_cols - 1) + kGapCols) / (kCardMinCols + kGapCols)); }

  // --- The cursor.
  CardPos cursor() const { return cursor_; }
  // Puts it on a card (one that is not there leaves it where it was) and brings it into view.
  void setCursor(CardPos pos);
  // The cursor on the first card in view, if it is not on any yet.
  void ensureCursor();
  // The cursor off every card and the view at the top: what a page that is made of something else (another preset) starts as.
  void reset();

  // --- Where and how it is drawn.
  // The page's place in the parent's own cells. Call it before render() whenever the owner has been laid out.
  void setArea(int y, int x, int rows, int cols);
  void setVisible(bool visible);
  // Draws what changed since the last call; returns whether it did. `focused` shows the cursor as the focus's.
  bool render(const StyleProvider & styles, bool focused);
  void invalidate() { dirty_ = true; }
  // The view is still moving, so another frame is due.
  bool animating() const { return viewport_.animating(); }

  // --- Input.
  bool keyDown(const KeyDown & e);
  bool wheel(const Wheel & e);
  // The card at a screen position, if there is one (not a heading, a gap or the scrollbar).
  std::optional<CardPos> cardAt(int screen_y, int screen_x) const;
  // The card held down by the pointer, drawn pressed.
  // A press that cardAt() finds no card for, as the view was moving under it: it stops.
  void stopAt(int screen_y);
  void setPressed(std::optional<CardPos> pos);
  std::optional<CardPos> pressed() const { return pressed_; }
  // The release over a card: the cursor goes there and it says `activated`.
  void click(CardPos pos);
  // The left button on the scrollbar, which the page then follows until release(); false where it is not on the bar.
  bool press(int screen_y, int screen_x);
  bool drag(int screen_y, int screen_x);
  bool release(int screen_y, int screen_x);

  Signal<int, int> activated;  // section, index

  static constexpr int kGapCols = 1;      // between the cards of a row
  static constexpr int kGapRows = 1;      // between rows of cards
  static constexpr int kHeadingGap = 1;   // empty rows between a heading and its cards
  static constexpr int kSectionGap = 1;   // after the last row of a section
  static constexpr int kWheelRows = 2;    // rows one wheel notch scrolls, before acceleration

 private:
  struct Place {
    int top = 0;     // content row of the card's first row
    int x = 0;       // column in the page
    int cols = 0;
  };
  void layout();
  Place placeOf(CardPos pos) const;
  int headingRow(int section) const { return section_top_[static_cast<size_t>(section)]; }
  int usableCols() const { return std::max(0, area_cols_ - 1); }
  void reveal(CardPos pos);
  bool moveTo(CardPos pos);
  CardPos step(CardPos from, int delta) const;
  CardPos vertical(CardPos from, int rows) const;
  int rowsOfCards(int section) const;
  struct RowCol {
    int row = 0, col = 0;
  };
  RowCol rowColOf(CardPos pos) const;
  // The card at a row and column of a section; -1 where there is none. `clamp` gives the last card of a row that is short.
  int indexAt(int section, int row, int col, bool clamp) const;
  bool onBar(int screen_y, int screen_x) const;

  Plane & parent_;
  const Charts & charts_;
  std::unique_ptr<Plane> plane_;
  std::unique_ptr<Plane> bar_plane_;  // the scrollbar, which does not scroll with the page
  std::vector<CardSection> sections_;
  std::vector<int> section_top_;      // content row of each section's heading
  int content_rows_ = 0;
  int columns_ = 1;

  int area_y_ = 0, area_x_ = 0, area_rows_ = 0, area_cols_ = 0;
  Viewport viewport_;
  WheelAcceleration wheel_acceleration_;
  ScrollbarDrag drag_;
  CardPos cursor_;
  std::optional<CardPos> pressed_;
  PlaneScroll scroll_;
  std::chrono::steady_clock::time_point last_tick_{};  // set by the first render

  // What the last draw showed.
  bool dirty_ = true;
  double drawn_shown_ = -1;
  bool drawn_focused_ = false;
};

}  // namespace cellui
