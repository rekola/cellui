#pragma once

#include <cellui/Backend.h>

#include <memory>
#include <string>

namespace cellui::vulkan {

// The Vulkan backend on a window of its own, what `--ui vulkan` opens. Null, with why in `error`, when it cannot:
// no hardware device that can run the renderer, no display, or (while the window hosts are still to be written)
// a build with no host to show the frames in.
// `may_use_worker`: the caller runs a render worker where Backend::framesOnWorker() says so, as Application does.
std::unique_ptr<cellui::Backend> openBackend(const std::string & title, std::string * error, bool may_use_worker = false);

}  // namespace cellui::vulkan
