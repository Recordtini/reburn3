#include "render/im2d.h"
#include <cmath>
#include <cstring>
#include <stdexcept>

namespace reburn::render {
namespace {
uint32_t Word(const uint8_t* p) {
    return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24;
}
float Real(const uint8_t* p) {
    uint32_t w = Word(p); float f; std::memcpy(&f, &w, 4);
    if (!std::isfinite(f)) throw std::invalid_argument("nonfinite Im2D vertex");
    return f;
}
}
Draw DecodeIm2D(const uint8_t* bytes, size_t size, uint32_t count,
                uint32_t primitive, float width, float height) {
    if (!bytes || count < 3 || count > 1048576 || size / 28 < count ||
        !std::isfinite(width) || !std::isfinite(height) || width <= 0 || height <= 0 ||
        primitive < 3 || primitive > 5 || (primitive == 3 && count % 3))
        throw std::invalid_argument("unsupported or truncated Im2D draw");
    Draw draw;
    draw.vertices.reserve(count);
    for (uint32_t i = 0; i < count; ++i) {
        const auto* p = bytes + size_t(i) * 28;
        const float x = Real(p), y = Real(p+4), z = Real(p+8), rhw = Real(p+12);
        if (rhw <= 0 || z < 0 || z > 1) throw std::invalid_argument("invalid Im2D depth/rhw");
        const float w = 1 / rhw;
        const uint32_t c = Word(p+16);
        // D3D8 integer pixel centers -> D3D11 half-integer pixel centers.
        Vertex v{{((x + 0.5f) * 2 / width - 1) * w,
                  (1 - (y + 0.5f) * 2 / height) * w, z*w, w},
                 {float((c>>16)&255)/255, float((c>>8)&255)/255,
                  float(c&255)/255, float(c>>24)/255}, {Real(p+20), Real(p+24)}};
        for (float f : v.position) if (!std::isfinite(f)) throw std::invalid_argument("Im2D clip overflow");
        draw.vertices.push_back(v);
    }
    if (primitive == 3) {
        for (uint32_t i = 0; i < count; ++i) draw.indices.push_back(i);
    } else {
        for (uint32_t i = 2; i < count; ++i) {
            draw.indices.push_back(primitive == 5 ? 0 : ((i & 1) ? i-1 : i-2));
            draw.indices.push_back(primitive == 5 ? i-1 : ((i & 1) ? i-2 : i-1));
            draw.indices.push_back(i);
        }
    }
    return draw;
}
}
