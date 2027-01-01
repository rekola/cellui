#include "FrameRenderer.h"

#include <cellui/LatencyStats.h>

#include <utility>

namespace cellui {

FrameRenderer::FrameRenderer(scene::FrameSource scene, Backend & backend, std::shared_ptr<FrameFeedback> feedback)
  : scene_(std::move(scene)), backend_(backend), feedback_(std::move(feedback)), presenter_(makePresenter(backend.createCellGraphicsRenderer())) {}

bool FrameRenderer::render(int64_t frame_time_us, const Step * step) {
  if (!forced_ && scene_.sequence() == presenter_->sequence() && backend_.lastFrameShown()) return false;
  forced_ = false;
  if (step) {
    show(frame_time_us, step->begun, step->stages);
  } else {
    const auto begun = std::chrono::steady_clock::now();
    FeatureStageCapture stages;
    show(frame_time_us, begun, stages);
  }
  return true;
}

void FrameRenderer::show(int64_t frame_time_us, TimePoint begun, const FeatureStageCapture & stages) {
  presenter_->present(scene_, cells_);
  FrameState & frame = presenter_->frame();
  const FrameNotes * notes = frame.notes_.get();
  const CursorRequest cursor = this->cursor(notes);
  generation_++;
  feedback_->setAreas(generation_, frame.takeHitAreas());
  FrameInfo info;
  info.backdrops = frame.takeBackdropLayers();
  info.elevations = frame.takeElevations();
  info.text_runs = frame.takeTextRuns();
  info.mouse_cursors = frame.takeMouseCursors();
  info.borders = frame.takeBorders();
  if (notes && backend_.wantsFrameInfo()) {
    info.planes = notes->planes;
    info.focus = notes->focus;
  }
  std::optional<CellBuffer> tinted;  // the composed cells are kept, for a frame that reuses them
  if (notes && notes->selection) {
    if (!tint_) tint_.emplace();
    const auto text = std::make_shared<const ComposedText>(cells_, info);
    tinted = cells_;
    if (!tint_->apply(*notes->selection, text, *tinted)) tinted.reset();
    feedback_->setText(text);
  } else if (tint_) {
    tint_.reset();
    feedback_->setText(nullptr);
  }
  // The clock stops before the backend draws or waits. A turn of the gate that shows nothing is never measured.
  if (stages.valid()) backend_.recordFramePreparation(RenderingCostSample{
      std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - begun).count(), std::nullopt, stages.costs()});
  backend_.presentTaking(tinted ? *tinted : cells_, cursor, frame.images(), std::move(info));
  if (const auto at = std::exchange(committed_, std::nullopt)) LatencyStats::addSince(Latency::RENDER, *at);
  FrameReport report;
  report.generation = generation_;
  report.time = TimePoint(std::chrono::duration_cast<TimePoint::duration>(std::chrono::microseconds(frame_time_us)));
  if (const auto hz = backend_.linkStatus().cadence.refresh_hz)
    report.refresh = std::chrono::duration_cast<TimePoint::duration>(std::chrono::duration<double>(1.0 / *hz));
  feedback_->shown(report);
  backend_.setShownGeneration(generation_);
}

// The cursor to show and the cell text is taken at.
CursorRequest FrameRenderer::cursor(const FrameNotes * notes) {
  CursorRequest cursor;
  if (const auto & caret = presenter_->frame().caret_) {
    const bool shown = caret->shape != scene::CaretShape::HIDDEN;
    if (shown || !notes || !notes->covered) cursor = {shown, caret->row, caret->col, true};
  }
  if (notes && notes->text_at) cursor = {false, notes->text_at->first, notes->text_at->second, true};
  return cursor;
}

}  // namespace cellui
