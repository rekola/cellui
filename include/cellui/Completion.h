#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace cellui {

// What a Tab does to a typed name, Emacs-style: the text becomes the longest prefix every candidate agrees on.
// It never runs anything. The command palette, the status line's prompt and the line prompt of a program with no
// screen all complete this way, so the three say the same things.
struct Completion {
  // The text after the Tab: longer than what was typed when there was something to add, else unchanged.
  std::string text;
  // "[No match]", "[Sole completion]" (the text is already the one candidate) or "".
  std::string note;
};

// `matches` are the candidates that start with `typed`: their common prefix, or `typed` when it is no longer.
Completion completeAmong(std::string_view typed, const std::vector<std::string> & matches);

// Completes `typed` against every name that starts with it, whatever the case.
Completion completeName(std::string_view typed, const std::vector<std::string> & names);

}  // namespace cellui
