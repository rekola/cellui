#pragma once

#include <cellui/Completion.h>
#include <cellui/InputEvents.h>
#include <cellui/StyledText.h>
#include <cellui/Widget.h>
#include <cellui/Reader.h>

#include <algorithm>
#include <filesystem>
#include <functional>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace cellui {

// The bottom row of a screen: a one-line message (in the display's proportional face where it has one), and the prompt that takes its
// place while a command or a name is typed (Emacs's echo area and minibuffer).
// It has no background of its own, because a display cannot draw the last cell
// of the last row, so a coloured row would end in a different one.
//
// The prompt is Reader::showReader() on the line's own plane; a message set
// while it is open waits until it closes. Enter submits what is typed, Ctrl-G
// cancels without running anything, and Tab completes (a set of names, or file
// paths) with the indicators "[No match]" and "[Sole completion]" after the
// typed text. The owner gives it the keys (keyDown(), keyUp()) before its own.
class StatusLine : public Widget {
 public:
  explicit StatusLine(Plane & parent) : Widget(parent) {
    getPlane().makeTransparent();
    getPlane().setBgDefault();
  }

  SemanticInfo semantics() const override {
    auto info = semanticInfo(isReaderActive() ? Role::TextInput : Role::Status, isReaderActive() ? reader_.prompt() : "");
    info.value = isReaderActive() ? reader_.getReaderContents() : message_;
    info.state.read_only = !isReaderActive();
    if (isReaderActive()) {
      info.actions.push_back(Action::SetValue);
      info.actions.push_back(Action::Press);
    }
    return info;
  }
  ActionResult perform(const ActionRequest & request) override {
    if (!isReaderActive() || (request.action != Action::SetValue && request.action != Action::Press)) return Widget::perform(request);
    if (!semanticActionAvailable()) return ActionResult::Unavailable;
    if (request.action == Action::Press) submitReader();
    else {
      auto value = std::get_if<std::string>(&request.argument);
      if (!value) return ActionResult::InvalidArgument;
      showIndicator("");
      reader_.replaceReaderText(*value);
      semanticsChanged(SemanticChange::Value);
    }
    return ActionResult::Applied;
  }

  // The shortcut that opens the command prompt: Meta-x on the terminal keymap
  // (a terminal's ESC then x is folded into one Meta event by KeyReader),
  // Ctrl+Shift+P on the desktop one.
  bool isCommandPromptShortcut(const KeyDown & e) const {
    if (keymapProfile() == KeymapProfile::DESKTOP) return e.mods.ctrl && e.mods.shift && !e.mods.alt && !e.mods.meta && e.key == 'p';
    return (e.mods.alt || e.mods.meta) && (e.key == 'x' || e.key == 'X');
  }

  bool isReaderActive() const { return reader_.readerActive(); }

  void setMessage(std::string s) {
    if (reader_.readerActive()) {
      pending_message_ = std::move(s);
      pending_line_.reset();
    } else {
      message_ = s;
      semanticsChanged(SemanticChange::Value);
      erase();
      putText(0, 0, getDim().second, s, TextStyle{font_, TextOverflow::ELLIPSIS, kPlainFace, TextAlign::LEFT});
    }
  }

  // A message with styling: the spans' own colours, or their roles'. Set as text in the message's face, the spans
  // with a colour or a role as emphasised ranges of it (so it stays proportional where the display lays text out, and
  // is cells where it does not); a line with no styling is the plain message above. The ranges are bold only when
  // every one of them is a strong span, since weight is the one setting for all of them.
  void setMessage(const StyledLine & line) {
    bool styled = false;
    for (const StyledSpan & span : line.spans) styled = styled || span.role != TextRole::PLAIN || span.color;
    if (!styled) {
      setMessage(line.plain());
      return;
    }
    if (reader_.readerActive()) {
      pending_message_ = line.plain();
      pending_line_ = line;
      return;
    }
    message_ = line.plain();
    semanticsChanged(SemanticChange::Value);
    erase();
    const auto & styles = getPlane().getStyles();
    std::string text;
    TextEmphasis emphasis;
    bool all_strong = true;
    for (const StyledSpan & span : line.spans) {
      const int from = static_cast<int>(text.size());
      // One row: a newline is a space.
      text += span.text;
      std::replace(text.begin() + from, text.end(), '\n', ' ');
      if (span.role == TextRole::PLAIN && !span.color) continue;
      emphasis.ranges.emplace_back(from, static_cast<int>(text.size()));
      emphasis.colors.push_back(span.color ? *span.color : roleLook(span.role, styles).has_fg ? roleLook(span.role, styles).fg : styles.window_fg_color);
      all_strong = all_strong && span.role == TextRole::STRONG;
    }
    emphasis.fg = emphasis.colors.front();
    emphasis.bold = all_strong;
    putEmphasisedText(0, 0, getDim().second, text, TextStyle{font_, TextOverflow::ELLIPSIS, kPlainFace, TextAlign::LEFT}, emphasis);
  }

