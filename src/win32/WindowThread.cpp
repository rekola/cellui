#include "WindowThread.h"

#include <windowsx.h>

#include <dwmapi.h>

#include <algorithm>
#include <cstring>
#include <cwchar>
#include <future>
#include <utility>

#ifndef DWMWA_USE_IMMERSIVE_DARK_MODE
#define DWMWA_USE_IMMERSIVE_DARK_MODE 20
#endif

namespace cellui::win32 {

namespace {

// The window's messages of our own. The first says there are requests; the others are sent, and so waited for.
constexpr UINT kRequests = WM_APP, kShow = WM_APP + 1, kHide = WM_APP + 2, kDestroy = WM_APP + 3;

// IDC_ARROW (32512), IDC_IBEAM (32513) and IDC_HAND (32649): the macros are
// narrow strings unless UNICODE is defined.
HCURSOR systemCursor(int id) { return LoadCursorW(nullptr, MAKEINTRESOURCEW(id)); }

unsigned currentMods() {
  unsigned mods = 0;
  if (GetKeyState(VK_SHIFT) & 0x8000) mods |= kModShift;
  if (GetKeyState(VK_CONTROL) & 0x8000) mods |= kModCtrl;
  if (GetKeyState(VK_MENU) & 0x8000) mods |= kModAlt;
  if ((GetKeyState(VK_LWIN) | GetKeyState(VK_RWIN)) & 0x8000) mods |= kModSuper;
  return mods;
}

// The key id of a virtual key that makes no character, 0 for a lock or a
// modifier other than Shift on its own, -1 for one that does (the caller asks the keyboard layout).
int specialKey(WPARAM vk, bool extended) {
  if (vk >= VK_F1 && vk <= VK_F24) return Key::F1 + static_cast<int>(vk - VK_F1);
  switch (vk) {
    case VK_UP: return Key::Up;
    case VK_DOWN: return Key::Down;
    case VK_LEFT: return Key::Left;
    case VK_RIGHT: return Key::Right;
    case VK_HOME: return Key::Home;
    case VK_END: return Key::End;
    case VK_PRIOR: return Key::PageUp;
    case VK_NEXT: return Key::PageDown;
    case VK_INSERT: return Key::Insert;
    case VK_DELETE: return Key::Delete;
    case VK_BACK: return Key::Backspace;
    case VK_RETURN: return Key::Enter;
    case VK_TAB: return Key::Tab;
    case VK_ESCAPE: return Key::Escape;
    case VK_APPS: return Key::Menu;
    case VK_DIVIDE: return Key::KpDivide;
    case VK_MULTIPLY: return Key::KpMultiply;
    case VK_PAUSE: return Key::Pause;
    case VK_SNAPSHOT: return Key::PrintScreen;
    case VK_SHIFT: case VK_LSHIFT: return Key::LeftShift;
    case VK_RSHIFT: return Key::RightShift;
    case VK_CONTROL: case VK_MENU: case VK_LCONTROL: case VK_RCONTROL:
    case VK_LMENU: case VK_RMENU: case VK_LWIN: case VK_RWIN: case VK_CAPITAL: case VK_NUMLOCK: case VK_SCROLL:
      return 0;
    default: break;
  }
  (void)extended;
  return -1;
}

// The character a key makes under the keyboard layout and the shift/caps
// state, 0 when none (a dead key or a key without one). Ctrl and Alt are
// taken out, so Ctrl+A is 'a' and the modifier stays a modifier; with AltGr
// (reported as Ctrl+Alt) they are left in, so the layout's AltGr character
// is found, and then `altgr` is set.
int characterFor(WPARAM vk, LPARAM lparam, bool & altgr) {
  BYTE state[256];
  if (!GetKeyboardState(state)) return 0;
  UINT scan = (static_cast<UINT>(lparam) >> 16) & 0xff;
  HKL layout = GetKeyboardLayout(0);
  wchar_t out[4] = {};
  // Flag 4: leave the keyboard's dead-key state alone.
  auto convert = [&](const BYTE * keys) { return ToUnicodeEx(static_cast<UINT>(vk), scan, keys, out, 4, 4, layout); };

  altgr = false;
  if ((state[VK_CONTROL] & 0x80) && (state[VK_MENU] & 0x80)) {
    int n = convert(state);
    if (n >= 1 && out[0] >= 0x20) {
      altgr = true;
      return out[0];
    }
  }
  state[VK_CONTROL] = state[VK_LCONTROL] = state[VK_RCONTROL] = 0;
  state[VK_MENU] = state[VK_LMENU] = state[VK_RMENU] = 0;
  int n = convert(state);
  if (n < 1) return 0;
  if (n >= 2 && out[0] >= 0xd800 && out[0] < 0xdc00) return 0x10000 + ((out[0] - 0xd800) << 10) + (out[1] - 0xdc00);
  return out[0];
}

// DisplayConfig's active desktop paths carry rational refresh values. Match
// the source GDI device name to the monitor containing this window. Mirrored
// sources may have several targets; use the slowest valid path.
double monitorRefreshHz(HMONITOR monitor) {
  MONITORINFOEXW mi{};
  mi.cbSize = sizeof(mi);
  if (!monitor || !GetMonitorInfoW(monitor, reinterpret_cast<MONITORINFO *>(&mi))) return 0;
  for (int attempt = 0; attempt < 3; ++attempt) {
    UINT32 path_count = 0, mode_count = 0;
    if (GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &path_count, &mode_count) != ERROR_SUCCESS) return 0;
    std::vector<DISPLAYCONFIG_PATH_INFO> paths(path_count);
    std::vector<DISPLAYCONFIG_MODE_INFO> modes(mode_count);
    const LONG result = QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &path_count, paths.data(), &mode_count, modes.data(), nullptr);
    if (result == ERROR_INSUFFICIENT_BUFFER) continue;
    if (result != ERROR_SUCCESS) return 0;
    double hz = 0;
    for (UINT32 i = 0; i < path_count; ++i) {
      const auto & path = paths[i];
      DISPLAYCONFIG_SOURCE_DEVICE_NAME name{};
      name.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME;
      name.header.size = sizeof(name);
      name.header.adapterId = path.sourceInfo.adapterId;
      name.header.id = path.sourceInfo.id;
      if (DisplayConfigGetDeviceInfo(&name.header) != ERROR_SUCCESS ||
          std::wcscmp(mi.szDevice, name.viewGdiDeviceName) != 0) continue;
      const auto & rate = path.targetInfo.refreshRate;
      if (rate.Numerator == 0 || rate.Denominator == 0) continue;
      const double value = static_cast<double>(rate.Numerator) / rate.Denominator;
      if (hz == 0 || value < hz) hz = value;
    }
    return hz;
  }
  return 0;
}

