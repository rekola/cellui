#pragma once

#include <cellui/StyledText.h>
#include <cellui/term/Capabilities.h>

#include <string>

namespace cellui::term {

// The colour depth a terminal program may use without asking it, from the environment: CELLUI_COLORS ("none",
// "8", "16", "256", "24bit") wins, then COLORTERM (truecolor, 24bit), then a 256color TERM, else 16 colours
// (8 for the Linux console and a few others). NONE for TERM unset or dumb. The full-screen terminal asks the
// terminal itself; a program that only writes lines does not.
ColorDepth colorDepthFromEnvironment(const Environment & env);
inline ColorDepth colorDepthFromEnvironment() { return colorDepthFromEnvironment(Environment::fromProcess()); }

// `line` as text with SGR codes for its spans' looks (roleLook() of the styles, or the span's own colour) at
// the depth: bold for a strong role, and colour as the depth allows it. NONE gives the plain text.
std::string renderSgr(const StyledLine & line, const StyleProvider & styles, ColorDepth depth);

}  // namespace cellui::term
