#pragma once

#include <cellui/Button.h>
#include <cellui/Charts.h>
#include <cellui/InputEvents.h>
#include <cellui/ImageLoader.h>
#include <cellui/PlaneScroll.h>
#include <cellui/Scrollbar.h>
#include <cellui/Signal.h>
#include <cellui/WheelAcceleration.h>
#include <cellui/Viewport.h>
#include <cellui/Widget.h>

#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace cellui {

enum class Align { LEFT, RIGHT, CENTER };

enum class SortOrder { NONE, ASCENDING, DESCENDING };

// One column of a Table.
struct TableColumn {
  std::string title;
  // Cells wide; 0 takes a share of what the fixed columns leave over.
  int width = 10;
  Align align = Align::LEFT;
  // A click on the heading sorts by the column.
  bool sortable = true;
  // The cells are traces (TableModel::trace()) drawn by the display's Charts,
  // not text.
  bool trace = false;
  // The cells are pictures (TableModel::icon()), shown where the display shows
  // pictures. Where it does not, the column takes no room and no gap.
  bool icon = false;
  // With `icon`: the column is kept where the display shows no pictures, and a cell with no picture (or on such a display) shows
  // TableModel::iconFallback() as text, a symbol that stands for the picture.
  bool icon_fallback = false;
  // The cells are a row of small buttons, one for each glyph (the same in every row): "[i]", an icon, a word. The
  // column is as wide as its buttons (one cell between them), not `width`, and is never sorted. A click on one emits
  // Table::button_clicked with its row and the button's index, and leaves the selection where it is.
  std::vector<ButtonFace> buttons = {};
};

// A small picture in an icon column's cell: width*height pixels, row 0 at the
// top, bytes R, G, B, A. `id` names the picture: every row that shows the same
// id shows the same pixels, which the display then keeps once.
struct TableIcon {
  uint64_t id = 0;
  int width = 0, height = 0;
  std::shared_ptr<const std::vector<uint32_t>> pixels;
  // Instead of pixels, the original PNG for a display that accepts it.
  std::shared_ptr<const std::string> png{};

  // Checks the file and output bounds. Keeps standard PNGs compressed and
  // decodes other formats on the caller's thread. PNG chunk checks do not inflate IDAT.
  static std::shared_ptr<const TableIcon> fromEncoded(uint64_t id, std::shared_ptr<const std::string> file, ImageLimits limits = {});
  size_t byteSize() const { return png ? png->size() : pixels ? pixels->size() * sizeof(uint32_t) : 0; }
};

// What a Table shows. Rows are numbered 0 up to rowCount() in the model's
// own order, which is the order the table shows until it is sorted; the
// table never copies the data, it asks for the cells that are in view.
class TableModel {
 public:
  virtual ~TableModel() = default;
  virtual int rowCount() const = 0;
  // The text of a cell, for a column that is not a trace.
  virtual std::string text(int row, int column) const = 0;
  // The values of a trace cell, oldest first (see TraceLook): a view of the
  // model's own values, read while the cell is drawn, so nothing is copied.
  virtual std::span<const float> trace(int /*row*/, int /*column*/) const { return {}; }
  // How bright the line is at each value of trace(), 0 to 1 (TraceLook::light): as many numbers as the
  // trace has values, or none for a line of one medium brightness throughout.
  virtual std::span<const float> traceLight(int /*row*/, int /*column*/) const { return {}; }
  // How much of the cell's width the trace's values cover, 0 to 1 (default 1): a series of a period that has only part of it is drawn that
  // wide at the right end, so the chart does not claim a span it does not have. The rest of the cell is blank.
  virtual double traceSpan(int /*row*/, int /*column*/) const { return 1.0; }
  // The picture of a cell in an icon column; null for none (not there yet, or the row has none). Read while the cell
  // is drawn, so it must not wait for anything.
  virtual std::shared_ptr<const TableIcon> icon(int /*row*/, int /*column*/) const { return nullptr; }
  // The symbol (a short text, such as an emoji) an icon column with `icon_fallback` shows where the cell has no picture; empty for none.
  virtual std::string iconFallback(int /*row*/, int /*column*/) const { return {}; }
  // The colour of that symbol. Unset is the row's text colour (and the cursor cell's own, which the symbol keeps whatever this says).
  virtual std::optional<Color> iconFallbackColor(int /*row*/, int /*column*/) const { return std::nullopt; }
  // Whether button `button` of a buttons column is there on this row. All are by default (the buttons are the same in every
  // row); a model that has an action only some rows can take says no for the others: the button is not drawn, a click on its
  // place is a click on the row, and the cursor does not stop there. The column keeps its width.
  virtual bool buttonShown(int /*row*/, int /*column*/, int /*button*/) const { return true; }
  // The cell's colour: the text's, or a trace's line. Unset is the theme's.
  virtual std::optional<Color> color(int /*row*/, int /*column*/) const { return std::nullopt; }
  // The cell's value, which it sorts by: a model with numbers gives them
  // here, so a sort never reads them back from rounded text. Unset (the
  // default) is text, which never has a number read from it.
  virtual std::optional<double> number(int /*row*/, int /*column*/) const { return std::nullopt; }
  // A number that names the row's item and stays the same while the item is in the model, wherever it sits: a model
  // whose rows come and go (a live list) gives one, and the table keeps the selection on the item across modelChanged()
  // however the rows moved. Unset (the default) is no identity: the selection is the row number, as it was.
  virtual std::optional<uint64_t> rowKey(int /*row*/) const { return std::nullopt; }
  // Negative if row `a` sorts before row `b` by `column`, positive if after,
  // 0 if neither: by number() when both have one, else by text, letters of
  // either case alike. A trace column sorts as equal.
  virtual int compare(int a, int b, int column) const;
};

