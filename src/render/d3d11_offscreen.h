#pragma once
#include "render/frame.h"

namespace reburn::render {
// Ordered, optionally textured Im2D-style draws into an SDR target.
// Explicit software mode makes CI independent of installed GPU drivers.
// No window, XBE execution or guest hooks in this probe.
std::vector<uint8_t> RenderOffscreen(const Frame& frame, bool software);
std::vector<uint8_t> RenderOffscreen(const Draw& draw, uint32_t width,
                                   uint32_t height, bool software);
}
