#include <cellui/gtk/GlibEventLoop.h>

#include "PollReady.h"

#include <glib.h>

#include <algorithm>
#include <utility>

namespace cellui::gtk {

// The steps of g_main_context_iteration(), with our descriptors after the context's own in one poll, and the last of them, its
// dispatch, in serve().
void GlibEventLoop::wait(std::span<Wait> waits, int timeout_ms) {
  found_ = false;
  GMainContext * context = g_main_context_default();
  if (!g_main_context_acquire(context)) return;
  int priority = 0;
  g_main_context_prepare(context, &priority);
  std::vector<GPollFD> polled(8);
  int own_timeout = -1, count = 0;
  while ((count = g_main_context_query(context, priority, &own_timeout, polled.data(), static_cast<int>(polled.size()))) > static_cast<int>(polled.size()))
    polled.resize(static_cast<size_t>(count));
  polled.resize(static_cast<size_t>(count));
  for (const Wait & w : waits) polled.push_back({ w.handle, static_cast<gushort>(pollEvents(w.wanted)), 0 });
  if (own_timeout >= 0) timeout_ms = timeout_ms < 0 ? own_timeout : std::min(timeout_ms, own_timeout);
  const GPollFunc poll = g_main_context_get_poll_func(context);
  const int found = poll(polled.data(), static_cast<guint>(polled.size()), timeout_ms);
  if (found < 0) {
    for (GPollFD & p : polled) p.revents = 0;
  }
  for (size_t i = 0; i < waits.size(); i++) waits[i].ready = pollReady(static_cast<short>(polled[static_cast<size_t>(count) + i].revents));
  found_ = g_main_context_check(context, priority, polled.data(), count) != 0;
  g_main_context_release(context);
}

bool GlibEventLoop::serve() {
  GMainContext * context = g_main_context_default();
  // Taken first: a callback may run the loop.
  if (!std::exchange(found_, false) || !g_main_context_acquire(context)) return false;
  g_main_context_dispatch(context);
  g_main_context_release(context);
  return true;
}

}  // namespace cellui::gtk