constexpr wchar_t kClassName[] = L"cellui.Window";

bool registerClass() {
  // Once in the process, whichever window's thread is first.
  static const bool done = [] {
    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof wc;
    wc.style = CS_DBLCLKS;
    wc.lpfnWndProc = WindowThread::proc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.hCursor = systemCursor(32512);
    wc.lpszClassName = kClassName;
    return RegisterClassExW(&wc) != 0;
  }();
  return done;
}

// Per-monitor DPI awareness (v2) where the system has it; the functions are
// looked up, as older Windows does not export them.
void becomeDpiAware() {
  using SetContext = BOOL(WINAPI *)(HANDLE);
  if (auto set = reinterpret_cast<SetContext>(reinterpret_cast<void *>(GetProcAddress(GetModuleHandleW(L"user32.dll"), "SetProcessDpiAwarenessContext"))))
    set(reinterpret_cast<HANDLE>(-4));  // DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2
}

UINT dpiOf(HWND hwnd) {
  using GetDpi = UINT(WINAPI *)(HWND);
  if (auto get = reinterpret_cast<GetDpi>(reinterpret_cast<void *>(GetProcAddress(GetModuleHandleW(L"user32.dll"), "GetDpiForWindow"))))
    return get(hwnd);
  return 96;
}

}  // namespace

std::unique_ptr<WindowThread> WindowThread::start(const WindowOptions & options, EventLoop & application, std::function<uint64_t()> generation, std::string * error) {
  becomeDpiAware();
  std::unique_ptr<WindowThread> w(new WindowThread(options, application, std::move(generation)));
  std::promise<const char *> made;
  std::future<const char *> failure = made.get_future();
  w->thread_ = std::thread([self = w.get(), &made] {
    const char * why = self->create();
    made.set_value(why);
    if (!why) self->run();
  });
  if (const char * why = failure.get()) {
    if (error) *error = why;
    return nullptr;
  }
  return w;
}

