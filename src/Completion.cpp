#include <cellui/Completion.h>

#include <algorithm>
#include <cctype>

namespace cellui {

Completion completeAmong(std::string_view typed, const std::vector<std::string> & matches) {
  Completion out{std::string(typed), ""};
  if (matches.empty()) {
    out.note = "[No match]";
    return out;
  }
  std::string common = matches.front();
  for (const std::string & m : matches) {
    size_t n = 0;
    while (n < common.size() && n < m.size() && common[n] == m[n]) n++;
    common.resize(n);
  }
  if (common.size() > typed.size()) out.text = common;
  else if (matches.size() == 1) out.note = "[Sole completion]";
  return out;
}

Completion completeName(std::string_view typed, const std::vector<std::string> & names) {
  auto same = [](char a, char b) { return std::tolower(static_cast<unsigned char>(a)) == std::tolower(static_cast<unsigned char>(b)); };
  std::vector<std::string> matches;
  for (const std::string & name : names) {
    if (name.size() >= typed.size() && std::equal(typed.begin(), typed.end(), name.begin(), same)) matches.push_back(name);
  }
  return completeAmong(typed, matches);
}

}  // namespace cellui
