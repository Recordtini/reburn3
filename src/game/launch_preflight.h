#ifndef REBURN_LAUNCH_PREFLIGHT_H
#define REBURN_LAUNCH_PREFLIGHT_H

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <string>

namespace reburn::b3 {

struct LaunchPreflightSummary {
  std::size_t liveAssetCount = 0;
  std::size_t excludedAssetCount = 0;
  std::size_t movieCount = 0;
  std::uint32_t fallbackDurationMs = 0;
  std::string movieMode;
  std::size_t nativeMovieId = (std::numeric_limits<std::size_t>::max)();
  std::filesystem::path ffmpegPath;
};

bool PrepareLaunch(
  const std::filesystem::path &xbePath,
  LaunchPreflightSummary &summary,
  std::string &error
);

} // namespace reburn::b3

#endif // REBURN_LAUNCH_PREFLIGHT_H
