#include <cellui/LineEditor.h>

#include <cellui/Input.h>
#include <cellui/Utf8.h>

namespace cellui {

std::string & LineEditor::killed() {
  static std::string text;
  return text;
}

void LineEditor::setText(const std::string & text) {
  clusters_ = utf8::clusters(text);
  cursor_ = clusters_.size();
  scroll_ = 0;
  anchor_.reset();
}

std::string LineEditor::text() const {
  std::string out;
  for (const auto & c : clusters_) out += c;
  return out;
}

size_t LineEditor::cursorByte() const {
  size_t bytes = 0;
  for (size_t i = 0; i < cursor_ && i < clusters_.size(); i++) bytes += clusters_[i].size();
  return bytes;
}

void LineEditor::insert(const std::string & text) {
  deleteSelection();
  // Re-segment around the insertion, so a combining mark joins the cluster
  // before it.
  std::string before, after;
  for (size_t i = 0; i < cursor_; i++) before += clusters_[i];
  for (size_t i = cursor_; i < clusters_.size(); i++) after += clusters_[i];
  auto head = utf8::clusters(before + text);
  clusters_ = head;
  cursor_ = head.size();
  for (auto & c : utf8::clusters(after)) clusters_.push_back(c);
}

bool LineEditor::isWordCluster(size_t i) const {
  const std::string & c = clusters_[i];
  unsigned char b = static_cast<unsigned char>(c[0]);
  return b >= 0x80 || (b >= '0' && b <= '9') || (b >= 'a' && b <= 'z') || (b >= 'A' && b <= 'Z') || b == '_';
}

size_t LineEditor::wordBackward(size_t from) const {
  size_t i = from;
  while (i > 0 && !isWordCluster(i - 1)) i--;
  while (i > 0 && isWordCluster(i - 1)) i--;
  return i;
}

size_t LineEditor::wordForward(size_t from) const {
  size_t i = from;
  while (i < clusters_.size() && !isWordCluster(i)) i++;
  while (i < clusters_.size() && isWordCluster(i)) i++;
  return i;
}

void LineEditor::kill(size_t from, size_t to) {
  if (from >= to) return;
  std::string text;
  for (size_t i = from; i < to; i++) text += clusters_[i];
  killed() = text;
  clusters_.erase(clusters_.begin() + static_cast<long>(from), clusters_.begin() + static_cast<long>(to));
  cursor_ = from;
  anchor_.reset();
}

std::pair<size_t, size_t> LineEditor::selection() const {
  if (!anchor_) return {cursor_, cursor_};
  return {std::min(*anchor_, cursor_), std::max(*anchor_, cursor_)};
}

std::string LineEditor::selectedText() const {
  const auto [from, to] = selection();
  std::string out;
  for (size_t i = from; i < to && i < clusters_.size(); i++) out += clusters_[i];
  return out;
}

void LineEditor::selectAll() {
  anchor_ = 0;
  cursor_ = clusters_.size();
}

bool LineEditor::deleteSelection() {
  const auto [from, to] = selection();
  anchor_.reset();
  if (from == to) return false;
  clusters_.erase(clusters_.begin() + static_cast<long>(from), clusters_.begin() + static_cast<long>(to));
  cursor_ = from;
  return true;
}

void LineEditor::moveTo(size_t to, bool extend) {
  if (extend && !anchor_) anchor_ = cursor_;
  if (!extend) anchor_.reset();
  cursor_ = std::min(to, clusters_.size());
}

size_t LineEditor::clusterAt(int column) const {
  if (column < 0) return scroll_ > 0 ? scroll_ - 1 : 0;
  size_t at = scroll_;
  int used = 0;
  while (at < clusters_.size()) {
    const int w = std::max(0, utf8::displayWidth(clusters_[at]));
    if (used + w > column) break;  // the cluster the column falls in
    used += w;
    at++;
  }
  return at;
}

void LineEditor::placeCursor(int column, bool extend) { moveTo(clusterAt(column), extend); }

void LineEditor::selectWordAt(int column) {
  if (clusters_.empty()) return;
  const size_t at = std::min(clusterAt(column), clusters_.size() - 1);
  const bool word = isWordCluster(at);
  size_t from = at, to = at + 1;
  while (from > 0 && isWordCluster(from - 1) == word) from--;
  while (to < clusters_.size() && isWordCluster(to) == word) to++;
  anchor_ = from;
  cursor_ = to;
}

void LineEditor::extendBy(int delta) {
  const long to = std::clamp(static_cast<long>(cursor_) + delta, 0L, static_cast<long>(clusters_.size()));
  moveTo(static_cast<size_t>(to), true);
}

// The desktop's editing keys; false for any other key (the shared ones follow).
bool LineEditor::desktopKey(const KeyDown & e) {
  const int id = e.key;
  const bool ctrl = e.mods.ctrl, shift = e.mods.shift, alt = e.mods.alt || e.mods.meta;
  const size_t n = clusters_.size();
  const auto [sel_from, sel_to] = selection();
  const bool selected = sel_from != sel_to;
  if (alt) return false;
  if (ctrl && !shift && id == 'a') {
    selectAll();
  } else if (id == Key::Left) {
    if (selected && !shift) moveTo(ctrl ? wordBackward(sel_from) : sel_from, false);
    else moveTo(ctrl ? wordBackward(cursor_) : (cursor_ > 0 ? cursor_ - 1 : 0), shift);
  } else if (id == Key::Right) {
    if (selected && !shift) moveTo(ctrl ? wordForward(sel_to) : sel_to, false);
    else moveTo(ctrl ? wordForward(cursor_) : std::min(cursor_ + 1, n), shift);
  } else if (id == Key::Home) {
    moveTo(0, shift);
  } else if (id == Key::End) {
    moveTo(n, shift);
  } else if (ctrl && (id == Key::Backspace || id == 0x7f)) {
    if (!deleteSelection()) kill(wordBackward(cursor_), cursor_);
  } else if (ctrl && id == Key::Delete) {
    if (!deleteSelection()) kill(cursor_, wordForward(cursor_));
  } else if (!ctrl && id == Key::Backspace) {
    if (!deleteSelection() && cursor_ > 0) {
      clusters_.erase(clusters_.begin() + static_cast<long>(cursor_ - 1));
      cursor_--;
    }
  } else if (!ctrl && id == Key::Delete) {
    if (!deleteSelection() && cursor_ < n) clusters_.erase(clusters_.begin() + static_cast<long>(cursor_));
  } else if (!ctrl && id >= 0x20 && id != 0x7f && id < Key::First) {
    insert(e.text);
  } else {
    return false;
  }
  return true;
}

bool LineEditor::key(const KeyDown & e, KeymapProfile profile) {
  if (profile == KeymapProfile::DESKTOP) return desktopKey(e);
  int id = e.key;
  bool ctrl = e.mods.ctrl, alt = e.mods.alt || e.mods.meta;
  size_t n = clusters_.size();
  const bool moves = (ctrl && (id == 'b' || id == 'f' || id == 'a' || id == 'e')) || (!ctrl && (id == Key::Left || id == Key::Right || id == Key::Home || id == Key::End)) || (alt && (id == 'b' || id == 'f'));
  if (moves) anchor_.reset();
  if ((ctrl && id == 'b') || (!ctrl && !alt && id == Key::Left)) {
    if (cursor_ > 0) cursor_--;
  } else if ((ctrl && id == 'f') || (!ctrl && !alt && id == Key::Right)) {
    if (cursor_ < n) cursor_++;
  } else if ((ctrl && id == 'a') || id == Key::Home) {
    cursor_ = 0;
  } else if ((ctrl && id == 'e') || id == Key::End) {
    cursor_ = n;
  } else if (alt && !ctrl && id == 'b') {
    cursor_ = wordBackward(cursor_);
  } else if (alt && !ctrl && id == 'f') {
    cursor_ = wordForward(cursor_);
  } else if (alt && (id == Key::Backspace || id == 0x7f)) {
    kill(wordBackward(cursor_), cursor_);
  } else if (id == Key::Backspace || (ctrl && id == 'h')) {
    if (deleteSelection()) {
    } else if (cursor_ > 0) {
      clusters_.erase(clusters_.begin() + static_cast<long>(cursor_ - 1));
      cursor_--;
    }
  } else if (id == Key::Delete || (ctrl && id == 'd')) {
    if (deleteSelection()) {
    } else if (cursor_ < n) clusters_.erase(clusters_.begin() + static_cast<long>(cursor_));
  } else if (ctrl && id == 'k') {
    kill(cursor_, n);
  } else if (ctrl && id == 'u') {
    kill(0, cursor_);
  } else if (ctrl && id == 'w') {
    kill(wordBackward(cursor_), cursor_);
  } else if (alt && !ctrl && id == 'd') {
    kill(cursor_, wordForward(cursor_));
  } else if (ctrl && id == 'y') {
    insert(killed());
  } else if (ctrl && id == 't') {
    if (n >= 2 && cursor_ > 0) {
      size_t at = cursor_ == n ? n - 1 : cursor_;
      std::swap(clusters_[at - 1], clusters_[at]);
      cursor_ = at + 1;
    }
  } else if (!ctrl && !alt && id >= 0x20 && id != 0x7f && id < Key::First) {
    insert(e.text);
  } else {
    return false;
  }
  return true;
}

int LineEditor::width(size_t from, size_t to) const {
  int w = 0;
  for (size_t i = from; i < to && i < clusters_.size(); i++) w += std::max(0, utf8::displayWidth(clusters_[i]));
  return w;
}

LineEditor::View LineEditor::view(int field_width) {
  View v;
  if (field_width <= 0) return v;
  // Keep one column of margin for the cursor at the right edge.
  int usable = std::max(1, field_width - 1);
  if (cursor_ < scroll_) scroll_ = cursor_;
  while (scroll_ < cursor_ && width(scroll_, cursor_) > usable) scroll_++;
  if (scroll_ > clusters_.size()) scroll_ = clusters_.size();
  v.cursor_column = width(scroll_, cursor_);
  {
    const auto [from, to] = selection();
    const size_t a = std::clamp(from, scroll_, clusters_.size()), b = std::clamp(to, scroll_, clusters_.size());
    v.selection_begin = width(scroll_, a);
    v.selection_end = std::min(width(scroll_, b), field_width);
  }
  for (size_t i = 0; i < scroll_; i++) v.first_byte += clusters_[i].size();
  int used = 0;
  for (size_t i = scroll_; i < clusters_.size(); i++) {
    int w = std::max(0, utf8::displayWidth(clusters_[i]));
    if (used + w > field_width) {
      if (used < field_width) v.text += std::string(static_cast<size_t>(field_width - used), ' ');
      break;
    }
    v.text += clusters_[i];
    used += w;
  }
  return v;
}

}  // namespace cellui