WindowThread::~WindowThread() {
  if (hwnd_) SendMessageW(hwnd_, kDestroy, 0, 0);
  if (thread_.joinable()) thread_.join();
}

const char * WindowThread::create() {
  if (!registerClass()) return "cannot register the window class";
  if (!createTextFactory(dwrite_)) return "DirectWrite is not available";
  HWND hwnd = CreateWindowExW(0, kClassName, widen(options_.title).c_str(), WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, 640, 480, nullptr, nullptr,
                              GetModuleHandleW(nullptr), nullptr);
  if (!hwnd) return "cannot create a window (no desktop?)";
  hwnd_ = hwnd;
  now_.dpi = dpiOf(hwnd);
  now_.cell = measureCell(*dwrite_.get(), options_.font, options_.font_points, now_.dpi);
  applyTheme();
  // The window's outer size for the wanted client size.
  RECT outer = { 0, 0, options_.cols * now_.cell.width, options_.rows * now_.cell.height };
  AdjustWindowRectEx(&outer, WS_OVERLAPPEDWINDOW, FALSE, 0);
  SetWindowPos(hwnd, nullptr, 0, 0, outer.right - outer.left, outer.bottom - outer.top, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
  // The size in cells follows the client area the window really got.
  RECT client;
  GetClientRect(hwnd, &client);
  now_.width = client.right;
  now_.height = client.bottom;
  findOutput(true);
  state_ = now_;
  // Only now do its messages come here, so nothing of the above is news.
  SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
  return nullptr;
}

void WindowThread::run() {
  MSG msg;
  while (!destroyed_ && GetMessageW(&msg, nullptr, 0, 0) > 0) DispatchMessageW(&msg);
}

void WindowThread::show() { SendMessageW(hwnd_, kShow, 0, 0); }

void WindowThread::hide() { SendMessageTimeoutW(hwnd_, kHide, 0, 0, SMTO_NORMAL, 500, nullptr); }

std::vector<BackendEvent> WindowThread::take(WindowState & state) {
  std::lock_guard<std::mutex> lock(mutex_);
  state = state_;
  last_is_move_ = false;
  return std::exchange(events_, {});
}

bool WindowThread::hasEvents() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return !events_.empty();
}

void WindowThread::setFramesLoop(EventLoop * loop) {
  std::lock_guard<std::mutex> lock(mutex_);
  frames_loop_ = loop;
}

std::optional<WindowThread::FramesNews> WindowThread::takeForFrames() {
  std::lock_guard<std::mutex> lock(mutex_);
  if (!std::exchange(frames_news_, false)) return std::nullopt;
  return FramesNews{state_, std::exchange(exposed_, false)};
}

bool WindowThread::fullscreen() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return is_fullscreen_;
}

template <class F>
void WindowThread::ask(F change) {
  std::lock_guard<std::mutex> lock(mutex_);
  change(requests_);
  if (!asked_) asked_ = PostMessageW(hwnd_, kRequests, 0, 0);
}

void WindowThread::setClipboardText(const std::string & text) {
  if (!text.empty()) ask([&](Requests & r) { r.clipboard = text; });
}

void WindowThread::setFullscreen(bool on) {
  ask([&](Requests & r) { r.fullscreen = on; });
}

void WindowThread::setCursors(const std::vector<CursorArea> & cursors) {
  ask([&](Requests & r) { r.cursors = cursors; });
}

void WindowThread::serveRequests() {
  Requests requests;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    requests = std::exchange(requests_, {});
    asked_ = false;
  }
  if (requests.clipboard) applyClipboard(*requests.clipboard);
  if (requests.fullscreen) applyFullscreen(*requests.fullscreen);
  if (requests.cursors) {
    cursors_ = std::move(*requests.cursors);
    if (tracking) updateCursor();
  }
}

void WindowThread::push(BackendEvent event, bool is_move) {
  event.generation = generation_();
  {
    std::lock_guard<std::mutex> lock(mutex_);
    // Of the places the pointer went through while the application was busy, the last is enough.
    if (is_move && last_is_move_ && events_.back().input.getId() == event.input.getId()) events_.back() = std::move(event);
    else events_.push_back(std::move(event));
    last_is_move_ = is_move;
  }
  application_.wake();
}

