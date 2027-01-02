#pragma once

#include <cellui/CellArea.h>
#include <cellui/LinkStatus.h>

#include <optional>
#include <string>
#include <variant>

namespace cellui {

// What an application asks of its display, as values (Backend::send()): each is a message with no answer. What comes of
// one is an event.
struct SetClipboardText { std::string text; };
struct SetFullscreen { bool on; };
struct SetNativeSelection { bool on; };
// Where a press is the application's even while the display selects text itself (ModalDialog::pointerControl()).
struct SetSelectionExclusion { CellArea area; };
struct SetPointerDetail { bool hover, shapes; };
struct SetQualityPin { std::optional<QualityLevel> pin; };
struct SetCadencePin { std::optional<CadenceDivisor> pin; };
struct ClearComposition { };
struct ReleaseCapsLock { };
struct RedrawScreen { };
struct ForgetRenderingCosts { };

using BackendRequest = std::variant<SetClipboardText, SetFullscreen, SetNativeSelection, SetSelectionExclusion, SetPointerDetail, SetQualityPin, SetCadencePin,
                                    ClearComposition, ReleaseCapsLock, RedrawScreen, ForgetRenderingCosts>;

// Whether a request is about how frames are made, and so for the thread that makes them.
inline bool aboutFrames(const BackendRequest & request) {
  return std::holds_alternative<SetQualityPin>(request) || std::holds_alternative<SetCadencePin>(request) ||
         std::holds_alternative<RedrawScreen>(request) || std::holds_alternative<ForgetRenderingCosts>(request);
}

}  // namespace cellui
