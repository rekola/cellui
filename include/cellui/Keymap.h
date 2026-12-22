#pragma once

#include <cellui/Command.h>
#include <cellui/CommandRegistry.h>
#include <cellui/KeyStrokeNames.h>
#include <cellui/KeymapProfile.h>
#include <cellui/Shortcut.h>

#include <cassert>

#include <cstdint>
#include <initializer_list>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace cellui {

// Maps key shortcuts (see KeyStroke.h) to named Commands, not directly to
// callables - this indirection is what lets a bound command also be invoked
// by name (e.g. from a command palette), mirroring how terminal keymaps
// bind keys to command symbols rather than to functions directly.
//
// Also supports two-key Emacs-style prefix sequences (C-x C-s, C-x C-c, ...)
// via bindPrefixed()/isPrefix()/lookupPrefixed() - a second, nested table
// rather than folding the prefix into the plain shortcut space, since a prefix
// shortcut (C-x) and a plain binding can coexist independently (nothing here
// stops some other widget from binding plain C-x to something outright) and
// because Widget::dispatchCommand() needs to distinguish "this shortcut
// starts a sequence" from "this shortcut is itself a complete command" before
// it knows whether to wait for a second key at all.
class Keymap {
 public:
  // A binding made without a profile works in every profile; one made for a
  // profile only there, and wins over a shared binding of the same shortcut.
  void bind(uint64_t stroke, Command command) {
    shared_.bindings[stroke] = std::move(command);
  }
  void bind(KeymapProfile profile, uint64_t stroke, Command command) {
    table(profile).bindings[stroke] = std::move(command);
  }

  // The same with the keys as a person writes them (KeyStroke::parse()): "q", "C-x C-c", "Ctrl+Shift+P". One key
  // or a prefix and a key; false (and an assertion) for anything else.
  bool bind(std::string_view keys, Command command) { return bindKeys(shared_, keys, std::move(command)); }
  bool bind(KeymapProfile profile, std::string_view keys, Command command) {
    return bindKeys(table(profile), keys, std::move(command));
  }

  // The toolkit's own binding for a built-in command. It gives way to any bind() of the same key, to any command:
  // canBind() does not see it, and a program's binding wins wherever the two meet.
  void bindDefault(KeymapProfile profile, std::string_view keys, Command command) {
    bindKeys(defaults(profile), keys, std::move(command));
  }

  // Whether bind(keys, command) would be a new, unambiguous binding: `keys` parses as one key or a prefix and a key,
  // is not bound to another command, and does not make a key both a prefix and a complete shortcut.
  bool canBind(std::string_view keys, const Command & command) const { return canBindIn(shared_, keys, command); }
  bool canBind(KeymapProfile profile, std::string_view keys, const Command & command) const {
    return canBindIn(table(profile), keys, command) && canBindIn(shared_, keys, command);
  }

  // Check all of a shortcut's profile bindings before making any change. A shared shortcut must work in both profiles.
  bool canBind(const Shortcut & shortcut, const Command & command) const {
    if (!shortcut.shared.empty()) {
      return shortcut.terminal.empty() && shortcut.desktop.empty() &&
             canBind(KeymapProfile::TERMINAL, shortcut.shared, command) &&
             canBind(KeymapProfile::DESKTOP, shortcut.shared, command);
    }
    return (shortcut.terminal.empty() || canBind(KeymapProfile::TERMINAL, shortcut.terminal, command)) &&
           (shortcut.desktop.empty() || canBind(KeymapProfile::DESKTOP, shortcut.desktop, command));
  }

  // Binds a complete shortcut in one checked step. An empty shortcut binds nothing.
  bool bind(const Shortcut & shortcut, Command command) {
    if (!canBind(shortcut, command)) return false;
    if (!shortcut.shared.empty()) return bind(shortcut.shared, std::move(command));
    if (!shortcut.terminal.empty()) bind(KeymapProfile::TERMINAL, shortcut.terminal, command);
    if (!shortcut.desktop.empty()) bind(KeymapProfile::DESKTOP, shortcut.desktop, std::move(command));
    return true;
  }

