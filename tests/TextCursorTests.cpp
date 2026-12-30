// Where the display is told text is taken: at the cursor of whatever has the input, and nowhere when nothing does.

#include "TestFramework.h"

#include <cellui/Application.h>
#include <cellui/Dial.h>
#include <cellui/FormModal.h>
#include <cellui/InfoModal.h>
#include <cellui/Knob.h>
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
