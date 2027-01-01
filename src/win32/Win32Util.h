#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <string>
#include <utility>

namespace cellui::win32 {

// Releases a COM object when it goes out of scope.
template <class T>
class Com {
 public:
  Com() = default;
  Com(const Com &) = delete;
  Com & operator=(const Com &) = delete;
  Com(Com && other) noexcept : p_(std::exchange(other.p_, nullptr)) { }
  Com & operator=(Com && other) noexcept {
    std::swap(p_, other.p_);
    return *this;
  }
  ~Com() { reset(); }
  void reset() {
    if (p_) p_->Release();
    p_ = nullptr;
  }
  T ** put() {
    reset();
    return &p_;
  }
  T * get() const { return p_; }
  T * operator->() const { return p_; }
  explicit operator bool() const { return p_ != nullptr; }

 private:
  T * p_ = nullptr;
};

// UTF-8 to UTF-16 and back.
std::wstring widen(const std::string & s);
std::string narrow(const wchar_t * w, int length);

}  // namespace cellui::win32