  const Command * lookup(uint64_t stroke, KeymapProfile profile) const {
    if (auto command = find(table(profile).bindings, stroke)) return command;
    if (auto command = find(shared_.bindings, stroke)) return command;
    return boundPrefix(stroke, profile) ? nullptr : find(defaults(profile).bindings, stroke);
  }

  void bindPrefixed(uint64_t prefix, uint64_t stroke, Command command) {
    shared_.prefixed[prefix][stroke] = std::move(command);
  }
  void bindPrefixed(KeymapProfile profile, uint64_t prefix, uint64_t stroke, Command command) {
    table(profile).prefixed[prefix][stroke] = std::move(command);
  }

  bool isPrefix(uint64_t stroke, KeymapProfile profile) const {
    if (boundPrefix(stroke, profile)) return true;
    if (table(profile).bindings.count(stroke) || shared_.bindings.count(stroke)) return false;
    return defaults(profile).prefixed.count(stroke) > 0;
  }

  // `prefix` (e.g. C-x) then `shortcut` (e.g. C-s), as dispatchCommand() tracks them.
  const Command * lookupPrefixed(uint64_t prefix, uint64_t stroke, KeymapProfile profile) const {
    if (auto command = findPrefixed(table(profile), prefix, stroke)) return command;
    if (auto command = findPrefixed(shared_, prefix, stroke)) return command;
    return isPrefix(prefix, profile) ? findPrefixed(defaults(profile), prefix, stroke) : nullptr;
  }

  // Every key sequence (one shortcut, or a prefix and a shortcut) that runs
  // `command_name` in `profile`, in no particular order.
  std::vector<std::vector<uint64_t>> sequencesFor(const std::string & command_name, KeymapProfile profile) const {
    std::vector<std::vector<uint64_t>> result;
    for (const Table * t : {&shared_, &table(profile), &defaults(profile)}) {
      for (auto & [stroke, command] : t->bindings) {
	if (command.name == command_name && !isPrefix(stroke, profile) && lookup(stroke, profile) == &command) result.push_back({stroke});
      }
      for (auto & [prefix, strokes] : t->prefixed) {
	for (auto & [stroke, command] : strokes) {
	  if (command.name == command_name && lookupPrefixed(prefix, stroke, profile) == &command) result.push_back({prefix, stroke});
	}
      }
    }
    return result;
  }

  // How `command_name` is bound in `profile` as a person reads it ("C-x C-s", "Ctrl+S"): the simplest of its
  // bindings (fewest keys, then fewest modifiers); "" if it has none. A raw control byte (a terminal's own spelling
  // of a shortcut that is bound as well) is never the one shown.
  std::string bindingFor(const std::string & command_name, KeymapProfile profile) const {
    auto modifiers = [](const std::vector<uint64_t> & sequence) {
      int n = 0;
      for (uint64_t stroke : sequence) n += KeyStroke::hasCtrl(stroke) + KeyStroke::hasAlt(stroke) + KeyStroke::hasShift(stroke) + KeyStroke::hasMeta(stroke);
      return n;
    };
    auto simpler = [&](const std::vector<uint64_t> & a, const std::vector<uint64_t> & b) {
      if (a.size() != b.size()) return a.size() < b.size();
      if (modifiers(a) != modifiers(b)) return modifiers(a) < modifiers(b);
      return a < b;
    };
    std::vector<uint64_t> best;
    for (auto & sequence : sequencesFor(command_name, profile)) {
      bool printable = true;
      for (uint64_t stroke : sequence) {
        int id = KeyStroke::idOf(stroke);
        if (id < 0x20 && id != Key::Tab && id != Key::Escape) printable = false;
      }
      if (printable && (best.empty() || simpler(sequence, best))) best = sequence;
    }
    return best.empty() ? std::string() : KeyStroke::describe(best, profile);
  }

