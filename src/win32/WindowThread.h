#pragma once

#include <cellui/BackendEvent.h>
#include <cellui/EventLoop.h>
#include <cellui/scene/VisualTypes.h>
#include <cellui/win32/Window.h>

#include "WindowState.h"

#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace cellui::win32 {

// The thread that has the window and pumps its messages, and does nothing else: for a drag of the window's edge or an open
// menu Windows runs a loop inside that pump, which then holds up nobody. It waits for no other thread, so another may wait for
// it, as showing a frame can. Input is stamped here, when it is collected. Sizes go out by value, and only the latest counts.
class WindowThread {
 public:
  // The window is hidden until show(). `application` is woken when there are events; `generation` numbers the frame on the
  // screen and is called on the thread. nullptr (with *error set) when Windows gives no window.
  static std::unique_ptr<WindowThread> start(const WindowOptions & options, EventLoop & application, std::function<uint64_t()> generation, std::string * error);
  // Does what was still asked for, and destroys the window.
  ~WindowThread();
  WindowThread(const WindowThread &) = delete;
  WindowThread & operator=(const WindowThread &) = delete;

  HWND hwnd() const { return hwnd_; }
  // Return once it is done; hide() waits for no more than a moment.
  void show();
  void hide();

  // For the application: the events so far, and the window as it was after them.
  std::vector<BackendEvent> take(WindowState & state);
  bool hasEvents() const;

  // For the thread that makes the frames. `loop` is woken when there is something for it; nullptr for the application's alone.
  void setFramesLoop(EventLoop * loop);
  struct FramesNews {
    WindowState state;
    bool exposed = false;  // what the window shows has to be drawn again
  };
  std::optional<FramesNews> takeForFrames();
  // A frame is in the window, so the thread need not fill it any more.
  void frameShown() { frame_shown_ = true; }

  // Requests, from any thread and waited for by none: of each kind the last is done.
  void setClipboardText(const std::string & text);
  void setFullscreen(bool on);
  void setCursors(const std::vector<CursorArea> & cursors);

  bool fullscreen() const;
  MouseCursor shownCursor() const { return shown_cursor_; }

  static LRESULT CALLBACK proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam);

 private:
  WindowThread(const WindowOptions & options, EventLoop & application, std::function<uint64_t()> generation)
    : options_(options), application_(application), generation_(std::move(generation)) { }

  struct Requests {
    std::optional<std::string> clipboard;
    std::optional<bool> fullscreen;
    std::optional<std::vector<CursorArea>> cursors;
  };
  template <class F>
  void ask(F change);

  // All from here to the next comment is called on the thread.
  const char * create();  // what went wrong, or nullptr
  void run();
  void serveRequests();
  LRESULT message(UINT msg, WPARAM wparam, LPARAM lparam);
  void push(BackendEvent event, bool is_move = false);
  // Hands `now_` over where it changed, or the window was exposed, with the events that say so to the application.
  void publish(bool exposed = false);
  void applyTheme();
  void applyClipboard(const std::string & text);
  void applyFullscreen(bool on);
  void dpiChanged(UINT dpi, const RECT * suggested);
  void findOutput(bool force);
  bool keyEvent(WPARAM vk, LPARAM lparam, bool pressed);
  void mouseButton(int button, bool pressed, LPARAM lparam);
  void mouseMove(LPARAM lparam);
  void mouseWheel(bool horizontal, int delta, LPARAM lparam);
  void pasteClipboard();
  void focusChanged(bool focused);
  void updateCursor();
  void cellPosition(int x, int y, float & fy, float & fx) const;
  void cellAt(int x, int y, int & row, int & col) const;

  const WindowOptions options_;
  EventLoop & application_;
  const std::function<uint64_t()> generation_;
  HWND hwnd_ = nullptr;  // not changed once start() has returned
  std::thread thread_;
  std::atomic<bool> frame_shown_ = false;
  std::atomic<MouseCursor> shown_cursor_ = MouseCursor::DEFAULT;

  // Between the threads.
  mutable std::mutex mutex_;
  std::vector<BackendEvent> events_;
  bool last_is_move_ = false;  // of events_: the next place of the pointer replaces it
  WindowState state_;
  EventLoop * frames_loop_ = nullptr;
  bool frames_news_ = false, exposed_ = false;
  Requests requests_;
  bool asked_ = false;  // a kRequests is on its way
  bool is_fullscreen_ = false;

  // The thread's own.
  WindowState now_;
  Com<IDWriteFactory> dwrite_;
  HMONITOR monitor_ = nullptr;
  WINDOWPLACEMENT windowed_placement_ = { sizeof(WINDOWPLACEMENT), 0, 0, {}, {}, {} };  // where the window goes back to
  std::vector<CursorArea> cursors_;
  bool shown_ = true, minimised_ = false;
  bool destroyed_ = false;
  int held_button = 0;
  // The keys that are down, by virtual key, with the id they were sent as, so losing the focus can let them go.
  std::map<WPARAM, int> held_keys;
  int last_row = -1, last_col = -1;
  float last_fy = -1, last_fx = -1;  // in cells, with the fraction
  bool pointer_position_valid = false;
  double wheel_x = 0, wheel_y = 0;
  bool tracking = false;
};

}  // namespace cellui::win32