void WindowThread::publish(bool exposed) {
  {
    std::lock_guard<std::mutex> lock(mutex_);
    const WindowState before = std::exchange(state_, now_);
    const auto add = [&](BackendEvent event) {
      event.generation = generation_();
      events_.push_back(std::move(event));
      last_is_move_ = false;
    };
    // Which holds the size too.
    if (before.dpi != now_.dpi || before.cell != now_.cell || before.fg != now_.fg || before.bg != now_.bg) add(BackendEvent::makeDisplay());
    else if (before.rows() != now_.rows() || before.cols() != now_.cols()) add(BackendEvent::makeResize(now_.rows(), now_.cols()));
    if (before.visible != now_.visible) add(BackendEvent::makeVisible(now_.visible));
    exposed_ |= exposed || (now_.visible && !before.visible);
    frames_news_ = true;
    if (frames_loop_) frames_loop_->wake();
  }
  application_.wake();
}

// Default colours follow the system's app theme; the title bar follows too.
void WindowThread::applyTheme() {
  DWORD light = 1, size = sizeof light;
  RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", L"AppsUseLightTheme", RRF_RT_REG_DWORD,
               nullptr, &light, &size);
  const bool dark = light == 0;
  now_.fg = dark ? Color(0xe6, 0xe6, 0xe6) : Color(0x20, 0x20, 0x20);
  now_.bg = dark ? Color(0x1e, 0x1e, 0x1e) : Color(0xfa, 0xfa, 0xfa);
  // Silently absent on a Windows without it.
  const BOOL value = dark ? TRUE : FALSE;
  DwmSetWindowAttribute(hwnd_, DWMWA_USE_IMMERSIVE_DARK_MODE, &value, sizeof value);
}

void WindowThread::dpiChanged(UINT dpi, const RECT * suggested) {
  now_.dpi = dpi;
  now_.cell = measureCell(*dwrite_.get(), options_.font, options_.font_points, dpi);
  if (suggested) {
    SetWindowPos(hwnd_, nullptr, suggested->left, suggested->top, suggested->right - suggested->left, suggested->bottom - suggested->top,
                 SWP_NOZORDER | SWP_NOACTIVATE);
  }
  publish();
}

// The monitor the window is on, and its refresh rate.
void WindowThread::findOutput(bool force) {
  const HMONITOR monitor = MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST);
  if (!force && monitor == monitor_) return;
  monitor_ = monitor;
  now_.refresh_hz = monitorRefreshHz(monitor);
  now_.output++;
}

void WindowThread::applyClipboard(const std::string & text) {
  if (!OpenClipboard(hwnd_)) return;
  EmptyClipboard();
  // CF_UNICODETEXT wants CR LF line ends.
  std::string crlf;
  for (char c : text) {
    if (c == '\n') crlf += '\r';
    crlf += c;
  }
  const std::wstring wide = widen(crlf);
  const size_t bytes = (wide.size() + 1) * sizeof(wchar_t);
  if (HGLOBAL data = GlobalAlloc(GMEM_MOVEABLE, bytes)) {
    if (auto * out = static_cast<wchar_t *>(GlobalLock(data))) {
      std::memcpy(out, wide.c_str(), bytes);
      GlobalUnlock(data);
      if (!SetClipboardData(CF_UNICODETEXT, data)) GlobalFree(data);
    } else {
      GlobalFree(data);
    }
  }
  CloseClipboard();
}

