#include <cellui/LineShell.h>

#include <cellui/PlainText.h>
#include <cellui/Version.h>

#include <algorithm>
#include <cctype>

namespace cellui {

namespace {

std::string lower(std::string_view text) {
  std::string out(text);
  for (char & c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return out;
}

std::string_view trim(std::string_view text) {
  while (!text.empty() && std::isspace(static_cast<unsigned char>(text.front()))) text.remove_prefix(1);
  while (!text.empty() && std::isspace(static_cast<unsigned char>(text.back()))) text.remove_suffix(1);
  return text;
}

struct Builtin {
  const char * name;
  const char * description;
};
constexpr Builtin kBuiltins[] = {
    {"help", "List the commands, or describe one: help COMMAND"},
    {"info", "Show the platform, TERM, width and why this platform"},
    {"quit", "Leave the program"},
    {"version", "Show the program and toolkit versions"},
};

const Builtin * builtinNamed(const std::string & name) {
  for (const Builtin & b : kBuiltins) {
    if (name == b.name) return &b;
  }
  return nullptr;
}

}  // namespace

std::vector<std::string> LineShell::names() const {
  std::vector<std::string> all = host_.names ? host_.names() : std::vector<std::string>();
  for (const Builtin & b : kBuiltins) {
    if (std::find(all.begin(), all.end(), b.name) == all.end()) all.emplace_back(b.name);
  }
  std::sort(all.begin(), all.end());
  all.erase(std::unique(all.begin(), all.end()), all.end());
  return all;
}

void LineShell::say(const StyledOutput & out, const std::string & text) const {
  const std::vector<std::string> lines = context_.ascii ? wrapPlain(toAscii(text), context_.width) : wrapDisplay(toPrintable(text), context_.width);
  for (const std::string & line : lines) out(StyledLine(line));
}

std::string LineShell::describe(const std::string & name) const {
  std::string text = host_.description ? host_.description(name) : std::string();
  if (text.empty()) {
    if (const Builtin * b = builtinNamed(name)) text = b->description;
  }
  return text;
}

bool LineShell::builtin(const std::string & name, const std::string & args, const StyledOutput & out, bool & keep_going) const {
  if (name == "quit") {
    keep_going = false;
    return true;
  }
  if (name == "help") {
    help(args, out);
    return true;
  }
  if (name == "version") {
    say(out, context_.app_version.empty() ? context_.app_name : context_.app_name + " " + context_.app_version);
    say(out, versionString());
    return true;
  }
  if (name == "info") {
    say(out, "platform: " + context_.platform);
    say(out, "TERM: " + (context_.term.empty() ? std::string("(unset)") : context_.term));
    say(out, "width: " + std::to_string(context_.width) + (context_.width_source.empty() ? "" : " (" + context_.width_source + ")"));
    say(out, "selected by: " + context_.rule);
    return true;
  }
  return false;
}

void LineShell::help(const std::string & argument, const StyledOutput & out) const {
  std::vector<std::string> all = names();
  if (argument.empty()) {
    // The names in one column, strong, and what each does in the other, quiet and cut to the line: `help NAME` has the rest.
    const std::string ellipsis = context_.ascii ? "~" : "\xE2\x80\xA6";
    std::vector<std::vector<StyledLine>> rows;
    for (const std::string & name : all) {
      std::vector<StyledLine> row;
      row.push_back(StyledLine().add(context_.ascii ? toAscii(name) : toPrintable(name), TextRole::STRONG));
      const std::string text = describe(name);
      row.push_back(StyledLine().add(context_.ascii ? toAscii(text) : toPrintable(text), TextRole::QUIET));
      rows.push_back(std::move(row));
    }
    for (const StyledLine & line : alignColumns(rows, context_.width, 2, ellipsis)) out(line);
    return;
  }
  std::string wanted = lower(argument);
  std::vector<std::string> matches;
  for (const std::string & name : all) {
    if (lower(name) == wanted) {
      matches = {name};
      break;
    }
    if (lower(name).compare(0, wanted.size(), wanted) == 0) matches.push_back(name);
  }
  if (matches.empty()) {
    say(out, "no command " + argument + "; help lists them");
    return;
  }
  if (matches.size() > 1) {
    std::string list;
    for (const std::string & m : matches) list += (list.empty() ? "" : ", ") + m;
    say(out, "ambiguous: " + list);
    return;
  }
  const std::string & name = matches.front();
  std::string detail = host_.detail ? host_.detail(name) : std::string();
  std::string text = describe(name);
  if (!detail.empty()) say(out, detail);
  else if (!text.empty()) say(out, name + " - " + text);
  else say(out, name + ": no description");
  if (host_.accepts_args && host_.accepts_args(name)) say(out, "takes arguments: " + name + " ...");
}

bool LineShell::run(std::string_view line, const Output & out) {
  return runStyled(line, [&out](const StyledLine & styled) { out(styled.plain()); });
}

bool LineShell::runStyled(std::string_view line, const StyledOutput & out) {
  std::string_view rest = trim(line);
  if (rest.empty()) return true;
  size_t space = 0;
  while (space < rest.size() && !std::isspace(static_cast<unsigned char>(rest[space]))) space++;
  std::string typed(rest.substr(0, space));
  std::string args(trim(rest.substr(space)));
  std::string wanted = lower(typed);

  std::vector<std::string> all = names();
  std::vector<std::string> matches;
  for (const std::string & name : all) {
    if (lower(name) == wanted) {
      matches = {name};
      break;
    }
    if (lower(name).compare(0, wanted.size(), wanted) == 0) matches.push_back(name);
  }
  if (matches.empty()) {
    say(out, "unknown command " + typed + "; try help");
    return true;
  }
  if (matches.size() > 1) {
    std::string list;
    for (const std::string & m : matches) list += (list.empty() ? "" : ", ") + m;
    say(out, "ambiguous: " + list);
    return true;
  }
  const std::string & name = matches.front();
  bool keep_going = true;
  said_ = false;
  Say speak = [&](const std::string & text) {
    said_ = true;
    say(out, text);
  };
  // The program's command of a built-in's name is the one that runs.
  std::vector<std::string> programs_names = host_.names ? host_.names() : std::vector<std::string>();
  bool programs = std::find(programs_names.begin(), programs_names.end(), name) != programs_names.end();
  if (!programs && builtin(name, args, out, keep_going)) return keep_going;
  if (!args.empty() && !(host_.accepts_args && host_.accepts_args(name))) {
    say(out, name + " takes no arguments");
    return true;
  }
  if (!host_.execute || !host_.execute(name, args, speak)) {
    say(out, "unknown command " + typed + "; try help");
    return true;
  }
  if (!said_) say(out, "ok");
  return true;
}

}  // namespace cellui
