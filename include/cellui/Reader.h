#pragma once

#include <cellui/Plane.h>
#include <cellui/TextField.h>

namespace cellui {

// The UI-side one-line reader used by a prompt or inline editor. Owns the
// edit state and its visual-only child surfaces; no input state in the scene.
class Reader {
 public:
  explicit Reader(Plane & host) : host_(host), context_(host.uiContext()) {}
  ~Reader() { discard(); }
  Reader(const Reader &) = delete;
  Reader & operator=(const Reader &) = delete;

  void showReader(const std::string & prompt = "", int y = 0, int x = -1, int rows = -1, int cols = -1,
                  const std::string & initial_text = "", std::optional<Color> text_color = std::nullopt);
  void setReaderBackdrop(const Color & color);
  std::string closeReader();
  bool canOpen() const { return !context_->reader_hosts_.contains(&host_); }
  bool readerActive() const { return editor_ != nullptr; }
  std::string getReaderContents() const { return editor_ ? editor_->text() : ""; }
  void setReaderContents(const std::string & text);
  void replaceReaderText(const std::string & text);
  const std::string & prompt() const { return prompt_; }
  void showReaderIndicator(int x, const std::string & text);
  void hideReaderIndicator() { indicator_.reset(); }
  bool offerKey(const KeyDown & e);
  void insertReaderText(const std::string & text);
  // What an input method is composing, at the cursor (see Composition).
  void composeReader(const std::string & text, int start, int length);
  bool composing() const { return editor_ && editor_->editor().composing(); }

 private:
  void drawReader();
  void discard();
  Plane & host_;
  std::shared_ptr<UiContext> context_;
  std::unique_ptr<TextField> editor_;
  std::unique_ptr<Plane> reader_plane_;
  std::unique_ptr<Plane> indicator_;
  Color reader_color_;
  std::optional<Color> reader_backdrop_;
  int reader_x_ = 0;
  std::string prompt_;
};

}  // namespace cellui
