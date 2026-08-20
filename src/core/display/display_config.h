#ifndef REBURN_CORE_DISPLAY_CONFIG_H
#define REBURN_CORE_DISPLAY_CONFIG_H

#include <cstdint>
#include <string>
#include <string_view>

namespace reburn::core::display {

enum class AspectMode {
  FourByThree,
  SixteenByNine,
  Stretch,
};

struct DisplayConfig {
  // These are the launcher client dimensions. The compatibility path keeps
  // the historical 640x480 default; a larger profile is opt-in until the
  // native renderer owns the backbuffer.
  std::uint32_t width = 640;
  std::uint32_t height = 480;
  bool fullscreen = false;
  AspectMode aspect = AspectMode::FourByThree;
  bool vsync = true;

  // Zero means that the backend chooses its presentation cadence. This is a
  // validated request for a future native present loop, not a timer patch for
  // the current Cxbx process.
  std::uint32_t fpsCap = 0;
};

struct DisplayConfigInput {
  // Empty values select the defaults in DisplayConfig. Width and height must
  // either both be empty or both be supplied so a typo cannot create a
  // nonsensical aspect ratio.
  std::string_view width;
  std::string_view height;
  std::string_view fullscreen;
  std::string_view aspect;
  std::string_view vsync;
  std::string_view fpsCap;
};

struct DisplayConfigResult {
  DisplayConfig config;
  std::string error;

  explicit operator bool() const noexcept { return error.empty(); }
};

DisplayConfigResult ParseDisplayConfig(const DisplayConfigInput &input);

// Parses the small launcher-owned INI format. The supported section is
// [display] (keys may also appear before any section); unknown sections and
// keys are ignored so future settings can coexist in the same file.
DisplayConfigResult ParseDisplayConfigIni(std::string_view text);

struct IntRect {
  int left = 0;
  int top = 0;
  int right = 0;
  int bottom = 0;

  int width() const noexcept { return right - left; }
  int height() const noexcept { return bottom - top; }
};

// Returns a centered destination rectangle that preserves the requested
// content aspect. Invalid/empty dimensions return an empty rectangle.
IntRect ComputeAspectFitRect(
  int containerWidth,
  int containerHeight,
  AspectMode aspect
) noexcept;

} // namespace reburn::core::display

#endif // REBURN_CORE_DISPLAY_CONFIG_H
