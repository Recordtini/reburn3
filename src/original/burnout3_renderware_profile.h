#ifndef REBURN_ORIGINAL_BURNOUT3_RENDERWARE_PROFILE_H
#define REBURN_ORIGINAL_BURNOUT3_RENDERWARE_PROFILE_H

#include "../xbe/xbe_image.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace reburn::original {

// These are address/byte observations, not callable C++ ABI declarations.
// A successful validation never installs a hook or executes an instruction.
struct RenderWareFileCheck {
  std::string name;
  std::uint32_t address = 0;
  std::vector<std::uint8_t> expectedBytes;
  bool requireExecutable = false;
};

struct RenderWareRuntimeRegion {
  std::string name;
  std::uint32_t address = 0;
  std::uint32_t size = 0;
};

enum class RenderWareBoundaryKind {
  DeviceCallback,
  StandardFunction,
  PipelineNodeBody,
};

struct RenderWareBoundarySlot {
  std::string name;
  RenderWareBoundaryKind kind = RenderWareBoundaryKind::DeviceCallback;
  std::uint32_t address = 0;
  // Known source callback, when established by the static template. This is
  // not the slot's initial value: most device slots are zero-fill until the
  // original engine initializes them. Live values must be checked separately.
  std::optional<std::uint32_t> originalTarget;
};

struct RenderWareBoundaryProfile {
  xbe::ImageProfile image;
  std::vector<RenderWareFileCheck> fileChecks;
  std::vector<RenderWareRuntimeRegion> runtimeRegions;
  std::vector<RenderWareBoundarySlot> runtimeSlots;
};

struct RenderWareBoundaryValidation {
  bool matches = false;
  std::size_t verifiedFileChecks = 0;
  // All-or-nothing output: empty on any identity, byte, or range failure.
  // "Prepared" means statically located; the callback ABI is still unverified.
  std::vector<RenderWareBoundarySlot> preparedBoundaries;
  std::vector<std::string> mismatches;
};

const RenderWareBoundaryProfile &Burnout3RenderWareProfile();

// image must be the ParseXbe result for source. The source hash is recalculated
// to prevent accepting bytes changed after parsing. Every byte read uses the
// parser's VA-to-file mapping plus an independent source bounds check.
RenderWareBoundaryValidation ValidateRenderWareProfile(
  const xbe::Image &image,
  xbe::ByteView source,
  const RenderWareBoundaryProfile &profile
);

} // namespace reburn::original

#endif // REBURN_ORIGINAL_BURNOUT3_RENDERWARE_PROFILE_H
