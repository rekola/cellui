#include <cellui/PlainConsole.h>

namespace cellui {

void PlainConsole::writeLine(const std::string & text) {
  const std::string line = encoder_ ? encoder_(text) : text;
  if (live_) {
    live_->suspend();
    std::fwrite(line.data(), 1, line.size(), out_);
    std::fputc('\n', out_);
    live_->resume();
    std::fflush(out_);
    return;
  }
  bool prompted = at_prompt_;
  if (prompted) std::fputc('\n', out_);  // the prompt's own line is left as it is
  std::fwrite(line.data(), 1, line.size(), out_);
  std::fputc('\n', out_);
  if (prompted) {
    std::fputs(prompt_.c_str(), out_);
  }
  std::fflush(out_);
}

void PlainConsole::showPrompt() {
  if (live_) {
    live_->show();
    at_prompt_ = true;
    return;
  }
  std::fputs(prompt_.c_str(), out_);
  std::fflush(out_);
  at_prompt_ = true;
}

}  // namespace cellui
