#include <cellui/term/OutputQueue.h>

#include "Restoration.h"

#include <cerrno>

namespace cellui::term {

bool OutputQueue::flush(int fd) {
  if (empty() || fd < 0) return true;
  bool ok = true;
  while (!empty()) {
    ssize_t n = restoration::write(fd, buffer_.data() + offset_, buffer_.size() - offset_);
    if (n > 0) {
      offset_ += static_cast<size_t>(n);
    } else if (n < 0 && errno == EINTR) {
      continue;
    } else if (n < 0 && errno == EAGAIN) {
      break;
    } else {
      ok = false;
      break;
    }
  }
  if (empty()) {
    buffer_.clear();
    offset_ = 0;
  } else if (offset_ > (1u << 16)) {
    buffer_.erase(0, offset_);
    offset_ = 0;
  }
  return ok;
}

}  // namespace cellui::term