  // The face a message is set in: the display's proportional one by default (a display that lays text out
  // itself draws it, another the cells' own). The prompt is a text field in cells either way.
  void setFont(TextFont font) { font_ = font; }
  TextFont font() const { return font_; }

  // Opens the prompt with `prompt`; `on_submit` gets the text on Enter. Opening
  // it first runs the before-show callback, so the owner can cancel any other
  // half-typed edit: entering the prompt aborts what else had the keyboard.
  void showPrompt(const std::string & prompt, std::function<void(const std::string &)> on_submit, const std::string & initial_text = "") {
    if (before_show_prompt_) before_show_prompt_();
    on_submit_ = std::move(on_submit);
    reader_.showReader(prompt, 0, -1, -1, -1, initial_text);
    semanticsChanged(SemanticChange::Properties);
  }

  // The prompt with Tab completion against `candidates_for(text)`: every full
  // answer that starts with what is typed (command names, buffer names). Enter
  // still submits whatever is typed, matched or not.
  void showPromptWithCompletion(const std::string & prompt, std::function<void(const std::string &)> on_submit,
                                std::function<std::set<std::string>(const std::string &)> candidates_for, const std::string & initial_text = "") {
    tab_completer_ = [this, candidates_for]() { completeAgainstSet(candidates_for); };
    indicator_shown_ = false;
    showPrompt(prompt, std::move(on_submit), initial_text);
  }

  // The prompt with Tab completion of file paths, one path component at a time.
  void showFilePrompt(const std::string & prompt, std::function<void(const std::string &)> on_submit, const std::string & initial_text = "") {
    tab_completer_ = [this]() { completeFilePath(); };
    indicator_shown_ = false;
    showPrompt(prompt, std::move(on_submit), initial_text);
  }

  // What the command prompt shortcut does (open a command palette).
  void setCommandPaletteCallback(std::function<void()> cb) { open_command_palette_ = std::move(cb); }
  void setBeforeShowPromptCallback(std::function<void()> cb) { before_show_prompt_ = std::move(cb); }

  // A key's release never submits or edits the prompt.
  bool keyUp(const KeyUp &) { return reader_.readerActive(); }

  // Whether the line took the key: all of them while the prompt is open, else
  // only the command prompt shortcut, and that only when it opens something.
  bool keyDown(const KeyDown & e) {
    if (reader_.readerActive()) {
      if (tab_completer_ && e.key == Key::Tab) {
        // A copy: finishing the prompt reassigns tab_completer_ under the call.
        auto completer = tab_completer_;
        completer();
        semanticsChanged(SemanticChange::Value);
      } else if (e.key == Key::Enter) {
        submitReader();
      } else if (e.mods.ctrl && e.key == 'g') {
        cancelReader();
      } else {
        // Typing on makes an indicator from an earlier Tab stale.
        showIndicator("");
        const bool handled = reader_.offerKey(e);
        if (handled) semanticsChanged(SemanticChange::Value);
        return handled;
      }
      return true;
    }
    if (open_command_palette_ && isCommandPromptShortcut(e)) {
      open_command_palette_();
      return true;
    }
    return false;
  }

