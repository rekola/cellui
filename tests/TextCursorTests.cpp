// Where the display is told text is taken: at the cursor of whatever has the input, and nowhere when nothing does.

#include "TestFramework.h"

#include <cellui/Application.h>
#include <cellui/Dial.h>
#include <cellui/FormModal.h>
#include <cellui/InfoModal.h>
#include <cellui/Knob.h>
#include <cellui/Reader.h>
#include <cellui/TestBackend.h>
#include <cellui/TextInput.h>
#include <cellui/UiClock.h>

#include <memory>
#include <optional>
#include <utility>

using namespace cellui;

namespace {

struct Fixture {
  test::TestBackend * backend;
  std::unique_ptr<Application> app;
  Fixture() {
    auto owned = std::make_unique<test::TestBackend>(14, 60);
    backend = owned.get();
    app = Application::adopt(std::move(owned));
  }
  // The cell text is taken at in the next frame, none where none is.
  std::optional<std::pair<int, int>> at() {
    app->requestFrame();
    app->settle();
    const CursorRequest & cursor = backend->cursor();
    if (!cursor.takes_text && !cursor.visible) return std::nullopt;
    return std::pair(cursor.y, cursor.x);
  }
  // A field draws its own cursor, so no other is shown with it.
  bool shown() const { return backend->cursor().visible; }
};

using Cell = std::pair<int, int>;

}  // namespace

TEST(text_cursor_is_at_a_focused_fields_cursor_and_gone_with_the_focus) {
  Fixture f;
  TextInput in(f.app->screen());
  in.resize(1, 12);
  in.move(2, 5);
  Widget other(cellui::ChildOf{f.app->screen()});
  other.setFocusable(true);
  CHECK(!f.at());
  f.app->input().setFocus(&in);
  CHECK((f.at() == Cell{2, 6}));
  CHECK(!f.shown());
  f.backend->pushKey('a');
  f.backend->pushKey('b');
  CHECK((f.at() == Cell{2, 8}));
  f.backend->pushKey(Key::Left);
  CHECK((f.at() == Cell{2, 7}));
  f.app->input().setFocus(&other);
  CHECK(!f.at());
}

TEST(text_cursor_follows_wide_characters_and_sideways_scrolling) {
  Fixture f;
  TextInput in(f.app->screen());
  in.resize(1, 10);
  f.app->input().setFocus(&in);
  in.setText("\xE4\xBD\xA0\xE5\xA5\xBD");  // two characters of two columns each
  CHECK((f.at() == Cell{0, 5}));
  in.setText("abcdefghijklmnop");
  // Eight columns of text, one of them kept for the cursor.
  CHECK((f.at() == Cell{0, 8}));
}

TEST(text_cursor_is_gone_while_the_field_is_disabled_hidden_or_destroyed) {
  Fixture f;
  auto in = std::make_unique<TextInput>(f.app->screen());
  in->resize(1, 12);
  f.app->input().setFocus(in.get());
  CHECK(f.at().has_value());
  in->setEnabled(false);
  CHECK(!f.at());
  in->setEnabled(true);
  f.app->input().setFocus(in.get());
  CHECK(f.at().has_value());
  in->setVisible(false);
  CHECK(!f.at());
  in->setVisible(true);
  f.app->input().setFocus(in.get());
  CHECK(f.at().has_value());
  in.reset();
  CHECK(!f.at());
}

TEST(text_cursor_of_two_fields_is_the_focused_ones) {
  Fixture f;
  TextInput first(f.app->screen()), second(f.app->screen());
  first.resize(1, 12);
  second.resize(1, 12);
  second.move(3, 0);
  f.app->input().setFocus(&first);
  CHECK((f.at() == Cell{0, 1}));
  f.app->input().setFocus(&second);
  CHECK((f.at() == Cell{3, 1}));
}

TEST(text_cursor_is_in_the_command_palettes_query) {
  Fixture f;
  TextInput in(f.app->screen());
  in.resize(1, 12);
  f.app->input().setFocus(&in);
  CHECK(f.at().has_value());
  f.app->openCommandPalette();
  const auto empty = f.at();
  CHECK(empty.has_value() && empty->first == 13);
  CHECK(!f.shown());
  f.backend->pushKey('q');
  const auto typed = f.at();
  CHECK(typed && empty && typed->second == empty->second + 1);
  f.backend->pushKey(Key::Escape);
  CHECK((f.at() == Cell{0, 1}));  // back with the field
}

TEST(text_cursor_is_in_a_forms_focused_text_field_only) {
  Fixture f;
  TextInput under(f.app->screen());
  under.resize(1, 12);
  f.app->input().setFocus(&under);
  FormModal form(f.app->widgets(), f.app->root(), f.app->eventLoop(), "Form",
                 {FormField{"Name"}, FormField{"On", FieldKind::CHECKBOX}});
  std::optional<Cell> empty, typed, checkbox;
  bool shown = true;
  f.app->uiPoster().post([&] {
    empty = f.at();
    shown = f.shown();
    f.backend->pushKey('a');
    typed = f.at();
    f.backend->pushKey(Key::Tab);
    checkbox = f.at();  // the field under the dialog does not count while the dialog is up
    f.backend->pushKey(Key::Escape);
    f.app->settle();
  });
  form.showModal();
  CHECK(empty && typed && typed->first == empty->first && typed->second == empty->second + 1);
  CHECK(!shown);
  CHECK(!checkbox);
  CHECK((f.at() == Cell{0, 1}));
}

