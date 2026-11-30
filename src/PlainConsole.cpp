#include <cellui/PlainConsole.h>

namespace cellui {

void PlainConsole::writeLine(const std::string & line) {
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
  std::fputs(prompt_.c_str(), out_);
  std::fflush(out_);
  at_prompt_ = true;
}

}  // namespace cellui
