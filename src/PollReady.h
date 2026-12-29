#pragma once

#include <cellui/EventSource.h>

#include <poll.h>

namespace cellui {

inline short pollEvents(Ready wanted) {
  return static_cast<short>((any(wanted & Ready::READ) ? POLLIN : 0) | (any(wanted & Ready::WRITE) ? POLLOUT : 0));
}

inline Ready pollReady(short revents) {
  Ready ready = Ready::NONE;
  if (revents & POLLIN) ready |= Ready::READ;
  if (revents & POLLOUT) ready |= Ready::WRITE;
  if (revents & POLLHUP) ready |= Ready::HANGUP;
  if (revents & POLLERR) ready |= Ready::FAILED;
  if (revents & POLLNVAL) ready |= Ready::INVALID;
  return ready;
}

}  // namespace cellui