  std::string closeReader() {
    tab_completer_ = nullptr;
    auto text = reader_.closeReader();
    semanticsChanged(SemanticChange::Properties);
    if (pending_message_.empty()) {
      setMessage("");
    } else if (pending_line_) {
      auto line = std::move(*pending_line_);
      pending_line_.reset();
      pending_message_.clear();
      setMessage(line);
    } else {
      setMessage(std::move(pending_message_));
      pending_message_.clear();
    }
    return text;
  }

  // Aborts the prompt without running on_submit: Ctrl-G, and a command reached
  // another way (a menu click) while a prompt is open.
  void cancelReader() {
    on_submit_ = nullptr;
    closeReader();
  }

 private:
  Reader reader_{getPlane()};
  // Extends the typed text as far as every candidate with that prefix agrees,
  // or flashes "[No match]". A press that makes progress completes silently;
  // "[Sole completion]" shows on a second press, once the text is the one
  // candidate. It never submits by itself.
  void completeAgainstSet(const std::function<std::set<std::string>(const std::string &)> & candidates_for) {
    auto text = reader_.getReaderContents();
    const auto found = candidates_for(text);
    const Completion done = completeAmong(text, std::vector<std::string>(found.begin(), found.end()));
    if (done.text != text) reader_.setReaderContents(done.text);
    showIndicator(done.note);
  }

  // Completes the last path component against what is in its directory;
  // completing into a directory keeps going. Backup files (a trailing "~") are
  // left out, so "a.xml" is the sole match for "a" next to "a.xml~".
  void completeFilePath() {
    namespace fs = std::filesystem;
    auto text = reader_.getReaderContents();
    std::string dir_part, partial;
    if (text.empty() || text.back() == '/') {
      dir_part = text;
    } else {
      fs::path typed(text);
      auto parent = typed.parent_path().string();
      dir_part = parent.empty() ? "" : parent + "/";
      partial = typed.filename().string();
    }
    std::error_code ec;
    std::vector<std::string> matches;  // bare entry names; directories carry a trailing "/"
    for (auto & entry : fs::directory_iterator(dir_part.empty() ? "." : dir_part, ec)) {
      if (ec) break;
      auto name = entry.path().filename().string();
      if (name.compare(0, partial.size(), partial) != 0) continue;
      if (!entry.is_directory() && !name.empty() && name.back() == '~') continue;
      matches.push_back(entry.is_directory() ? name + "/" : name);
    }
    if (matches.empty()) {
      showIndicator("[No match]");
      return;
    }
    std::string common = matches.front();
    for (auto & m : matches) {
      size_t i = 0;
      while (i < common.size() && i < m.size() && common[i] == m[i]) i++;
      common.resize(i);
    }
    auto completed = dir_part + common;
    if (completed.size() > text.size()) {
      reader_.setReaderContents(completed);
      showIndicator("");
    } else {
      showIndicator(matches.size() == 1 ? "[Sole completion]" : "");
    }
  }

  void submitReader() {
    auto text = closeReader();
    auto submit = std::move(on_submit_);
    on_submit_ = nullptr;
    if (submit) submit(text);
  }

  // Draws or clears ("" clears) the indicator one column past the typed text,
  // on a plane of its own (Reader::showReaderIndicator()). Only while a
  // completing prompt is open; clearing when nothing shows does nothing.
  void showIndicator(const std::string & text) {
    if (!tab_completer_ || (text.empty() && !indicator_shown_)) return;
    if (text.empty()) {
      reader_.hideReaderIndicator();
    } else {
      auto x = static_cast<int>(reader_.getReaderContents().size()) + 1;
      reader_.showReaderIndicator(x, text);
    }
    indicator_shown_ = !text.empty();
  }

  bool indicator_shown_ = false;
  TextFont font_ = TextFont::PROPORTIONAL;
  std::string message_, pending_message_;
  std::optional<StyledLine> pending_line_;
  std::function<void(const std::string &)> on_submit_;
  std::function<void()> before_show_prompt_;
  std::function<void()> open_command_palette_;
  // Set for the length of a completing prompt; Tab runs it instead of inserting a tab.
  std::function<void()> tab_completer_;
};

}  // namespace cellui