TEST(text_cursor_is_none_under_a_dialog_that_takes_no_text) {
  Fixture f;
  TextInput under(f.app->screen());
  under.resize(1, 12);
  f.app->input().setFocus(&under);
  InfoModal info(f.app->widgets(), f.app->root(), f.app->eventLoop(), "About", "text");
  std::optional<Cell> over;
  f.app->uiPoster().post([&] {
    over = f.at();
    f.backend->pushKey(Key::Escape);
    f.app->settle();
  });
  info.showModal();
  CHECK(!over);
}

TEST(text_cursor_is_in_a_controls_entry_while_it_is_open) {
  Fixture f;
  Knob knob(f.app->screen(), "Level", ValueScale{.min = 0.0f, .max = 100.0f});
  knob.resize(6, 12);
  f.app->input().setFocus(&knob);
  CHECK(!f.at());  // the keys are the control's own
  knob.startEntry();
  CHECK(f.at().has_value());
  CHECK(!f.shown());
  // What an input method commits that is no number leaves the value alone.
  knob.setValue(5.0f);
  knob.startEntry();
  f.backend->pushKey(0xE9);
  f.backend->pushKey(Key::Enter);
  f.app->settle();
  CHECK(knob.value() == 5.0f);
  CHECK(!f.at());
}

TEST(text_cursor_is_in_a_dials_entry_while_it_is_open) {
  Fixture f;
  auto plane = f.app->root().createChild();
  plane->resize(4, 10);
  Dial dial(*plane, DialSpec{});
  dial.draw();
  CHECK(!f.at());
  dial.startEdit();
  dial.draw();
  const auto open = f.at();
  CHECK(open && open->first == 1);
  CHECK(!f.shown());
  dial.cancelEdit();
  dial.draw();
  CHECK(!f.at());
}

namespace {

// The characters and the underlined characters of a row in the next frame.
std::string rowText(Fixture & f, int row) {
  f.at();
  std::string out;
  for (int col = 0; col < 60; col++) {
    const auto & cell = f.backend->frame().at(row, col);
    if (!cell.continuation) out += cell.text;
  }
  while (!out.empty() && out.back() == ' ') out.pop_back();
  return out;
}

std::string underlined(Fixture & f, int row) {
  f.at();
  std::string out;
  for (int col = 0; col < 60; col++) {
    const auto & cell = f.backend->frame().at(row, col);
    if (!cell.continuation && cell.underline) out += cell.text;
  }
  return out;
}

const char * const kHan = "\xED\x95\x9C";  // one wide Hangul syllable

}  // namespace

TEST(composed_text_is_shown_underlined_at_the_cursor_and_is_no_part_of_the_value) {
  Fixture f;
  TextInput in(f.app->screen());
  in.resize(1, 20);
  f.app->input().setFocus(&in);
  in.setText("ab");
  f.backend->pushKey(Key::Left);
  int changes = 0;
  auto changed = in.changed.connect([&] { changes++; });
  auto edited = in.edited.connect([&] { changes++; });
  f.backend->pushComposition("xy", 1, 0);
  CHECK(rowText(f, 0) == " axyb");
  CHECK(underlined(f, 0) == "xy");
  CHECK((f.at() == Cell{0, 3}));  // the cursor inside the composed text
  f.backend->pushComposition(kHan, 0, 1);
  CHECK(rowText(f, 0) == std::string(" a") + kHan + "b");
  CHECK(underlined(f, 0) == kHan);
  CHECK((f.at() == Cell{0, 2}));
  CHECK(in.text() == "ab");
  CHECK(changes == 0);
  f.backend->pushComposition("");
  CHECK(rowText(f, 0) == " ab");
  CHECK(underlined(f, 0).empty());
  CHECK((f.at() == Cell{0, 2}));
  CHECK(changes == 0);
}

TEST(composed_text_covers_a_selection_until_it_ends) {
  Fixture f;
  TextInput in(f.app->screen());
  in.resize(1, 20);
  f.app->input().setFocus(&in);
  in.setText("old");
  for (int i = 0; i < 2; i++) {  // a double click selects the word
    f.backend->pushMouse(0, 2, Key::Button1, 0, Input::Kind::PRESS);
    f.backend->pushMouse(0, 2, Key::Button1, 0, Input::Kind::RELEASE);
  }
  f.backend->pushComposition("n", 1, 0);
  CHECK(rowText(f, 0) == " n");
  CHECK(in.text() == "old");
  f.backend->pushComposition("");
  CHECK(rowText(f, 0) == " old");
  // Still selected: what is typed replaces it.
  f.backend->pushKey('z');
  CHECK(rowText(f, 0) == " z");
}

