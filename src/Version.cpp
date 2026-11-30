#include <cellui/Version.h>

#ifndef CELLUI_REVISION
#define CELLUI_REVISION "unknown"
#endif

namespace cellui {

std::string versionString() { return std::string("cellui ") + CELLUI_REVISION; }

}  // namespace cellui
