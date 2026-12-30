#pragma once

#include "FrameFeedback.h"

#include <cellui/Backend.h>
#include <cellui/BackendRequest.h>
#include <cellui/FrameRequester.h>
#include <cellui/LinkStatus.h>
#include <cellui/scene/Scene.h>

#include <chrono>
#include <functional>
#include <memory>
#include <optional>
#include <thread>

namespace cellui {

// The thread that makes an application's frames: a loop of its own, on which the backend's gate is, and the FrameRenderer.
// What the application's thread tells it is kept as the last of each kind, never as a queue, so nothing piles up while a
// frame is stuck, and no call here waits for it but stop().
class RenderWorker {
 public:
  using TimePoint = std::chrono::steady_clock::time_point;
  // How long a worker that is told to stop may take. Longer than this it can only be inside a driver.
  static constexpr std::chrono::seconds kStopWithin{2};

  // `backend` has to outlive the thread (see stop()). `news` is called on the worker's thread when there is something for
  // link() to say, or a frame ended that was asked for with tellWhenDone().
  RenderWorker(Backend & backend, scene::FrameSource scene, std::shared_ptr<FrameFeedback> feedback, std::function<void()> news);
  ~RenderWorker();
  RenderWorker(const RenderWorker &) = delete;
  RenderWorker & operator=(const RenderWorker &) = delete;

  // The scene has changed, or force() was called: a frame is due.
  void request(bool urgent);
  // The next frame is shown even if the scene is still the one shown last.
  void force();
  // A frame step handed the scene over (for LatencyStats).
  void committed(TimePoint at);
  // A request that is aboutFrames().
  void send(const BackendRequest & request);
  // Asks for an autonomous frame, from any thread and without the application's.
  FrameRequester requester() const;

  // The link's status if it changed since the last call.
  std::optional<LinkStatus> link();
  // When the frame that is being made was begun; none between frames.
  std::optional<TimePoint> frameSince() const;
  // `news` is called when that frame ends; false when there is none.
  bool tellWhenDone();

  // Ends the thread after the frame it is in. False when it does not come back: it is left alone, and holds what is its own,
  // but the backend must then stay for as long as the process does.
  bool stop();

 private:
  struct State;
  static void main(const std::shared_ptr<State> & state);
  std::shared_ptr<State> state_;
  std::thread thread_;
};

}  // namespace cellui
