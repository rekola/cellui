// Linux only. One SDL event pump, one presenter. No cellui headers or libraries.
#include <SDL3/SDL.h>
#include <wayland-client.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/extensions/XShm.h>
#include <sys/eventfd.h>
#include <sys/timerfd.h>
#include <sys/mman.h>
#include <sys/shm.h>
#include <poll.h>
#include <unistd.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <format>
#include <iostream>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <thread>
#include <vector>

namespace {
using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;
using Pixel = uint32_t;
double ms(Clock::duration d) { return std::chrono::duration<double, std::milli>(d).count(); }
void check(bool ok, const char *what) {
  if (!ok) {
    fprintf(stderr, "%s: errno=%d SDL=%s\n", what, errno, SDL_GetError());
    std::abort();
  }
}

// Single writer per trace. No output or allocation in the measured sections.
struct Trace {
  struct Sample { const char *kind; int64_t end, duration; int generation; Uint32 event; };
  std::vector<Sample> samples;
  int generation = 0;
  bool enabled;
  explicit Trace(bool on) : enabled(on) {
    if (enabled) samples.reserve(250000);
  }
  static int64_t now() {
    timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000000000LL + ts.tv_nsec;
  }
  int64_t begin() const { return enabled ? now() : 0; }
  void mark(const char *kind, int64_t start = 0, Uint32 event = 0) {
    if (!enabled) return;
    auto end = now();
    check(samples.size() < samples.capacity(), "trace full");
    samples.push_back({kind, end, start ? end-start : 0, generation, event});
  }
  void readDisplay(wl_display *display) {
    auto start = begin();
    int result = wl_display_read_events(display);
    mark("read", start);
    check(result == 0, "read");
  }
  void dump(const char *thread) const {
    for (auto &s : samples) {
      if (s.event || !strcmp(s.kind, "sdl")) {
        std::cout << std::format("call,{},{},{},{}\n", s.end, s.duration, s.generation, s.event);
        continue;
      }
      std::cout << std::format("trace,{},{},{},{},{}\n", thread, s.kind, s.end, s.duration, s.generation);
    }
  }
};

struct Scene {
  int w = 0, h = 0, generation = 0, expose = 0, serial = 0;
  bool hidden = false;
};

// Seven segments, including a separate multiplication sign for the size.
void paint(Pixel *p, const Scene &s, int frame, int w, int h, bool deep) {
  char label[80];
  snprintf(label, sizeof label, "%d %dx%d %d", frame, s.w, s.h, s.serial);
  const Pixel white = deep ? 0x3fffffff : 0xffffff;
  for (int y = 0; y < h; ++y) {
    for (int x = 0; x < w; ++x) {
      bool lit = !x || !y || x == s.w-1 || y == s.h-1;
      int i = x/18, a = x%18/2, b = y/2-4;
      if (i < int(strlen(label)) && b >= 0 && b <= 12) {
        char c = label[i];
        if (c == 'x') lit |= a >= 1 && a <= 7 && (b == a+2 || b == 10-a);
        if (c >= '0' && c <= '9' && a >= 1 && a <= 7) {
          static constexpr int masks[] = {63,6,91,79,102,109,125,7,127,111};
          int bit = b == 0 ? 1 : b == 6 ? 64 : b == 12 ? 8 :
                    a == 1 ? (b < 6 ? 32 : 16) : a == 7 ? (b < 6 ? 2 : 4) : 0;
          lit |= (masks[c-'0'] & bit) != 0;
        }
      }
      p[y*s.w+x] = lit ? white : 0x143050;
    }
  }
}

struct Trial {
  int number, target;
  bool unlocked = getenv("UNLOCKED"), slow = getenv("SLOW"), quarter = getenv("QUARTER");
  bool diagnostic = number == 2 && getenv("DIAG_MS");
  bool redraw = diagnostic && getenv("DIAG_REDRAW");
  bool progress = redraw && getenv("DIAG_PROGRESS");
  bool sliced = progress && getenv("DIAG_SLICED");
  // A hint to interrupt work only. The locked generation check still governs attachment.
  std::atomic<int> requested{0};
  bool detail = diagnostic && getenv("DIAG_CALLS");
  Trace app{diagnostic}, worker{diagnostic};
  int delayMs = diagnostic ? atoi(getenv("DIAG_MS")) : slow ? 100 : 0;
  wl_display *display = nullptr;
  wl_surface *surface = nullptr;
  Window xid = 0;
  int wake = eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
  std::mutex lock;
  Scene scene;
  std::atomic<bool> stop{false};
  std::atomic<int> frames{0}, stage{0};
  std::vector<double> times;
  double longest = 0;
  int held = -1, peak = 0, dropped = 0;
  Trial(int n, int count) : number(n), target(count) { check(wake >= 0, "eventfd"); }
  ~Trial() { close(wake); }
  void notify() {
    check(eventfd_write(wake, 1) == 0 || errno == EAGAIN, "notify");
  }
  void drain() {
    eventfd_t value;
    eventfd_read(wake, &value);
  }
  void hold(int point) {
    if (number != 4 || frames % 4 != point || held == frames) return;
    held = frames;
    stage = point+1;
    std::this_thread::sleep_for(50ms);
  }
  void record(Clock::time_point start, const Scene &s) {
    if (number == 6) times.push_back(ms(Clock::now()-start));
    ++frames;
    if (number == 4 || number == 8 || number == 7 || getenv("TRACE"))
      printf("%lld frame=%d scene=%d size=%dx%d\n", (long long)Clock::now().time_since_epoch().count(),
             frames.load(), s.serial, s.w, s.h);
  }
};

struct Image {
  Pixel *data = nullptr;
  size_t bytes = 0;
  int w = 0, h = 0;
  bool busy = false;
  wl_buffer *buffer = nullptr;
  XImage *image = nullptr;
  XShmSegmentInfo segment{};
  void clear(Display *x) {
    if (buffer) {
      wl_buffer_destroy(buffer);
      munmap(data, bytes);
    }
    if (image) {
      if (segment.shmaddr) {
        XShmDetach(x, &segment);
        shmdt(segment.shmaddr);
        image->data = nullptr;
      }
      XDestroyImage(image);
    }
    *this = {};
  }
  void makeWayland(wl_shm *shm) {
    int fd = memfd_create("trial", MFD_CLOEXEC);
    check(fd >= 0 && ftruncate(fd, off_t(bytes)) == 0, "memfd");
    data = static_cast<Pixel *>(mmap(nullptr, bytes, PROT_READ|PROT_WRITE, MAP_SHARED, fd, 0));
    check(data != MAP_FAILED, "mmap");
    auto pool = wl_shm_create_pool(shm, fd, int(bytes));
    close(fd);
    buffer = wl_shm_pool_create_buffer(pool, 0, w, h, w*4, WL_SHM_FORMAT_XRGB8888);
    wl_shm_pool_destroy(pool);
    static const wl_buffer_listener listener{
      [](void *p, wl_buffer *) { static_cast<Image *>(p)->busy = false; }
    };
    wl_buffer_add_listener(buffer, &listener, this);
  }
  void makeX(Display *x, XWindowAttributes &attr, bool shared) {
    auto depth = unsigned(attr.depth);
    if (shared) {
      image = XShmCreateImage(x, attr.visual, depth, ZPixmap, nullptr, &segment, unsigned(w), unsigned(h));
      segment.shmid = shmget(IPC_PRIVATE, bytes, IPC_CREAT|0600);
      check(segment.shmid >= 0, "shmget");
      segment.shmaddr = static_cast<char *>(shmat(segment.shmid, nullptr, 0));
      check(segment.shmaddr != reinterpret_cast<char *>(-1), "shmat");
      image->data = segment.shmaddr;
      check(XShmAttach(x, &segment), "XShmAttach");
      XSync(x, False);
      shmctl(segment.shmid, IPC_RMID, nullptr);
    } else {
      image = XCreateImage(x, attr.visual, depth, ZPixmap, 0, static_cast<char *>(malloc(bytes)),
                           unsigned(w), unsigned(h), 32, 0);
    }
    check(image && image->data && image->bytes_per_line == w*4 && image->bits_per_pixel == 32, "XImage");
    data = reinterpret_cast<Pixel *>(image->data);
  }
};

struct Worker {
  Trial &t;
  wl_event_queue *queue = nullptr;
  wl_registry *registry = nullptr;
  wl_shm *shm = nullptr;
  wl_surface *surface = nullptr;
  wl_callback *callback = nullptr;
  Display *x = nullptr;
  XWindowAttributes attr{};
  GC gc = nullptr;
  bool shared = false;
  Image slots[3];

