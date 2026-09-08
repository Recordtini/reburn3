#include "render/frame.h"
#include <cmath>
#include <stdexcept>
namespace reburn::render {
void ValidateFrame(const Frame& frame) {
    if (!frame.width || !frame.height || frame.width > 4096 || frame.height > 4096 || frame.submissions.size() > 4096)
        throw std::invalid_argument("invalid frame dimensions/count");
    for (float f : frame.clear) if (!std::isfinite(f) || f < 0 || f > 1)
        throw std::invalid_argument("invalid SDR clear color");
    uint64_t totalBytes=0;
    for (const auto& s : frame.submissions) {
        if (s.filter != Filter::Point && s.filter != Filter::Linear) throw std::invalid_argument("unsupported filter");
        if (s.blend != Blend::Opaque && s.blend != Blend::StraightAlpha) throw std::invalid_argument("unsupported blend");
        const auto& draw=s.draw;
        if (draw.vertices.empty() || draw.indices.empty() || draw.indices.size()%3 ||
            draw.vertices.size()>1048576 || draw.indices.size()>3145728)
            throw std::invalid_argument("invalid draw counts");
        for (auto i : draw.indices) if (i>=draw.vertices.size()) throw std::invalid_argument("draw index out of bounds");
        for (const auto& v : draw.vertices) {
            for (float f : v.position) if (!std::isfinite(f)) throw std::invalid_argument("invalid position");
            for (float f : v.color) if (!std::isfinite(f)) throw std::invalid_argument("invalid color");
            for (float f : v.uv) if (!std::isfinite(f)) throw std::invalid_argument("invalid UV");
            if (v.position[3]<=0) throw std::invalid_argument("invalid clip W");
        }
        totalBytes += uint64_t(draw.vertices.size())*sizeof(Vertex)+uint64_t(draw.indices.size())*4;
        if (s.texture) {
            const auto& t=*s.texture;
            if (!t.width || !t.height || t.width>4096 || t.height>4096 ||
                t.pixels.size()!=uint64_t(t.width)*t.height*4)
                throw std::invalid_argument("invalid RGBA8 texture dimensions/data");
            totalBytes+=t.pixels.size();
        }
        if (s.clip && (s.clip->left<0 || s.clip->top<0 || s.clip->right<s.clip->left ||
            s.clip->bottom<s.clip->top || uint32_t(s.clip->right)>frame.width || uint32_t(s.clip->bottom)>frame.height))
            throw std::invalid_argument("invalid frame clip rectangle");
        if (totalBytes>256ull*1024*1024) throw std::invalid_argument("frame upload budget exceeded");
    }
}
}