void WindowThread::applyFullscreen(bool on) {
  if (on == fullscreen()) return;
  const LONG_PTR style = GetWindowLongPtrW(hwnd_, GWL_STYLE);
  if (on) {
    MONITORINFO monitor = { sizeof(MONITORINFO), {}, {}, 0 };
    if (!GetWindowPlacement(hwnd_, &windowed_placement_) || !GetMonitorInfoW(MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST), &monitor)) return;
    SetWindowLongPtrW(hwnd_, GWL_STYLE, style & ~static_cast<LONG_PTR>(WS_OVERLAPPEDWINDOW));
    const RECT & r = monitor.rcMonitor;
    SetWindowPos(hwnd_, HWND_TOP, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
  } else {
    SetWindowLongPtrW(hwnd_, GWL_STYLE, style | WS_OVERLAPPEDWINDOW);
    SetWindowPlacement(hwnd_, &windowed_placement_);
    SetWindowPos(hwnd_, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
  }
  {
    std::lock_guard<std::mutex> lock(mutex_);
    is_fullscreen_ = on;
  }
  application_.wake();  // which looks at fullscreen()
}

// The position under a pixel in cells, with the fraction, clamped to the grid.
void WindowThread::cellPosition(int x, int y, float & fy, float & fx) const {
  const float max_x = std::max(0.0f, static_cast<float>(now_.cols()) - 0.001f), max_y = std::max(0.0f, static_cast<float>(now_.rows()) - 0.001f);
  fx = std::clamp(static_cast<float>(x) / static_cast<float>(now_.cell.width), 0.0f, max_x);
  fy = std::clamp(static_cast<float>(y) / static_cast<float>(now_.cell.height), 0.0f, max_y);
}

void WindowThread::cellAt(int x, int y, int & row, int & col) const {
  col = std::clamp(x / now_.cell.width, 0, now_.cols() - 1);
  row = std::clamp(y / now_.cell.height, 0, now_.rows() - 1);
}

void WindowThread::pasteClipboard() {
  if (!OpenClipboard(hwnd_)) return;
  if (HANDLE data = GetClipboardData(CF_UNICODETEXT)) {
    if (auto * text = static_cast<const wchar_t *>(GlobalLock(data))) {
      std::string utf8 = narrow(text, static_cast<int>(wcslen(text)));
      GlobalUnlock(data);
      // Clipboard text has CR LF line ends; the application reads LF.
      utf8.erase(std::remove(utf8.begin(), utf8.end(), '\r'), utf8.end());
      push(BackendEvent::makePaste(std::move(utf8)));
    }
  }
  CloseClipboard();
}

bool WindowThread::keyEvent(WPARAM vk, LPARAM lparam, bool pressed) {
  unsigned mods = currentMods();
  bool extended = (lparam >> 24) & 1;
  if (pressed && ((vk == VK_INSERT && (mods & kModShift)) || (vk == 'V' && (mods & kModCtrl) && !(mods & kModAlt)))) {
    pasteClipboard();
    return true;
  }
  // The message has one virtual key for both Shifts; the scan code tells them apart.
  if (vk == VK_SHIFT && ((lparam >> 16) & 0xff) == 0x36) vk = VK_RSHIFT;
  int key = specialKey(vk, extended);
  if (key == 0) return false;
  if (isShiftKey(key)) mods = pressed ? mods | kModShift : mods & ~kModShift;
  if (key < 0) {
    bool altgr = false;
    key = characterFor(vk, lparam, altgr);
    if (altgr) mods &= ~(kModCtrl | kModAlt);
    if (key == 0) return false;
  } else if (vk >= VK_NUMPAD0 && vk <= VK_NUMPAD9) {
    key = '0' + static_cast<int>(vk - VK_NUMPAD0);
  }
  Input::Kind kind = !pressed ? Input::Kind::RELEASE : ((lparam & (1 << 30)) ? Input::Kind::REPEAT : Input::Kind::PRESS);
  if (pressed) held_keys[vk] = key;
  else held_keys.erase(vk);
  push(BackendEvent::makeInput(keyInput(key, mods, kind)));
  return true;
}

// The release of a key or button that goes up while another window has the
// focus is never seen, so on losing it everything held is let go: a note key
// would otherwise sound until the window had the focus back.
void WindowThread::focusChanged(bool focused) {
  if (!focused) {
    for (const auto & held : held_keys) push(BackendEvent::makeInput(keyInput(held.second, 0, Input::Kind::RELEASE)));
    held_keys.clear();
    if (held_button) {
      push(BackendEvent::makeInput(Input(Key::Button1 + held_button - 1, std::max(last_row, 0), std::max(last_col, 0), false, false, false, false,
                                         Input::Kind::RELEASE)));
      held_button = 0;
      if (GetCapture() == hwnd_) ReleaseCapture();
    }
    wheel_x = wheel_y = 0;
  }
  push(BackendEvent::makeFocus(focused));
}

void WindowThread::mouseButton(int button, bool pressed, LPARAM lparam) {
  int row, col;
  cellAt(GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam), row, col);
  float fy, fx;
  cellPosition(GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam), fy, fx);
  unsigned mods = currentMods();
  if (pressed) {
    held_button = button;
    SetCapture(hwnd_);
    SetFocus(hwnd_);
  } else {
    held_button = 0;
    ReleaseCapture();
  }
  last_row = row;
  last_col = col;
  last_fy = fy;
  last_fx = fx;
  push(BackendEvent::makeInput(Input(Key::Button1 + button - 1, row, col, mods & kModAlt, mods & kModShift, mods & kModCtrl, mods & (kModMeta | kModSuper),
                                     pressed ? Input::Kind::PRESS : Input::Kind::RELEASE)
                                   .withPosition(fy, fx)));
}