TEST(composed_text_is_dropped_when_the_field_loses_the_input) {
  Fixture f;
  TextInput first(f.app->screen()), second(f.app->screen());
  first.resize(1, 20);
  second.resize(1, 20);
  second.move(3, 0);
  f.app->input().setFocus(&first);
  f.backend->pushComposition("xy", 2, 0);
  CHECK(rowText(f, 0) == " xy");
  const int before = f.backend->compositionsCleared();
  f.app->input().setFocus(&second);
  CHECK(rowText(f, 0).empty());
  CHECK(rowText(f, 3).empty());
  CHECK(f.backend->compositionsCleared() == before + 1);

  // Something opening over a field that keeps the focus.
  f.backend->pushComposition("xy", 2, 0);
  CHECK(rowText(f, 3) == " xy");
  f.app->openCommandPalette();
  CHECK(rowText(f, 3).empty());
  CHECK(f.backend->compositionsCleared() == before + 2);
  f.backend->pushKey(Key::Escape);

  // The window losing the focus.
  f.backend->pushComposition("xy", 2, 0);
  CHECK(rowText(f, 3) == " xy");
  f.backend->pushWindowFocus(false);
  CHECK(rowText(f, 3).empty());
  CHECK(f.backend->compositionsCleared() == before + 3);

  // One that ended by itself leaves nothing to give up.
  f.backend->pushWindowFocus(true);
  f.backend->pushComposition("xy", 2, 0);
  f.backend->pushComposition("");
  f.app->input().setFocus(&first);
  f.at();
  CHECK(f.backend->compositionsCleared() == before + 3);
}

TEST(composed_text_is_shown_in_the_palettes_query) {
  Fixture f;
  f.app->openCommandPalette();
  f.backend->pushComposition("xy", 2, 0);
  CHECK(rowText(f, 13).find("xy") != std::string::npos);
  CHECK(underlined(f, 13) == "xy");
  const auto composing = f.at();
  f.backend->pushComposition("");
  const auto after = f.at();
  CHECK(composing && after && composing->second == after->second + 2);
  CHECK(underlined(f, 13).empty());
}

TEST(composed_text_is_shown_in_a_forms_field_and_leaves_with_it) {
  Fixture f;
  FormModal form(f.app->widgets(), f.app->root(), f.app->eventLoop(), "Form", {FormField{"Name"}, FormField{"Other"}});
  std::string value = "unset";
  std::optional<Cell> at;
  std::string shown, left;
  int cleared = -1;
  const auto allUnderlined = [&] {
    std::string out;
    for (int row = 0; row < 14; row++) out += underlined(f, row);
    return out;
  };
  f.app->uiPoster().post([&] {
    f.backend->pushComposition("xy", 2, 0);
    shown = allUnderlined();
    value = form.text(0);
    f.backend->pushKey(Key::Tab);
    left = allUnderlined();
    cleared = f.backend->compositionsCleared();
    f.backend->pushKey(Key::Escape);
    f.app->settle();
  });
  form.showModal();
  CHECK(shown == "xy");
  CHECK(value.empty());
  CHECK(left.empty());
  CHECK(cleared == 1);
}

TEST(composed_text_is_shown_in_a_prompt) {
  Fixture f;
  auto host = f.app->root().createChild();
  host->resize(1, 40);
  Reader reader(*host);
  reader.showReader("Find: ");
  f.backend->pushComposition("xy", 1, 0);
  const auto composing = f.at();
  CHECK(underlined(f, 0) == "xy");
  CHECK(reader.getReaderContents().empty());
  f.backend->pushComposition("");
  const auto after = f.at();
  CHECK(underlined(f, 0).empty());
  CHECK(composing && after && composing->second == after->second + 1);
}

TEST(composed_text_is_shown_in_a_controls_entry) {
  Fixture f;
  Knob knob(f.app->screen(), "Level", ValueScale{.min = 0.0f, .max = 100.0f});
  knob.resize(6, 12);
  knob.setValue(5.0f);
  f.app->input().setFocus(&knob);
  knob.startEntry();
  f.backend->pushComposition("xy", 2, 0);
  std::string shown;
  for (int row = 0; row < 6; row++) shown += underlined(f, row);
  CHECK(shown == "xy");
  CHECK(knob.value() == 5.0f);
  f.backend->pushKey(Key::Escape);
  CHECK(!f.at());
  CHECK(f.backend->compositionsCleared() == 1);
}

// A dial's keys come from its owner, and so does what is composed for it.
TEST(composed_text_is_shown_in_a_dials_editor) {
  Fixture f;
  auto plane = f.app->root().createChild();
  plane->resize(4, 10);
  Dial dial(*plane, DialSpec{});
  CHECK(!dial.compose(Composition{"1", 1, 0}));
  dial.startEdit();
  dial.draw();
  const auto open = f.at();
  CHECK(dial.compose(Composition{"12", 2, 0}));
  CHECK(dial.composing());
  dial.draw();
  const auto composing = f.at();
  CHECK(open && composing && composing != open);
  dial.cancelEdit();
  CHECK(!dial.composing());
}