// A scrollable table with a heading row, the rows of a TableModel and a
// selected row. A click on a heading sorts by that column (ascending, then
// descending, then the model's order again); a click on a row selects it and puts the cursor in the cell; both
// act when the button is released over what it was pressed on, and show a
// pressed look while it is held (moving off cancels); the wheel scrolls and the arrow, page, Home and End keys move the selection.
// A trace column shows each row's series as a small line chart in the
// backend's own representation, with the area under the line filled in the
// line's colour where supported; a series that
// covers only part of the span (`traceSpan()`) takes that part of the cell, at its right end.
//
// It lays out with the plane's own position in the parent, so a table sits on
// the screen's root plane, as a Spinner does. Redraws itself whenever
// something changed.
class Table : public Widget {
 public:
  Table(Plane & parent, const Charts & charts);
  // In a container widget: drawn, hit and focused through it (Widget(ChildOf)).
  Table(ChildOf parent, const Charts & charts);
  ~Table() override = default;

  void setColumns(std::vector<TableColumn> columns);
  const std::vector<TableColumn> & columns() const { return columns_; }

  // The rows to show. The selection, the scroll position and the sort are
  // reset, except that a sort by a column that still exists is kept.
  void setModel(std::shared_ptr<TableModel> model);
  // The model's rows or cells changed (a new price, a row added or removed): sorts again and redraws. With
  // `rowKey()` the selection follows its item to the row it now has, or is cleared if the model no longer has it;
  // without, it stays on its row number while the model has one. `selection_changed` says any change of the
  // selected row, a clearing included.
  void modelChanged();
  const std::shared_ptr<TableModel> & model() const { return model_; }

  // How many cells tall a row is (default 1). Text is on the middle one; a
  // trace has all of them, so a taller row draws a finer chart.
  void setRowHeight(int cells);
  int rowHeight() const { return row_height_; }

  // The face the text of the headings and cells is set in: the display's proportional one by default (a display
  // that lays text out itself draws it, another the cells' own), or the cells' own everywhere.
  void setFont(TextFont font);
  TextFont font() const { return font_; }

  void sortBy(int column, SortOrder order);
  int sortColumn() const { return sort_column_; }
  SortOrder sortOrder() const { return sort_order_; }
  // What a click on the heading does: the next order of the column, or
  // ascending for another column.
  void toggleSort(int column);

  // The selected row as the model numbers it, or -1 for none.
  int selectedRow() const { return selected_; }
  void select(int model_row);
  // The same without moving the view: for a selection restored after the data changed (the row's number may have
  // changed, and the view must not chase it, or the rows would slide about at every update). A user's own selection
  // is select(), which brings the row into view.
  void reselect(int model_row);
  // Where the selected row is in what is shown, or -1.
  int selectedPosition() const;
  // The model row shown at `position` (0 is the first row after sorting).
  int rowAt(int position) const { return position >= 0 && position < static_cast<int>(order_.size()) ? order_[static_cast<size_t>(position)] : -1; }
  // How many rows fit under the heading.
  int visibleRows() const;
  bool scrollable() const;

