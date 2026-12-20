#pragma once

#include <cellui/Command.h>
#include <cellui/KeymapProfile.h>

#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <unordered_set>

namespace cellui {

class Reader;
class Plane;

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

  bool insertIntoReader(const std::string & text);

 private:
  friend class Reader;
  Reader * active_reader_ = nullptr;
  std::unordered_set<const Plane *> reader_hosts_;
  KeymapProfile keymap_profile_ = KeymapProfile::TERMINAL;
  std::shared_ptr<void> app_context_;
  std::function<bool(const Command &)> invoke_;
  std::function<std::string(const Command &)> binding_;
};

}  // namespace cellui
