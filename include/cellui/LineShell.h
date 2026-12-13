#pragma once

#include <cellui/StyledText.h>

#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace cellui {

// The command interpreter of a line prompt: a line in, plain text out. It
// reads and writes nothing itself (the platform gives it the lines and shows
// what it says), so what answers on stdin could answer a socket too.
//
// A line is a command name and then the rest of it, the arguments. The name
// is matched without regard to case, exactly or as the one command it is the
// start of. The shell has `help`, `quit`, `version` and `info` of its own; a
// command of the program with one of those names is the one that runs.
class LineShell {
 public:
  // Text for the person at the prompt: any number of lines, plain or not; the shell makes it ASCII and
  // wraps it to the width.
  using Say = std::function<void(const std::string & text)>;

  // What the shell asks of the program: its commands, as a CommandRegistry and a
  // CommandSource together are (Application builds this).
  struct Host {
    std::function<std::vector<std::string>()> names;
    std::function<std::string(const std::string &)> description;
    // The longer description, "" when there is none.
    std::function<std::string(const std::string &)> detail;
    std::function<bool(const std::string &)> accepts_args;
    // Runs the command, whatever it says going to `say`; false when it is not one.
    std::function<bool(const std::string & name, const std::string & args, const Say & say)> execute;
  };

  // What `version` and `info` say.
  struct Context {
    std::string app_name = "cellui";
    std::string app_version;
    std::string platform;   // "dumb"
    // Plain ASCII for paper (accents and box characters replaced), else UTF-8 kept and wrapped by display width
    // (the line platform, whose terminal shows it).
    bool ascii = true;
    std::string term;       // the TERM value, "" when unset
    int width = 72;
    std::string width_source;
    std::string rule;       // why this platform was chosen
  };

  // Each line of text the shell has to say; a line is at most Context::width long.
  using Output = std::function<void(const std::string & line)>;
  // The same with the styling: a display with colour shows the spans' looks, one without writes line.plain().
  using StyledOutput = std::function<void(const StyledLine & line)>;

  LineShell(Host host, Context context) : host_(std::move(host)), context_(std::move(context)) {}

  // Runs one line, saying what there is to say through `say`. False when the
  // line asked to end the session.
  bool run(std::string_view line, const Output & say);
  bool runStyled(std::string_view line, const StyledOutput & say);
  // A command said something by a way of its own (Application::printLines()): no "ok" after it.
  void noteSaid() { said_ = true; }

  // Every command name the shell answers to, sorted: the program's and the shell's own.
  std::vector<std::string> names() const;

  const Context & context() const { return context_; }
  // Whether what it says is plain ASCII (Context::ascii), for a platform that finds out after the shell is made.
  void setAscii(bool ascii) { context_.ascii = ascii; }

 private:
  void say(const StyledOutput & out, const std::string & text) const;
  void help(const std::string & argument, const StyledOutput & out) const;
  bool builtin(const std::string & name, const std::string & args, const StyledOutput & out, bool & keep_going) const;
  std::string describe(const std::string & name) const;

  Host host_;
  Context context_;
  bool said_ = false;
};

}  // namespace cellui
