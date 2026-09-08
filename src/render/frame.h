#pragma once
#include "render/im2d.h"
#include <optional>

namespace reburn::render {
// Owned, normalized SDR data. Xbox texture storage must be decoded before upload.
struct TextureRgba8 {
    uint32_t width = 0, height = 0;
    std::vector<uint8_t> pixels;
};
enum class Filter { Point, Linear };
enum class Blend { Opaque, StraightAlpha };
struct ClipRect { int32_t left, top, right, bottom; };
struct Submission {
    Draw draw;
    std::optional<TextureRgba8> texture;
    Filter filter = Filter::Point;
    Blend blend = Blend::Opaque;
    std::optional<ClipRect> clip;
};
struct Frame {
    uint32_t width = 0, height = 0;
    float clear[4]{0,0,0,1};
    std::vector<Submission> submissions;
};
// Validates the entire frame before allocating graphics resources.
void ValidateFrame(const Frame& frame);
}
