#pragma once

#include <cellui/Command.h>

#include <algorithm>
#include <functional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace cellui {

// A name -> callable table for Emacs-style named UI actions (e.g.
// "set-mark", "kill-region"), invoked either via a Keymap (see Keymap.h) or
// directly by name (e.g. from a command palette).
class CommandRegistry {
 public:
  // Descriptions belong to the registry, not the command's identity.
  void define(Command command, std::function<void()> fn) {
    if (!command.empty()) define(std::move(command.name), std::move(fn));
  }
  void define(Command command, std::string description, std::function<void()> fn) {
    if (!command.empty()) define(std::move(command.name), std::move(description), std::move(fn));
  }
  void define(Command command, std::string label, std::string description, std::function<void()> fn) {
    if (command.empty()) return;
    setLabel(command, std::move(label));
    define(std::move(command), std::move(description), std::move(fn));
  }
  void setLabel(const Command & command, std::string label) { labels_[command.name] = std::move(label); }
  const std::string & label(const Command & command) const {
    static const std::string kNone;
    auto it = labels_.find(command.name);
    return it == labels_.end() ? kNone : it->second;
  }
  void defineWithArgs(Command command, std::string description, std::function<void(const std::string &)> fn) {
    if (!command.empty()) defineWithArgs(std::move(command.name), std::move(description), std::move(fn));
  }
  bool has(const Command & command) const { return !command.empty() && has(command.name); }
  bool execute(const Command & command) const { return !command.empty() && execute(command.name); }
  bool execute(const Command & command, const std::string & args) const {
    return !command.empty() && execute(command.name, args);
  }
  const std::string & description(const Command & command) const { return description(command.name); }

  // A command the toolkit supplies, which any later definition of the name replaces.
  void defineBuiltin(std::string name, std::string description, std::function<void()> fn) {
    define(name, std::move(description), std::move(fn));
    builtins_.insert(std::move(name));
  }
  bool isBuiltin(const std::string & name) const { return builtins_.count(name) > 0; }

  void define(std::string name, std::function<void()> fn) {
    builtins_.erase(name);
    // Defining a name again replaces what it does; it is indexed once.
    if (auto it = commands_.find(name); it != commands_.end()) {
      it->second = std::move(fn);
      arg_commands_.erase(name);
      return;
    }
    // Every prefix of `name` (including the empty one, so matching("")
    // lists everything) indexes straight to every full name sharing it -
    // built once here rather than scanning the whole table on every
    // matching() call, which an interactive autocomplete (M-x) does once
    // per keystroke.
    for (size_t len = 0; len <= name.size(); len++) {
      prefixes_[name.substr(0, len)].push_back(name);
    }
    commands_[std::move(name)] = std::move(fn);
  }

  // The same with a one-line description, for a command palette.
  void define(std::string name, std::string description, std::function<void()> fn) {
    descriptions_[name] = std::move(description);
    define(std::move(name), std::move(fn));
  }

  // A command that takes the rest of the line a person typed (a line prompt:
  // "show portfolio 21-40"). It also runs with no arguments, from a key or the
  // palette, which pass an empty string.
  void defineWithArgs(std::string name, std::string description, std::function<void(const std::string &)> fn) {
    std::function<void(const std::string &)> with_args = fn;
    define(name, std::move(description), [fn = std::move(fn)] { fn(std::string()); });
    arg_commands_[std::move(name)] = std::move(with_args);
  }

  // Whether the command takes arguments (defineWithArgs()).
  bool acceptsArgs(const std::string & name) const { return arg_commands_.count(name) > 0; }

  // A longer description than the one-liner, for "help <command>".
  void setDetail(const std::string & name, std::string text) { details_[name] = std::move(text); }
  const std::string & detail(const std::string & name) const {
    static const std::string kNone;
    auto it = details_.find(name);
    return it == details_.end() ? kNone : it->second;
  }

  // Runs `name` with `args`; false when there is no such command or it takes
  // none and `args` is not empty.
  bool execute(const std::string & name, const std::string & args) const {
    if (auto it = arg_commands_.find(name); it != arg_commands_.end()) {
      it->second(args);
      return true;
    }
    return args.empty() && execute(name);
  }

  // What define() was told the command does; "" when it was not told.
  const std::string & description(const std::string & name) const {
    static const std::string kNone;
    auto it = descriptions_.find(name);
    return it == descriptions_.end() ? kNone : it->second;
  }

  // Every defined name, sorted.
  std::vector<std::string> names() const {
    std::vector<std::string> out = matching("");
    std::sort(out.begin(), out.end());
    return out;
  }

  bool execute(const std::string & name) const {
    auto it = commands_.find(name);
    if (it == commands_.end()) return false;
    it->second();
    return true;
  }

  bool has(const std::string & name) const {
    return commands_.count(name) > 0;
  }

  // The inverse of define() - removes `name` from both commands_ and every
  // prefixes_ entry it was indexed under, so it stops being executable,
  // M-x-completable, or (via has()) reported as defined at all. A no-op if
  // `name` was never defined. Needed for commands whose whole set can
  // shrink at runtime (e.g. one command per open buffer)
  // - define() alone can add/overwrite but never retract one.
  void undefine(const std::string & name) {
    if (commands_.erase(name) == 0) return;
    descriptions_.erase(name);
    labels_.erase(name);
    details_.erase(name);
    arg_commands_.erase(name);
    builtins_.erase(name);
    for (size_t len = 0; len <= name.size(); len++) {
      auto it = prefixes_.find(name.substr(0, len));
      if (it == prefixes_.end()) continue;
      auto & matches = it->second;
      matches.erase(std::remove(matches.begin(), matches.end(), name), matches.end());
      if (matches.empty()) prefixes_.erase(it);
    }
  }

  // Every defined name starting with `prefix` - the read-only counterpart
  // to execute(), used by M-x's autocomplete rather than to run anything.
  const std::vector<std::string> & matching(const std::string & prefix) const {
    static const std::vector<std::string> kEmpty;
    auto it = prefixes_.find(prefix);
    return it == prefixes_.end() ? kEmpty : it->second;
  }

 private:
  std::unordered_map<std::string, std::function<void()>> commands_;
  std::unordered_map<std::string, std::vector<std::string>> prefixes_;
  std::unordered_map<std::string, std::string> descriptions_, labels_;
  std::unordered_map<std::string, std::string> details_;
  std::unordered_set<std::string> builtins_;
  std::unordered_map<std::string, std::function<void(const std::string &)>> arg_commands_;
};

}  // namespace cellui