  // Where the display scrolls smoothly (DisplayInfo::smooth_scroll), the rows ease to a new scroll position instead
  // of jumping to it (a row height of 1 only). The easing moves with time: call tick() for each frame, with the
  // seconds since the last (Application::frame_started), and ask for another frame while it says it is still moving.
  bool animating() const;
  // Moves the rows toward where they were scrolled to by `seconds` and redraws them; returns whether they are still moving.
  bool tick(double seconds);
  // The position of the first row in view, with the fraction of a row it is scrolled into the next while it eases.
  double scrollPosition() const { return rows_.shown(); }
  // The position of the first row in view.
  int firstVisiblePosition() const { return rows_.offset(); }
  // Scrolls so that the row at `position` is the first in view (as far as the rows allow), the selection untouched: for a view put back
  // as it was left.
  void scrollToPosition(int position);

  // The cursor's second level: which column (and, in a buttons column, which button) of the selected row is the
  // point. The selected row is tinted (as a pressed one is) and the cursor's cell on it is the bar, inverted. Left and
  // Right move it (a hidden column and a gap are skipped), a click on a cell puts it there, and Enter acts on it: on
  // a button it is a click on the button (button_clicked), on any other cell it says cell_activated. The column is
  // kept through sorts and model changes, and when it is not shown the nearest one that is takes its place.
  int cursorColumn() const;
  int cursorButton() const;
  void setCursor(int column, int button = 0);

  // The model row selected, activated (Enter), and the new sort.
  Signal<int> selection_changed;
  Signal<int> activated;
  // Enter on a cell that is not a button: the model row and the column the cursor is in (activated says the row alone).
  Signal<int, int> cell_activated;
  // A click on a cell that is not a button, after the row is selected and the cursor is in the cell: the model row and the
  // column (a click on a trace cell opens its chart). A drag that ends elsewhere is no click.
  Signal<int, int> cell_clicked;
  Signal<int, SortOrder> sort_changed;
  // A click on a button of a buttons column (TableColumn::buttons): the model row, the column and the button's index.
  // The selection does not move: the click is about that row, not a choice of it.
  Signal<int, int, int> button_clicked;

  // What is under a screen cell: the model row of a body cell and its column, row -1 on the heading (the column of the
  // heading, whether sortable or not); {-1, -1} for the gap between columns, the scrollbar, a cell past the last row and what is outside the table.
  struct CellHit {
    int row = -1, column = -1;
    bool operator==(const CellHit &) const = default;
  };
  CellHit cellAt(int screen_row, int screen_col) const;
  // Where a column is on the screen: its first cell and its width in cells ({0, 0} for a column that is not there).
  std::pair<int, int> columnSpan(int column) const;
  // The pointer, with no button held, moved onto another cell (a heading, a body cell, or none: {-1, -1}, also when it leaves the table):
  // the model row and the column. Said once for each change, not for each move; a view that moves under a resting pointer says nothing, so a
  // listener that shows what is under the pointer asks `cellAt()` again.
  Signal<int, int> cell_hovered;

  // Draws the table; every change above does it already. The wheel and a new selection or cursor wait for the next frame, so that
  // many steps taken at once are drawn once.
  void render();
  // Shows or hides the table, its rows with it: the rows are on a plane made from the table's, which in a flat tree is not under it, so hiding
  // the table's own plane alone would leave them (and the pointer's hits) where they are.
  Table & setVisible(bool visible);

 // Semantics: the table, and its headers, rows and cells read from the model in the order shown. A row is named by the
  // first text column, identified by the model's rowKey() where it has one, and can be selected or activated; a heading
  // can be pressed to sort.
  SemanticInfo semantics() const override;
  std::vector<SemanticPart> semanticParts() const override;
  ActionResult performPart(const std::string & id, const ActionRequest & request) override;

 protected:
  void onResize() override;