void WindowThread::mouseMove(LPARAM lparam) {
  if (!tracking) {
    TRACKMOUSEEVENT t = { sizeof t, TME_LEAVE, hwnd_, 0 };
    TrackMouseEvent(&t);
    tracking = true;
  }
  int row, col;
  cellAt(GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam), row, col);
  float fy, fx;
  cellPosition(GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam), fy, fx);
  if (pointer_position_valid && fy == last_fy && fx == last_fx) return;
  pointer_position_valid = true;
  last_row = row;
  last_col = col;
  last_fy = fy;
  last_fx = fx;
  updateCursor();
  unsigned mods = currentMods();
  // A drag repeats the press of the held button at the new position; with
  // no button the pointer is hovering.
  Input input = held_button ? Input(Key::Button1 + held_button - 1, row, col, mods & kModAlt, mods & kModShift, mods & kModCtrl,
                                    mods & (kModMeta | kModSuper), Input::Kind::PRESS)
                            : Input(Key::Motion, row, col, mods & kModAlt, mods & kModShift, mods & kModCtrl, mods & (kModMeta | kModSuper),
                                    Input::Kind::RELEASE);
  push(BackendEvent::makeInput(input.withPosition(fy, fx)), true);
}

void WindowThread::mouseWheel(bool horizontal, int delta, LPARAM lparam) {
  // The wheel's position is the screen's.
  POINT p = { GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam) };
  ScreenToClient(hwnd_, &p);
  int row, col;
  cellAt(p.x, p.y, row, col);
  float fy, fx;
  cellPosition(p.x, p.y, fy, fx);
  // Up/right is positive in Windows; the buttons are 4 up, 5 down, 6 left,
  // 7 right.
  double & accumulated = horizontal ? wheel_x : wheel_y;
  accumulated += static_cast<double>(delta) / WHEEL_DELTA;
  unsigned mods = currentMods();
  auto emit = [&](int button) {
    push(BackendEvent::makeInput(
        Input(button, row, col, mods & kModAlt, mods & kModShift, mods & kModCtrl, mods & (kModMeta | kModSuper), Input::Kind::PRESS).withPosition(fy, fx)));
  };
  while (accumulated >= 1.0) {
    emit(horizontal ? Key::Button7 : Key::Button4);
    accumulated -= 1.0;
  }
  while (accumulated <= -1.0) {
    emit(horizontal ? Key::Button6 : Key::Button5);
    accumulated += 1.0;
  }
}

// Sets the pointer to the shape asked for over its cell.
void WindowThread::updateCursor() {
  const MouseCursor cursor = mouseCursorAt(cursors_, last_row, last_col);
  shown_cursor_ = cursor;
  switch (cursor) {
    case MouseCursor::POINTER: SetCursor(systemCursor(32649)); break;
    case MouseCursor::TEXT: SetCursor(systemCursor(32513)); break;
    case MouseCursor::GRABBING: SetCursor(systemCursor(32646)); break;      // IDC_SIZEALL
    case MouseCursor::NOT_ALLOWED: SetCursor(systemCursor(32648)); break;   // IDC_NO
    default: SetCursor(systemCursor(32512)); break;
  }
}

