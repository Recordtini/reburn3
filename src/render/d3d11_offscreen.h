#pragma once
#include "render/im2d.h"

namespace reburn::render {
// First renderer slice: one indexed, vertex-colored draw into an SDR target.
// Explicit software mode makes CI independent of installed GPU drivers.
// No window, XBE execution, texture support or guest hooks in this probe.
std::vector<uint8_t> RenderOffscreen(const Draw& draw, uint32_t width,
                                   uint32_t height, bool software);
}
