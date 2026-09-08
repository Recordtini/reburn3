#pragma once
#include <cstddef>
#include <cstdint>
#include <vector>

namespace reburn::render {
// Backend-neutral clip coordinates; no guest pointers may outlive decoding.
struct Vertex { float position[4]; float color[4]; float uv[2]; };
struct Draw { std::vector<Vertex> vertices; std::vector<uint32_t> indices; };
// Xbox Im2D: x,y,z,rhw,ARGB,u,v, seven little-endian DWORDs.
// Only triangle list (3), strip (4), and fan (5) are supported here.
Draw DecodeIm2D(const uint8_t* bytes, size_t size, uint32_t count,
                uint32_t primitive, float viewportWidth, float viewportHeight);
}