LRESULT WindowThread::message(UINT msg, WPARAM wparam, LPARAM lparam) {
  switch (msg) {
    case kRequests: serveRequests(); return 0;
    case kShow:
      ShowWindow(hwnd_, SW_SHOW);
      SetForegroundWindow(hwnd_);
      SetFocus(hwnd_);
      return 0;
    case kHide: ShowWindow(hwnd_, SW_HIDE); return 0;
    case kDestroy:
      serveRequests();
      destroyed_ = true;
      SetWindowLongPtrW(hwnd_, GWLP_USERDATA, 0);
      DestroyWindow(hwnd_);
      PostQuitMessage(0);
      return 0;
    case WM_PAINT: {
      PAINTSTRUCT ps;
      HDC dc = BeginPaint(hwnd_, &ps);
      // Until there is a frame.
      if (!frame_shown_) {
        HBRUSH background = CreateSolidBrush(RGB(now_.bg.getRed(), now_.bg.getGreen(), now_.bg.getBlue()));
        FillRect(dc, &ps.rcPaint, background);
        DeleteObject(background);
      }
      EndPaint(hwnd_, &ps);
      publish(true);
      return 0;
    }
    case WM_ERASEBKGND: return 1;
    case WM_MOVE:
    case WM_DISPLAYCHANGE: {
      const uint32_t before = now_.output;
      findOutput(msg == WM_DISPLAYCHANGE);
      if (now_.output != before) publish();
      break;
    }
    case WM_SHOWWINDOW:
      shown_ = wparam != 0;
      now_.visible = shown_ && !minimised_;
      publish();
      break;
    case WM_SIZE:
      minimised_ = wparam == SIZE_MINIMIZED;
      now_.visible = shown_ && !minimised_;
      if (!minimised_) {
        now_.width = LOWORD(lparam);
        now_.height = HIWORD(lparam);
      }
      publish();
      return 0;
    case WM_DPICHANGED: dpiChanged(HIWORD(wparam), reinterpret_cast<const RECT *>(lparam)); return 0;
    case WM_SETFOCUS: focusChanged(true); return 0;
    case WM_KILLFOCUS: focusChanged(false); return 0;
    case WM_CAPTURECHANGED:
      // Capture taken away (another window, a dialog) ends a drag.
      if (held_button && reinterpret_cast<HWND>(lparam) != hwnd_) {
        push(BackendEvent::makeInput(Input(Key::Button1 + held_button - 1, std::max(last_row, 0), std::max(last_col, 0), false, false, false, false,
                                           Input::Kind::RELEASE)));
        held_button = 0;
      }
      return 0;
    case WM_CLOSE:
      // The application ends the window by ending.
      push(BackendEvent::makeClose());
      return 0;
    case WM_KEYDOWN:
    case WM_SYSKEYDOWN:
      // Alt+F4 is the window's own.
      if (msg == WM_SYSKEYDOWN && wparam == VK_F4) break;
      // F10 and a bare Alt would open the system menu, taking the next key.
      keyEvent(wparam, lparam, true);
      return 0;
    case WM_KEYUP:
    case WM_SYSKEYUP: keyEvent(wparam, lparam, false); return 0;
    case WM_CHAR:
    case WM_SYSCHAR:
    case WM_DEADCHAR:
    case WM_SYSDEADCHAR:
      // Characters are made from the key messages.
      return 0;
    case WM_SYSCOMMAND:
      // Alt on its own would start the menu mode; Alt+Space is the window menu.
      if ((wparam & 0xfff0) == SC_KEYMENU && lparam != ' ') return 0;
      break;
    case WM_LBUTTONDOWN: mouseButton(1, true, lparam); return 0;
    case WM_LBUTTONUP: mouseButton(1, false, lparam); return 0;
    case WM_MBUTTONDOWN: mouseButton(2, true, lparam); return 0;
    case WM_MBUTTONUP: mouseButton(2, false, lparam); return 0;
    case WM_RBUTTONDOWN: mouseButton(3, true, lparam); return 0;
    case WM_RBUTTONUP: mouseButton(3, false, lparam); return 0;
    case WM_MOUSEMOVE: mouseMove(lparam); return 0;
    case WM_MOUSELEAVE:
      tracking = false;
      pointer_position_valid = false;
      push(BackendEvent::makePointerLeave());
      return 0;
    case WM_MOUSEWHEEL: mouseWheel(false, GET_WHEEL_DELTA_WPARAM(wparam), lparam); return 0;
    case WM_MOUSEHWHEEL: mouseWheel(true, GET_WHEEL_DELTA_WPARAM(wparam), lparam); return 0;
    case WM_SETCURSOR:
      if (LOWORD(lparam) == HTCLIENT) {
        updateCursor();
        return TRUE;
      }
      break;
    case WM_SETTINGCHANGE:
      applyTheme();
      publish();
      return 0;
    default: break;
  }
  return DefWindowProcW(hwnd_, msg, wparam, lparam);
}

LRESULT CALLBACK WindowThread::proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
  auto * self = reinterpret_cast<WindowThread *>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
  return self ? self->message(msg, wparam, lparam) : DefWindowProcW(hwnd, msg, wparam, lparam);
}

}  // namespace cellui::win32
