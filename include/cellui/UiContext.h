#pragma once

#include <cellui/Command.h>
#include <cellui/KeymapProfile.h>
#include <cellui/UiClock.h>

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>
#include <utility>
#include <unordered_set>

namespace cellui {

class Reader;
class Plane;

struct CommandText { std::string label, description; };

// Display-wide UI-thread services. A widget may use this context without
// a drawing surface (for example a headless command handler).
class UiContext {
 public:
  explicit UiContext(std::shared_ptr<void> app_context = {}) : app_context_(std::move(app_context)) {}
  const std::shared_ptr<void> & appContext() const { return app_context_; }
  void setAppContext(std::shared_ptr<void> context) { app_context_ = std::move(context); }

  KeymapProfile keymapProfile() const { return keymap_profile_; }
  void setKeymapProfile(KeymapProfile profile) { keymap_profile_ = profile; }
  void setCommandInvoker(std::function<bool(const Command &)> invoke) { invoke_ = std::move(invoke); }
  void setCommandBindingProvider(std::function<std::string(const Command &)> binding) { binding_ = std::move(binding); }
  bool invokeCommand(const Command & command) const {
    // The command can destroy its caller or replace the host.
    auto invoke = invoke_;
    return !command.empty() && invoke && invoke(command);
  }
  std::string bindingFor(const Command & command) const {
    auto binding = binding_;
    return !command.empty() && binding ? binding(command) : std::string{};
  }

  // How a widget opens a list to choose from: it returns the index chosen, or -1, once the list is closed. The list
  // opens under the screen cell (row, col), its right edge at that column. -1 where the display cannot.
  using MenuChooser = std::function<int(const std::vector<std::string> & options, int selected, int row, int col)>;
  void setMenuChooser(MenuChooser chooser) { chooser_ = std::move(chooser); }
  int chooseFromMenu(const std::vector<std::string> & options, int selected, int row, int col) const {
    auto chooser = chooser_;
    return chooser ? chooser(options, selected, row, col) : -1;
  }

  // How a widget asks for values it has no room to show or no other way to set: a small form with a field for each, opened
  // over everything. It returns the texts as accepted, or none when it was cancelled or the display cannot.
  struct FormEntry {
    std::string label, text;
    std::function<std::string(const std::string &)> check;  // what is wrong with a text, empty for nothing
  };
  using FormAsker = std::function<std::optional<std::vector<std::string>>(const std::string & title, const std::vector<FormEntry> & entries)>;
  void setFormAsker(FormAsker asker) { asker_ = std::move(asker); }
  std::optional<std::vector<std::string>> askForm(const std::string & title, const std::vector<FormEntry> & entries) const {
    auto asker = asker_;
    return asker ? asker(title, entries) : std::nullopt;
  }

  void setCommandTextProvider(std::function<CommandText(const Command &)> provider) { command_text_ = std::move(provider); }
  CommandText commandText(const Command & command) const {
    auto provider = command_text_;
    return !command.empty() && provider ? provider(command) : CommandText{};
  }

  // The display's UI time (see UiClock.h); the real clock unless a test or a host sets another.
  UiClock::Clock::time_point now() const { return clock_->now(); }
  const std::shared_ptr<UiClock> & clock() const { return clock_; }
  void setClock(std::shared_ptr<UiClock> clock) { clock_ = clock ? std::move(clock) : std::make_shared<UiClock>(); }

  bool insertIntoReader(const std::string & text);
  bool readerActive() const { return active_reader_ != nullptr; }
  // As insertIntoReader(), for what an input method is composing.
  bool composeInReader(const std::string & text, int start, int length);
  bool readerComposing() const;

 private:
  friend class Reader;
  Reader * active_reader_ = nullptr;
  std::unordered_set<const Plane *> reader_hosts_;
  KeymapProfile keymap_profile_ = KeymapProfile::TERMINAL;
  std::shared_ptr<void> app_context_;
  std::shared_ptr<UiClock> clock_ = std::make_shared<UiClock>();
  std::function<bool(const Command &)> invoke_;
  MenuChooser chooser_;
  FormAsker asker_;
  std::function<CommandText(const Command &)> command_text_;
  std::function<std::string(const Command &)> binding_;
};

}  // namespace cellui
