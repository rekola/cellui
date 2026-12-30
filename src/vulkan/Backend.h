#pragma once

// cellui::Backend over the Vulkan renderer and a Host: a frame presented is drawn into an FP16 scene and handed to
// the host to show. The events, the loop and the frame clock are the host's and the gate's.

#include "Host.h"

#include <cellui/Backend.h>
#include <cellui/FrameGate.h>

#include <mutex>

namespace cellui::vulkan {

class Backend : public cellui::Backend {
 public:
  // Which thread makes the frames.
  enum class Frames {
    WITH_APPLICATION,
    ON_WORKER,         // unless the driver is one it has not been tried with, or the window cannot
    ON_WORKER_ALWAYS,  // whatever the driver: for trying one
  };
  // Null, with why in `error`, when there is no usable Vulkan device (`allow_cpu`: a software one counts).
  static std::unique_ptr<Backend> create(std::unique_ptr<Host> host, bool allow_cpu, std::string * error, Frames frames = Frames::WITH_APPLICATION);
  ~Backend() override;

  const DisplayInfo & display() const override { return display_; }
  std::string description() const override { return description_; }
  int rows() const override { return host_->metrics().rows; }
  int cols() const override { return host_->metrics().cols; }
  EventLoop & eventLoop() override { return host_->eventLoop(); }
  // When the next frame, or another try at one that could not be shown, is due.
  std::optional<TimePoint> nextDeadline() const;
  void present(const CellBuffer & frame, const CursorRequest & cursor = {}, const std::vector<ImagePlacement> & images = {},
               const FrameInfo * info = nullptr) override;
  bool wantsFrameInfo() const override { return true; }
  bool framesApart() const override { return on_worker_; }
  bool framesOnWorker() const override { return on_worker_; }
  void beginFrames(EventLoop & loop) override;
  void endFrames() override;
  void leaveBehind() override { host_->leaveBehind(); }
  bool lastFrameShown() const override { return last_shown_ok_; }
  void redraw() override { redraws_++; }
  void requestFrame() override { gate_.request(); }
  void requestAutonomousFrame() override { gate_.requestAutonomous(); }
  void setFrameHandler(FrameHandler handler) override { gate_.setHandler(std::move(handler)); }
  void recordFramePreparation(double ms) override { recordFramePreparation(RenderingCostSample{ms, std::nullopt}); }
  void recordFramePreparation(RenderingCostSample sample) override { next_preparation_ = sample; }
  void invalidateRenderingCostHistory() override { next_preparation_.reset(); link_.invalidateRenderingCostHistory(); }
  LinkStatus linkStatus() const override { return link_.status(); }
  void setLinkHandler(LinkHandler handler) override { link_.setHandler(std::move(handler)); }
  void setQualityPin(std::optional<QualityLevel> pin) override { link_.pinQuality(pin); }
  void setCadencePin(std::optional<CadenceDivisor> pin) override {
    link_.pinCadence(pin);
    gate_.setCadence(link_.status().cadence);
  }
  std::unique_ptr<TextMeasure> makeTextMeasure() const override;
  void setClipboardText(const std::string & text) override { host_->setClipboardText(text); }
  void releaseCapsLock() override { host_->releaseCapsLock(); }
  void clearComposition() override { host_->clearComposition(); }
  bool setFullscreen(bool on) override { return host_->setFullscreen(on); }
  bool fullscreen() const override { return host_->fullscreen(); }

  // The pieces, for the host's owner and for tests. Those of the frames are the worker's where there is one.
  Host & host() { return *host_; }
  Device & device() { return *device_; }
  Renderer & renderer() { return *renderer_; }
  // The last scene drawn (FP16 linear Rec.2020), null before the first frame.
  Image & scene() { return scene_; }
  // How the frame is drawn: the cell size and colours come from the host, the rest can be changed.
  FrameParams & params() { return params_; }
  size_t frameCount() const { return frames_; }
  size_t redrawCount() const { return redraws_; }
  // The frame was lost for good: nothing more is drawn.
  bool dead() const { return dead_; }
  // Why the last frame was not drawn, empty if it was.
  const std::string & lastError() const { return error_; }

 protected:
  std::vector<BackendEvent> readEvents() override;
  std::optional<TimePoint> prepareWait(std::vector<Wait> & waits) override;
  bool checkWait(std::span<const Wait> waits) override;
  void cancelWait() override { host_->cancelWait(); }

 private:
  Backend() = default;
  std::string describe() const;
  // What the host says of the window now, for the application and for the frames.
  void refreshDisplay();
  void refreshFrames();
  // Takes over what readEvents() left for the frames: shows a window that was resized, restored or exposed its scene again.
  void followWindow();
  // One turn of the thread that makes the frames: one, if it is due.
  void frameTurn();
  // To the window's thread: the output that was installed, and where the frame has text and pointer shapes.
  void tellOutput();
  void tellPlaces(const CursorRequest & cursor, const FrameInfo * info);
  bool framesHaveNews() const;
  // Everything of the device goes.
  void release();
  // Shows the scene again, or for the first time; says whether it reached the screen.
  bool showScene();
  void retryShow(FrameGate::TimePoint now);
  bool submitScene();
  void fail(bool fatal);
  // A frame begun at `start` was shown: how many a second there are goes in the link's description.
  void measureFrame(FrameGate::TimePoint start);

  struct TextPlace {
    bool visible = false;
    int row = 0, col = 0;
    friend bool operator==(const TextPlace &, const TextPlace &) = default;
  };
  // What crosses between the two threads: the last of each kind. Without a worker one thread writes and reads it.
  struct ForFrames {
    bool resized = false, display = false;
  };
  struct FromFrames {
    std::optional<std::optional<HdrInfo>> output;
    std::optional<TextPlace> text;
    std::optional<std::vector<CursorArea>> cursors;
  };
  mutable std::mutex mutex_;
  ForFrames for_frames_;
  FromFrames from_frames_;
  EventLoop * frames_loop_ = nullptr;  // the worker's, while it makes frames

  // The application's.
  DisplayInfo display_;
  std::string description_;
  bool on_worker_ = false;

  // The rest is the frames', but for the host's part of the window.
  // Declared in the order they are made: they go the other way round, the host's images before the device.
  std::unique_ptr<Device> device_;
  std::unique_ptr<Renderer> renderer_;
  std::unique_ptr<Host> host_;
  FrameGate gate_;
  LinkMonitor link_{{}, graphicalCadence()};
  std::optional<RenderingCostSample> next_preparation_;
  Connection frames_hook_, frames_deadline_;
  // Told last.
  std::optional<TextPlace> told_text_;
  std::vector<CursorArea> told_cursors_;
  // What is known of the last frame the gate let through, for the rate.
  struct ShownFrame {
    FrameGate::TimePoint start, end;
    bool more = false;  // another was wanted at once
  };
  FrameRateMeter frame_rate_;
  std::optional<ShownFrame> last_shown_;
  int64_t rate_told_us_ = 0;
  bool shown_in_gate_ = false;
  bool last_shown_ok_ = true;
  FrameParams params_;
  Image scene_;
  size_t frames_ = 0, redraws_ = 0;
  double start_ms_ = 0;  // from the first look for a device until the first frame could be drawn
  std::string error_;
  // A frame the host could not show for now is asked for again a few times, a frame apart.
  static constexpr int kMaxRetries = 5;
  static constexpr int kMaxFailures = 5;
  int retries_ = 0, failures_ = 0;
  std::optional<FrameGate::TimePoint> retry_at_;
  std::string reported_;
  bool dead_ = false, reported_fatal_ = false;
};

}  // namespace cellui::vulkan