  explicit Worker(Trial &trial) : t(trial) {
    if (!t.display) {
      x = XOpenDisplay(nullptr);
      check(x && XGetWindowAttributes(x, t.xid, &attr), "X window");
      gc = XCreateGC(x, t.xid, 0, nullptr);
      shared = !getenv("PLAIN") && XShmQueryExtension(x);
      printf("X11 depth=%d shm=%d\n", attr.depth, shared);
      return;
    }
    queue = wl_display_create_queue(t.display);
    auto wrapper = static_cast<wl_display *>(wl_proxy_create_wrapper(t.display));
    wl_proxy_set_queue(reinterpret_cast<wl_proxy *>(wrapper), queue);
    registry = wl_display_get_registry(wrapper);
    wl_proxy_wrapper_destroy(wrapper);
    static const wl_registry_listener globals{
      [](void *p, wl_registry *r, uint32_t id, const char *name, uint32_t) {
        if (!strcmp(name, "wl_shm"))
          static_cast<Worker *>(p)->shm = static_cast<wl_shm *>(wl_registry_bind(r,id,&wl_shm_interface,1));
      }, [](void *, wl_registry *, uint32_t) {}
    };
    wl_registry_add_listener(registry, &globals, this);
    check(wl_display_roundtrip_queue(t.display, queue) >= 0 && shm, "wl_shm");
    surface = static_cast<wl_surface *>(wl_proxy_create_wrapper(t.surface));
    wl_proxy_set_queue(reinterpret_cast<wl_proxy *>(surface), queue);
  }
  ~Worker() {
    for (auto &slot : slots) slot.clear(x);
    if (x) {
      XFreeGC(x, gc);
      XCloseDisplay(x);
    } else {
      if (callback) wl_callback_destroy(callback);
      wl_proxy_wrapper_destroy(surface);
      wl_shm_destroy(shm);
      wl_registry_destroy(registry);
      wl_event_queue_destroy(queue);
    }
  }

