#pragma once

#include <cellui/TestBackend.h>

#include <chrono>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <string>
#include <thread>

namespace cellui::test {

// A TestBackend whose frames are made by the render worker, and which can stop taking them as a driver or a terminal does.
// What it has shown is read by the functions here, which any thread may call, and not by those of TestBackend.
class StallingBackend : public TestBackend {
 public:
  using TestBackend::TestBackend;
  ~StallingBackend() override { release(); }
  bool framesApart() const override { return true; }
  bool framesOnWorker() const override { return true; }
  // Like a window's: the first frame is asked for as the thread begins, whatever the application has committed.
  void beginFrames(EventLoop & loop) override {
    TestBackend::beginFrames(loop);
    requestFrame();
  }

  // From the next frame on each is held inside present(), until release().
  void hold() {
    std::lock_guard<std::mutex> lock(mutex_);
    held_ = true;
  }
  void release() {
    std::lock_guard<std::mutex> lock(mutex_);
    held_ = false;
    changed_.notify_all();
  }
  void lose(bool lose) {
    std::lock_guard<std::mutex> lock(mutex_);
    loseFrames(lose);
  }
  // Called with each frame, on the worker's thread. Set before the application is made.
  std::function<void(const CellBuffer &)> on_frame;

  bool waitInFrame() {
    return waitFor([this] { return in_frame_; });
  }
  bool waitFrames(size_t count) {
    return waitFor([this, count] { return frameCount() >= count; });
  }
  bool waitText(const std::string & text) {
    return waitFor([this, &text] { return this->text().find(text) != std::string::npos; });
  }
  size_t shownFrames() {
    std::lock_guard<std::mutex> lock(mutex_);
    return frameCount();
  }
  std::string shownText() {
    std::lock_guard<std::mutex> lock(mutex_);
    return text();
  }
  CellBuffer shownFrame() {
    std::lock_guard<std::mutex> lock(mutex_);
    return frame();
  }
  size_t shownImages() {
    std::lock_guard<std::mutex> lock(mutex_);
    return images().size();
  }
  // Which thread made the last frame, and which ended them.
  std::thread::id frameThread() {
    std::lock_guard<std::mutex> lock(mutex_);
    return frame_thread_;
  }

  void present(const CellBuffer & frame, const CursorRequest & cursor, const std::vector<ImagePlacement> & images, const FrameInfo * info) override {
    std::unique_lock<std::mutex> lock(mutex_);
    frame_thread_ = std::this_thread::get_id();
    in_frame_ = true;
    changed_.notify_all();
    changed_.wait(lock, [this] { return !held_; });
    TestBackend::present(frame, cursor, images, info);
    if (on_frame) on_frame(this->frame());
    in_frame_ = false;
    changed_.notify_all();
  }

 private:
  template <class F>
  bool waitFor(F fn) {
    std::unique_lock<std::mutex> lock(mutex_);
    return changed_.wait_for(lock, std::chrono::seconds(10), fn);
  }

  std::mutex mutex_;
  std::condition_variable changed_;
  bool held_ = false, in_frame_ = false;
  std::thread::id frame_thread_;
};

}  // namespace cellui::test
