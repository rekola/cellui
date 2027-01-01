#pragma once

#include <cellui/term/KittyImages.h>

#include <chrono>
#include <cstddef>
#include <string>
#include <sys/types.h>
#include <termios.h>

// Writing to the terminal of the process's one session, and putting it back as it was from wherever the process ends: a
// signal's handler on any thread, exit(), or the session itself. A restoration from a handler and a write on another thread
// agree through two flags, so that it never lands inside what a write() is handing over, and nothing is written after it.
namespace cellui::term::restoration {

// Whether a session has the terminal.
bool active();
void begin(int fd, int wake_fd, const termios & saved, const KittyImageRegistry * images, bool signal_handlers);
// The bytes that undo the session's modes.
void setSequence(const std::string & sequence);
// The handlers go. False when a restoration came first.
bool end();
// The line discipline as it was; now() does it by itself.
void restoreModes(int fd);
// Restores at once, as a handler does. Async-signal-safe.
void now() noexcept;

// What the handlers of SIGWINCH and SIGCONT noted since the last call.
bool takeResized();
bool takeContinued();

// write() with the termination signals blocked. -1 with errno EIO once the terminal was restored.
ssize_t write(int fd, const char * bytes, size_t size);
// Writes all of it, for as long as the terminal is there. `cut`: what was written last may have ended inside a sequence.
void writeBlocking(int fd, const std::string & bytes, bool cut = false);

}  // namespace cellui::term::restoration