  void wait() {
    pollfd fds[] = {{t.wake, POLLIN, 0}, {-1, POLLIN, 0}};
    if (!x) {
      if (wl_display_prepare_read_queue(t.display, queue) != 0) return;
      fds[1].fd = wl_display_get_fd(t.display);
      if (wl_display_flush(t.display) < 0 && errno == EAGAIN) fds[1].events |= POLLOUT;
    }
    auto start = t.worker.begin();
    int result = poll(fds, 2, -1);
    t.worker.mark("poll", start);
    if (!x) {
      if (result > 0 && (fds[1].revents & POLLIN)) t.worker.readDisplay(t.display);
      else wl_display_cancel_read(t.display);
    }
    if (result > 0 && fds[0].revents) t.drain();
  }

  Image *available(const Scene &s) {
    Image *free = nullptr;
    for (auto &slot : slots) {
      if (slot.busy) continue;
      if (slot.w != s.w || slot.h != s.h) slot.clear(x);
      if (!free || slot.data) free = &slot;
    }
    return free;
  }

  void run() {
    Scene last;
    // The serial is the trial's only size-independent scene content. Retain
    // that completed result, never a pointer into a released or busy buffer.
    bool retry = false;
    int completed = 0;
    int pending = 0, remaining = 0;
    bool paused = false;
    while (!t.stop) {
      if (!x) check(wl_display_dispatch_queue_pending(t.display, queue) >= 0, "dispatch");
      Scene s;
      {
        auto start = t.worker.begin();
        std::lock_guard guard(t.lock);
        t.worker.generation = t.scene.generation;
        t.worker.mark("snapshot_lock", start);
        s = t.scene;
      }
      bool forced = s.generation != last.generation || s.expose != last.expose;
      Image *slot = available(s);
      if (!slot || s.hidden || !s.w || !s.h || (t.target && t.frames >= t.target) ||
          (!forced && (callback || s.serial == last.serial))) {
        wait();
        continue;
      }
      // Model interruptible, size-independent work. Finish the first scene
      // before using it. Keep only the in-flight value and the latest request.
      if (t.progress && !retry) {
        if (!remaining) {
          pending = s.serial;
          paused = false;
          remaining = t.delayMs;
        }
        while (remaining && !t.stop) {
          int slice = std::min(remaining, 2);
          std::this_thread::sleep_for(std::chrono::milliseconds(slice));
          remaining -= slice;
          // Bound interruptions so resize requests cannot monopolize the worker.
          if (t.sliced && !paused && remaining && remaining <= t.delayMs/2 &&
              completed && t.requested.load() != s.generation) {
            retry = true;
            paused = true;
            t.worker.mark("pause");
            break;
          }
        }
        if (retry || t.stop) continue;
        s.serial = completed = pending;
      }
      if (retry) s.serial = completed;
      t.hold(0);
      bool fresh = !slot->data;
      if (fresh) {
        slot->w = s.w;
        slot->h = s.h;
        slot->bytes = size_t(s.w)*size_t(s.h)*4;
        if (x) slot->makeX(x, attr, shared);
        else slot->makeWayland(shm);
        int count = 0;
        for (auto &i : slots) count += i.data != nullptr;
        t.peak = std::max(t.peak, count);
      }
      t.hold(1);
      bool part = t.quarter && !forced;
      int w = part ? s.w/2 : s.w, h = part ? s.h/2 : s.h;
      paint(slot->data, s, t.frames+1, fresh ? s.w : w, fresh ? s.h : h, attr.depth == 30);
      // In the experimental arm only, model the delay as reusable work.
      // Every retry still pays for allocation and a full current-size paint.
      if (t.delayMs && !retry && !t.progress) std::this_thread::sleep_for(std::chrono::milliseconds(t.delayMs));
      t.hold(2);
      if (!t.unlocked) t.hold(3);
      auto start = Clock::now();
      auto locking = t.worker.begin();
      std::unique_lock guard(t.lock);
      t.worker.mark("commit_lock", locking);
      if (t.stop || t.scene.hidden || s.generation != t.scene.generation ||
          (t.number == 8 && s.serial != t.scene.serial)) {
        if (!t.stop && s.generation != t.scene.generation) t.worker.mark("stale");
        // A stale interim repaint must also resume the pending work.
        retry = t.redraw && !remaining && !t.stop && !t.scene.hidden && s.generation != t.scene.generation;
        completed = s.serial;
        ++t.dropped;
        continue;
      }
      if (x) {
        guard.unlock();
        if (shared) check(XShmPutImage(x,t.xid,gc,slot->image,0,0,0,0,unsigned(w),unsigned(h),False), "put");
        else XPutImage(x,t.xid,gc,slot->image,0,0,0,0,unsigned(w),unsigned(h));
        XSync(x, False);
      } else {
        if (t.unlocked) guard.unlock();
        if (t.unlocked) t.hold(3);
        if (callback) wl_callback_destroy(callback);
        slot->busy = true;
        wl_surface_attach(surface, slot->buffer, 0, 0);
        wl_surface_damage_buffer(surface, 0, 0, w, h);
        callback = wl_surface_frame(surface);
        static const wl_callback_listener done{
          [](void *p, wl_callback *cb, uint32_t) {
            wl_callback_destroy(cb);
            static_cast<Worker *>(p)->callback = nullptr;
          }
        };
        wl_callback_add_listener(callback, &done, this);
        wl_surface_commit(surface);
        t.worker.mark("commit");
        if (retry) t.worker.mark("redraw");
        if (t.progress && s.serial != last.serial) t.worker.mark("advance");
        if (t.progress && s.serial == t.scene.serial) t.worker.mark("current");
        retry = false;
        if (guard.owns_lock()) guard.unlock();
      }
      t.record(start, s);
      last = s;
      if (!x) check(wl_display_flush(t.display) >= 0 || errno == EAGAIN, "flush");
    }
  }
};

double cpu() {
  timespec ts{};
  clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts);
  return double(ts.tv_sec)*1000 + double(ts.tv_nsec)/1e6;
}