 private:
  void init();
  struct Layout {
    std::vector<int> x, width;
    int scrollbar_x = -1;  // -1: no scrollbar, all the rows fit
  };
  // Whether column `c` is drawn: an icon column only where the display shows pictures.
  bool shown(size_t c) const;
  Layout layout() const;
  void resort();
  void moveSelection(int delta);
  void selectPosition(int position);
  // What is under a screen cell: the heading's column (sortable ones only) or the position of a row, -1 for none.
  void hitAt(int screen_row, int screen_col, int & heading, int & position) const;
  void setPressed(int heading, int position);
  // Dragging the scrollbar's thumb (the pointer is grabbed from the press to the release).
  bool beginThumbDrag(int screen_row, int screen_col, float pointer_y);
  double trackPosition(int screen_row, float pointer_y) const;
  void dragThumb(int screen_row, float pointer_y);
  void putThumb(double position);
  double thumbPosition() const;  // in rows, for the scrollbar
  PlaneScroll::Rows placeRows(int count);  // scrolls the rows' plane and says which rows go on it
  // The row a drag that began on a row is over, by the pointer's screen row alone: above the rows (the heading
  // included) the first one in view, below them the last, and with `scroll` the view moves one row that way, so a
  // drag past an edge reaches the rows beyond it. -1 when there are no rows.
  int dragPosition(int screen_row, bool scroll);
  int columnAt(int local_col) const;
  // The cells column `c` takes: its own width, or its buttons' together.
  int columnWidth(size_t c) const;
  // The button of a buttons column at a table column, as {column, index}; {-1, -1} for none.
  // The same for the row `model_row` (-1: whatever row): a button that row does not have is not there.
  std::pair<int, int> buttonAt(int local_col, int model_row = -1) const;
  bool key(const KeyDown & e);
  // The places the cursor can stand, in order: {column, button}, a button of its own for each one of a buttons column.
  std::vector<std::pair<int, int>> stops() const;  // of the selected row: the buttons it has
  // The cursor's place as the columns are now: {-1, -1} when none is shown.
  std::pair<int, int> cursorStop() const;
  void moveCursor(int delta);
  // The cursor's cell in the table's columns.
  void cursorSpan(const Layout & l, std::pair<int, int> stop, int & x, int & width) const;
  void drawHeading(const Layout & l, const StyleProvider & styles);
  void drawRow(const Layout & l, const StyleProvider & styles, int position, int y);
  void drawIcon(int y, int x, int width, const std::shared_ptr<const TableIcon> & icon, bool inverted, const Color & paper, const Color & ink, bool light_ink);
  void drawScrollbar(const Layout & l, const StyleProvider & styles);

  const Charts & charts_;
  std::vector<TableColumn> columns_;
  std::shared_ptr<TableModel> model_;
  std::vector<int> order_;
  int sort_column_ = -1;
  SortOrder sort_order_ = SortOrder::NONE;
  int selected_ = -1;
  // The selected row's rowKey(), kept as it was selected, since the model has changed by the time we look.
  std::optional<uint64_t> selected_key_;
  // Sets selected_ (not the signal) and the key that goes with it.
  void setSelected(int model_row);
  int cursor_column_ = 0, cursor_button_ = 0;
  int row_height_ = 1;
  TextFont font_ = TextFont::PROPORTIONAL;
  ScrollAxis rows_;
  PlaneScroll scroll_;
  // The position `line` rows from the top of the view, unset where that is in doubt.
  std::optional<int> positionAt(int line) const;
  WheelAcceleration wheel_pace_;
  // The rows' own plane over the table's, under the heading: the display shifts it by the part of a row the rows
  // are scrolled into while they ease.
  std::unique_ptr<Plane> body_;
  int drawn_rows_ = 0;  // of cells on it, those out of view included
  int drawn_first_ = 0;  // the row on the first line of the rows' plane
  bool shown_ = true;
  bool focused_ = false;
  bool draw_due_ = false;  // at the next frame
  void drawLater();
  // While the left button is held: the heading or the row it is over (-1 for none) is drawn pressed, and moves with the
  // pointer, among the headings if the button went down on one, among the rows if on a row. A release acts on it.
  int pressed_heading_ = -1, pressed_position_ = -1;
  bool press_on_heading_ = false;
  std::pair<int, int> press_button_{-1, -1};  // the button the press went down on
  int press_position_ = -1;                   // the row it went down on (-1: none, or a heading)
  bool pressing_ = false;
  ScrollbarDrag thumb_drag_;
  double thumb_at_ = 0, thumb_rows_ = -1;  // where a drag put the thumb, and the rows then shown
  CellHit hover_;  // the cell cell_hovered last said
  void hoverAt(int screen_row, int screen_col);
};

}  // namespace cellui