  std::string bindingFor(const Command & command, KeymapProfile profile) const {
    return command.empty() ? std::string{} : bindingFor(command.name, profile);
  }

  // Startup-time safety net: a typo'd command name is an assertion failure
  // instead of a silently dead keybinding.
  bool allBoundIn(const CommandRegistry & registry) const { return allBoundIn({&registry}); }
  // The same where a name may be in any of several registries (the application's own and a program's).
  bool allBoundIn(std::initializer_list<const CommandRegistry *> registries) const {
    auto defined = [&](const Command & command) {
      for (const CommandRegistry * registry : registries) {
        if (registry->has(command)) return true;
      }
      return false;
    };
    return allBound(shared_, defined) && allBound(emacs_, defined) && allBound(desktop_, defined);
  }

 private:
  using Strokes = std::unordered_map<uint64_t, Command>;
  struct Table {
    Strokes bindings;
    std::unordered_map<uint64_t, Strokes> prefixed;
  };

  Table & table(KeymapProfile profile) { return profile == KeymapProfile::TERMINAL ? emacs_ : desktop_; }
  const Table & table(KeymapProfile profile) const { return profile == KeymapProfile::TERMINAL ? emacs_ : desktop_; }

  Table & defaults(KeymapProfile profile) { return profile == KeymapProfile::TERMINAL ? default_emacs_ : default_desktop_; }
  const Table & defaults(KeymapProfile profile) const { return profile == KeymapProfile::TERMINAL ? default_emacs_ : default_desktop_; }
  // Whether the program's own bindings (not the defaults) start a sequence with `stroke`.
  bool boundPrefix(uint64_t stroke, KeymapProfile profile) const {
    return table(profile).prefixed.count(stroke) > 0 || shared_.prefixed.count(stroke) > 0;
  }

  static bool canBindIn(const Table & t, std::string_view keys, const Command & command) {
    const std::vector<uint64_t> sequence = KeyStroke::parse(keys);
    if (sequence.size() == 1) {
      if (t.prefixed.count(sequence[0])) return false;
      const Command * bound = find(t.bindings, sequence[0]);
      return !bound || *bound == command;
    }
    if (sequence.size() == 2) {
      if (t.bindings.count(sequence[0])) return false;
      const Command * bound = findPrefixed(t, sequence[0], sequence[1]);
      return !bound || *bound == command;
    }
    return false;
  }

  static bool bindKeys(Table & t, std::string_view keys, Command command) {
    std::vector<uint64_t> sequence = KeyStroke::parse(keys);
    assert((sequence.size() == 1 || sequence.size() == 2) && "Keymap::bind: not one key or a prefix and a key");
    if (sequence.size() == 1) t.bindings[sequence[0]] = std::move(command);
    else if (sequence.size() == 2) t.prefixed[sequence[0]][sequence[1]] = std::move(command);
    else return false;
    return true;
  }

  static const Command * find(const Strokes & strokes, uint64_t stroke) {
    auto it = strokes.find(stroke);
    return it != strokes.end() ? &it->second : nullptr;
  }
  static const Command * findPrefixed(const Table & t, uint64_t prefix, uint64_t stroke) {
    auto it = t.prefixed.find(prefix);
    return it == t.prefixed.end() ? nullptr : find(it->second, stroke);
  }
  template <class Defined>
  static bool allBound(const Table & t, const Defined & defined) {
    for (auto & [stroke, command] : t.bindings) {
      if (!defined(command)) return false;
    }
    for (auto & [prefix, strokes] : t.prefixed) {
      for (auto & [stroke, command] : strokes) {
        if (!defined(command)) return false;
      }
    }
    return true;
  }

  Table shared_, emacs_, desktop_;
  Table default_emacs_, default_desktop_;
};

}  // namespace cellui