bool run(int n, int w, int h, int target, int seconds) {
  Trial t(n, target);
  auto window = SDL_CreateWindow("Worker trial", w,h, SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY);
  check(window && SDL_SyncWindow(window), "open");
  bool scripted = t.detail && getenv("DIAG_SCRIPTED");
  if (t.detail && !scripted && !getenv("DIAG_INVALIDATE")) {
    // Use the same client-side grip with and without libdecor on GNOME.
    check(SDL_SetWindowHitTest(window, [](SDL_Window *win, const SDL_Point *p, void *) {
      int width, height;
      if (SDL_GetWindowSize(win, &width, &height) &&
          p->x >= width-64 && p->y >= height-64) return SDL_HITTEST_RESIZE_BOTTOMRIGHT;
      return SDL_HITTEST_NORMAL;
    }, nullptr), "resize grip");
  }
  auto props = SDL_GetWindowProperties(window);
  t.display = static_cast<wl_display *>(SDL_GetPointerProperty(props, SDL_PROP_WINDOW_WAYLAND_DISPLAY_POINTER,nullptr));
  t.surface = static_cast<wl_surface *>(SDL_GetPointerProperty(props, SDL_PROP_WINDOW_WAYLAND_SURFACE_POINTER,nullptr));
  t.xid = Window(SDL_GetNumberProperty(props, SDL_PROP_WINDOW_X11_WINDOW_NUMBER,0));
  check(n == 5 ? t.xid != 0 : n < 5 ? t.surface != nullptr : t.surface || t.xid, "wrong driver");
  auto xd = static_cast<Display *>(SDL_GetPointerProperty(props, SDL_PROP_WINDOW_X11_DISPLAY_POINTER,nullptr));
  if (xd) XSync(xd, False);
  bool baseline = getenv("BASELINE");
  bool guardInput = (n == 1 || n == 5) && getenv("INPUT_GUARD");
  bool focused = false;
  bool titled = false, quit = false, quickActions = getenv("SMOKE");
  auto start = Clock::now(), next = start, action = start+1s;
  int changes = 0, events = 0, ticks = 0;
  double pump = 0, cost = cpu();
  std::thread worker;
  if (baseline) t.target = 1; // Map a static Wayland window so it can get focus.
  // Absolute deadlines keep every missed expiration visible after a stall.
  int timer = -1;
  int64_t deadline = 0;
  constexpr long period = 10000000;
  if (t.diagnostic) {
    check(!baseline && !quickActions && !t.unlocked, "incompatible diagnostic options");
    timer = timerfd_create(CLOCK_MONOTONIC, TFD_CLOEXEC | TFD_NONBLOCK);
    deadline = Trace::now() + period;
    itimerspec spec{{0, period}, {deadline/1000000000, deadline%1000000000}};
    check(timerfd_settime(timer, TFD_TIMER_ABSTIME, &spec, nullptr) == 0, "timer");
  }
  worker = std::thread([&] { Worker(t).run(); });
  for (;;) {
    auto now = Clock::now();
    if (timer >= 0) {
      uint64_t count;
      if (read(timer, &count, sizeof count) == sizeof count) {
        for (; count; --count, deadline += period) t.app.mark("fd", deadline);
      } else check(errno == EAGAIN || errno == EINTR, "timer read");
    }
    if (guardInput) {
      // The input driver owns the write end. On cancellation take the normal
      // shutdown path, including the worker join, and skip further windows.
      pollfd control{STDIN_FILENO, POLLIN, 0};
      if (poll(&control, 1, 0) > 0) {
        puts("input driver disconnected");
        quit = true;
      }
    }
    if (quit || (target && t.frames >= target) || now-start >= std::chrono::seconds(seconds)) break;
    auto elapsed = now-start;
    bool animate = n != 7 || elapsed < 1s || elapsed >= 62s;
    if (n == 3 && elapsed > 61s && elapsed < 66s) animate = false;
    bool tick = animate && now >= next;
    auto locking = t.app.begin();
    std::unique_lock guard(t.lock);
    t.app.mark("lock", locking);
    t.longest = std::max(t.longest, ms(Clock::now()-now));
    auto &s = t.scene;
    bool changed = false;
    SDL_Event e;
    double before = n == 6 ? cpu() : 0;
    if (scripted && tick && elapsed < 10s) {
      // A triangle wave gives both arms the same requests without a native grip.
      int offset = std::abs(ticks % 120 - 60);
      auto request = Trace::now();
      check(SDL_SetWindowSize(window, 900 - 4*offset, 576 - 2*offset), "scripted size");
      t.app.mark("request", request);
    }
    auto pumping = t.app.begin();
    for (;;) {
      auto started = t.detail ? Trace::now() : 0;
      bool received = SDL_PollEvent(&e);
      if (t.detail) t.app.mark("sdl", started, received ? e.type : 0);
      if (!received) break;
      switch (e.type) {
        case SDL_EVENT_QUIT: case SDL_EVENT_WINDOW_CLOSE_REQUESTED: quit = true; break;
        case SDL_EVENT_WINDOW_EXPOSED: ++s.expose; changed = true; break;
        case SDL_EVENT_WINDOW_HIDDEN: s.hidden = true; ++s.generation; changed = true; break;
        case SDL_EVENT_WINDOW_SHOWN: s.hidden = false; ++s.generation; changed = true; break;
        case SDL_EVENT_KEY_DOWN: case SDL_EVENT_KEY_UP:
        case SDL_EVENT_MOUSE_BUTTON_DOWN: case SDL_EVENT_MOUSE_BUTTON_UP: case SDL_EVENT_MOUSE_MOTION:
          ++events;
          if (t.diagnostic) {
            auto stamp = SDL_GetTicksNS();
            bool key = e.type == SDL_EVENT_KEY_DOWN || e.type == SDL_EVENT_KEY_UP;
            if (e.common.timestamp && stamp >= e.common.timestamp)
              t.app.mark(key ? "key" : "pointer", Trace::now()-int64_t(stamp-e.common.timestamp));
            else t.app.mark("invalid_timestamp");
            break;
          }
          printf("input %llu %u %d\n", (unsigned long long)std::chrono::duration_cast<std::chrono::nanoseconds>(
                 Clock::now().time_since_epoch()).count(), e.type,
                 e.type == SDL_EVENT_KEY_DOWN || e.type == SDL_EVENT_KEY_UP ? int(e.key.scancode) : 0);
          break;
      }
    }
    t.app.mark("pump", pumping);
    if (guardInput) {
      bool ready = SDL_GetKeyboardFocus() == window && SDL_GetMouseFocus() == window;
      if (ready != focused) {
        printf("focus %d\n", int(ready));
        focused = ready;
      }
    }
    if (n == 6) pump += cpu()-before;
    if (n == 4 && t.stage.exchange(0)) {
      SDL_SetWindowSize(window, 600 + changes++%200, 400);
      changed = true;
    }
    if (n == 4 && changed) std::this_thread::sleep_for(10ms);
    if (n == 3 && elapsed > 63s && !titled) {
      SDL_SetWindowTitle(window,"Title changed without painting");
      titled = true;
    }
    if ((n == 2 || n == 3 || n == 5) && elapsed >= (quickActions ? 0s : 66s) && now >= action && changes < 1200) {
      switch (changes++%6) {
        case 0: check(SDL_MaximizeWindow(window),"maximize"); break;
        case 1: check(SDL_RestoreWindow(window),"restore"); break;
        case 2: check(SDL_SetWindowFullscreen(window,true),"fullscreen"); break;
        case 3: check(SDL_SetWindowFullscreen(window,false),"leave fullscreen"); break;
        case 4: s.hidden = true; ++s.generation; changed = true; check(SDL_HideWindow(window),"hide"); break;
        case 5: check(SDL_ShowWindow(window),"show"); break;
      }
      action = now+150ms;
    }
    if (n == 7 && elapsed >= 62s && changes == 0) { SDL_MinimizeWindow(window); ++changes; }
    if (n == 7 && elapsed >= 122s && changes == 1) { SDL_RestoreWindow(window); ++changes; }
    if (n == 7 && elapsed >= 246s && changes == 2) {
      s.hidden = true;
      ++s.generation;
      SDL_HideWindow(window);
      SDL_SetWindowSize(window, 640,480);
      ++changes;
    }
    if (n == 7 && elapsed >= 248s && changes == 3) { SDL_ShowWindow(window); ++changes; }
    if (n == 7 && elapsed >= 252s && changes == 4) {
      s.hidden = true;
      ++s.generation;
      SDL_HideWindow(window);
      ++changes;
    }
    int pw, ph;
    check(SDL_GetWindowSizeInPixels(window,&pw,&ph), "size");
    if (n == 8 && elapsed >= 3s) {
      int index = std::min(1000, int(ms(elapsed-3s)/9)+1);
      while (changes < index) {
        ++changes;
        ++s.serial;
        s.w = changes == 1000 ? pw : 500 + changes%400;
        s.h = changes == 1000 ? ph : 300 + changes/400;
        ++s.generation;
        guard.unlock();
        t.notify();
        guard.lock();
      }
      pw = s.w;
      ph = s.h;
    }
    if (pw != s.w || ph != s.h) {
      s.w = pw;
      s.h = ph;
      ++s.generation;
      changed = true;
    }
    // Kiosk Weston fixes the window size. Exercise rejection without faking pixel sizes.
    if (t.diagnostic && getenv("DIAG_INVALIDATE") && tick && elapsed < std::chrono::seconds(seconds-1))
      ++s.generation;
    if (t.app.generation != s.generation) {
      if (t.progress) t.requested.store(s.generation);
      t.app.generation = s.generation;
      t.app.mark("generation");
    }
    if (tick) {
      // Stop producing scenes at the end of the drag to test convergence.
      bool settled = t.progress && elapsed >= std::chrono::seconds(seconds-(scripted ? 2 : 1));
      if (!settled && (n != 8 || elapsed < 3s)) {
        ++s.serial;
        changed = true;
        if (t.progress) t.app.mark("scene");
      }
      ++ticks;
      next = start + std::chrono::nanoseconds((int64_t(ms(elapsed)*60/1000)+1)*1000000000LL/60);
    }
    guard.unlock();
    if (changed && (!baseline || !t.frames)) t.notify();
    int delay = animate ? std::clamp(1+int(ms(next-Clock::now())),1,17) : (n == 7 ? std::max(1,int(ms(62s-elapsed))) : 100);
    if (n == 7 && elapsed >= 1s && elapsed < 62s) delay = std::min(delay, std::max(1, int(ms(std::chrono::seconds(seconds)-elapsed))));
    if (n == 8 && changes < 1000) delay = std::min(delay, 8);
    if (t.display) {
      if (wl_display_prepare_read(t.display) != 0) continue;
      wl_display_flush(t.display);
      pollfd fds[] = {{wl_display_get_fd(t.display),POLLIN,0}, {timer,POLLIN,0}};
      auto polling = t.app.begin();
      int ready = poll(fds, timer >= 0 ? 2 : 1, delay);
      t.app.mark("poll", polling);
      if (ready > 0 && (fds[0].revents & POLLIN)) t.app.readDisplay(t.display);
      else wl_display_cancel_read(t.display);
    } else {
      pollfd fd{ConnectionNumber(xd),POLLIN,0};
      poll(&fd,1,delay);
    }
  }
  cost = cpu()-cost;
  auto end = Clock::now();
  t.stop = true;
  t.notify();
  if (worker.joinable()) worker.join();
  if (timer >= 0) close(timer);
  if (guardInput && t.display && quit && !SDL_HideWindow(window))
    fprintf(stderr, "window withdrawal failed: %s\n", SDL_GetError());
  SDL_DestroyWindow(window);
  std::cout << std::format("frames={} ticks={} events={} actions={} slots={} discarded={} main_ms={:.4f} lock_max_ms={:.4f} close_ms={:.2f}\n",
         t.frames.load(), ticks,events,changes,t.peak,t.dropped,cost/std::max(1,baseline?ticks:t.frames.load()),
         t.longest,ms(Clock::now()-end));
  t.app.dump("app");
  t.worker.dump("worker");
  if (t.diagnostic) check(!quit, "early close");
  if (n == 6) std::cout << std::format("pump_ms={:.5f} size={}x{}\n",pump/std::max(1,baseline?ticks:t.frames.load()),t.scene.w,t.scene.h);
  if (!t.times.empty()) {
    std::sort(t.times.begin(), t.times.end());
    std::cout << std::format("worker_ms median={:.4f} p99={:.4f}\n",t.times[t.times.size()/2],t.times[(t.times.size()*99-1)/100]);
  }
  check(baseline || quit || (t.frames && t.frames >= target), "incomplete");
  return !quit;
}
}

int main(int argc, char **argv) {
  if (argc < 2) return 2;
  int n = atoi(argv[1]);
  if (n < 1 || n > 8) return 2;
  setlinebuf(stdout);
  XInitThreads();
  check(SDL_Init(SDL_INIT_VIDEO),"init");
  printf("SDL %d %s\n", SDL_GetVersion(), SDL_GetCurrentVideoDriver());
  bool quick = getenv("SMOKE");
  int seconds = quick ? 3 : n == 6 ? 120 : n == 7 ? 253 : n == 8 ? 16 :
                n == 2 || n == 3 || n == 5 ? 320 : 60;
  if (getenv("SECONDS_LIMIT")) seconds = atoi(getenv("SECONDS_LIMIT"));
  int count = n == 6 && !getenv("BASELINE") ? (quick ? 30 : 1000) : 0;
  if (run(n,900,576,count,seconds) && !quick) {
    if (n == 6) run(n,1917,1008,count,seconds);
    if ((n == 1 || n == 3 || n == 5) && !getenv("BASELINE"))
      for (int i=1; i<100 && run(n,640,480,1,5); ++i) {}
  }
  SDL_Quit();
}
