#pragma once

#include <cellui/KeyStrokeNames.h>

#include <string>

namespace cellui {

// A shortcut shared by both keymap profiles, or separate shortcuts for the terminal (Emacs) and desktop profiles.
// Each sequence can use either notation. An empty field leaves that profile unbound; do not combine shared and
// profile-specific shortcuts in one value.
struct Shortcut {
  std::string shared{};
  std::string terminal{};
  std::string desktop{};

  bool empty() const { return shared.empty() && terminal.empty() && desktop.empty(); }

  // Display the applicable sequence in the requested profile's notation, regardless of its input spelling.
  std::string describe(KeymapProfile profile) const {
    if (!shared.empty() && (!terminal.empty() || !desktop.empty())) return {};
    const std::string & keys = !shared.empty() ? shared : (profile == KeymapProfile::TERMINAL ? terminal : desktop);
    auto sequence = KeyStroke::parse(keys);
    return sequence.size() == 1 || sequence.size() == 2 ? KeyStroke::describe(sequence, profile) : std::string{};
  }
};

}  // namespace cellui
