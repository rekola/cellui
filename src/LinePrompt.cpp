#include <cellui/LinePrompt.h>

#include <cellui/Completion.h>
#include <cellui/Utf8.h>

#include <algorithm>
#include <cctype>

namespace cellui {

namespace {

bool isEnter(int key) { return key == Key::Enter || key == '\r' || key == '\n'; }

}  // namespace

void LinePrompt::edited() {
  note_.clear();
  choices_.clear();
  tab_again_ = false;
  interrupted_ = false;
}

void LinePrompt::paste(const std::string & text) {
  std::string line;
  for (size_t i = 0; i < text.size(); i++) {
    const unsigned char c = static_cast<unsigned char>(text[i]);
    if (c == '\r' && i + 1 < text.size() && text[i + 1] == '\n') continue;
    line += (c < 0x20 || c == 0x7f) ? ' ' : static_cast<char>(c);
  }
  editor_.insert(line);
  edited();
}

void LinePrompt::recall(int direction) {
  if (history_.empty()) return;
  if (at_history_ == history_.size()) draft_ = editor_.text();
  if (direction < 0) {
    if (at_history_ == 0) return;
    at_history_--;
  } else {
    if (at_history_ >= history_.size()) return;
    at_history_++;
  }
  editor_.setText(at_history_ == history_.size() ? draft_ : history_[at_history_]);
}

// The command name is the first word, so only a line with no space yet is completed.
void LinePrompt::complete() {
  const std::string text = editor_.text();
  const bool second = tab_again_;
  edited();
  if (!host_.names || text.find_first_of(" \t") != std::string::npos) return;
  const std::vector<std::string> names = host_.names();
  const Completion done = completeName(text, names);
  if (done.text != text) {
    editor_.setText(done.text);
    return;
  }
  note_ = done.note;
  if (!note_.empty()) return;
  // Nothing to add: a second Tab shows what the line could become.
  std::vector<std::string> matches;
  for (const std::string & name : names) {
    if (name.size() >= text.size() && std::equal(text.begin(), text.end(), name.begin(), [](char a, char b) { return std::tolower(static_cast<unsigned char>(a)) == std::tolower(static_cast<unsigned char>(b)); })) matches.push_back(name);
  }
  std::sort(matches.begin(), matches.end());
  if (second) {
    for (const std::string & m : matches) choices_ += (choices_.empty() ? "" : "  ") + m;
  }
  tab_again_ = !second && matches.size() > 1;
}

LinePrompt::Result LinePrompt::key(const KeyDown & e) {
  const bool ctrl = e.mods.ctrl, alt = e.mods.alt || e.mods.meta;
  const bool was_interrupted = interrupted_;
  const bool was_tab = tab_again_;
  if (isEnter(e.key) && !ctrl && !alt) {
    submitted_ = editor_.text();
    const bool blank = submitted_.find_first_not_of(" \t") == std::string::npos;
    if (!blank && (history_.empty() || history_.back() != submitted_)) history_.push_back(submitted_);
    editor_.setText("");
    at_history_ = history_.size();
    draft_.clear();
    edited();
    return Result::SUBMIT;
  }
  if (ctrl && !alt && (e.key == 'c' || e.key == 'g')) {
    const bool had_text = !editor_.text().empty();
    editor_.setText("");
    at_history_ = history_.size();
    edited();
    if (e.key == 'c' && !had_text && was_interrupted) return Result::END;
    interrupted_ = e.key == 'c';
    return Result::NONE;
  }
  if (ctrl && !alt && e.key == 'd' && editor_.text().empty()) return Result::END;
  if (e.key == Key::Tab && !ctrl && !alt) {
    tab_again_ = was_tab;
    complete();
    return Result::NONE;
  }
  if ((e.key == Key::Up && !ctrl && !alt) || (ctrl && !alt && e.key == 'p')) {
    recall(-1);
    edited();
    return Result::NONE;
  }
  if ((e.key == Key::Down && !ctrl && !alt) || (ctrl && !alt && e.key == 'n')) {
    recall(1);
    edited();
    return Result::NONE;
  }
  if (editor_.key(e)) {
    edited();
    interrupted_ = false;
  }
  return Result::NONE;
}

LinePrompt::Screen LinePrompt::screen(int width) {
  Screen s;
  s.prompt = prompt_;
  const int prompt_width = utf8::displayWidth(prompt_);
  const int room = std::max(1, width - prompt_width);
  const LineEditor::View view = editor_.view(room);
  s.text = view.text;
  s.cursor_column = prompt_width + view.cursor_column;
  // The note follows the text if it fits.
  if (!note_.empty() && prompt_width + utf8::displayWidth(view.text) + 1 + utf8::displayWidth(note_) < width) s.note = note_;
  s.choices = choices_;
  return s;
}

}  // namespace cellui
