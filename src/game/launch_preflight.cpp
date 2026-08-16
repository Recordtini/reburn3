#include "launch_preflight.h"

#include <Windows.h>

#include <cstring>
#include <sstream>

#include "xbe_profile.h"
#include "../core/assets/asset_path.h"
#include "../core/game_install.h"
#include "../core/movies/xmv.h"

namespace reburn::b3 {
namespace {

constexpr char kMovieModeVariable[] = "REBURN_MOVIE_MODE";
constexpr char kDefaultMovieMode[] = "short";
constexpr char kFallbackMovie[] = "D:\\ovid\\englis30.xmv";

bool ReadMovieMode(std::string &mode, std::string &error)
{
  char value[16] = {};
  const DWORD length = GetEnvironmentVariableA(
    kMovieModeVariable,
    value,
    static_cast<DWORD>(sizeof(value))
  );
  if (length == 0 && GetLastError() == ERROR_ENVVAR_NOT_FOUND) {
    mode = kDefaultMovieMode;
    return true;
  }
  if (length == 0 || length >= sizeof(value)) {
    error = "REBURN_MOVIE_MODE is too long or could not be read.";
    return false;
  }
  if (_stricmp(value, "short") != 0 && _stricmp(value, "original") != 0) {
    error = "REBURN_MOVIE_MODE must be either 'short' or 'original'.";
    return false;
  }

  mode = value;
  for (char &character : mode) {
    if (character >= 'A' && character <= 'Z') {
      character = static_cast<char>(character + ('a' - 'A'));
    }
  }
  return true;
}

} // namespace

bool PrepareLaunch(
  const std::filesystem::path &xbePath,
  LaunchPreflightSummary &summary,
  std::string &error
)
{
  if (!profile::VerifyNtscU10Xbe(xbePath, error)) {
    return false;
  }

  const std::filesystem::path gameRoot = xbePath.parent_path();
  auto installResult = core::InspectGameInstall(gameRoot);
  if (!installResult) {
    const auto &assetError = *installResult.error();
    std::ostringstream message;
    message << "Game install validation failed ["
            << core::assets::AssetErrorCodeName(assetError.code)
            << "]: " << assetError.message;
    if (!assetError.xbox_path.empty()) {
      message << " (" << assetError.xbox_path << ')';
    }
    error = message.str();
    return false;
  }

  auto fallback = core::assets::ResolveXboxAssetPath(gameRoot, kFallbackMovie);
  if (!fallback) {
    error = "The short stock movie fallback is missing: " +
            fallback.error()->message;
    return false;
  }

  core::movies::XmvParseLimits limits;
  limits.maxFileBytes = 512u * 1024u * 1024u;
  auto fallbackMetadata = core::movies::ParseXmvFile(
    fallback.value()->host_path,
    limits
  );
  if (!fallbackMetadata) {
    error = "The short stock movie fallback is not a valid XMV [" +
            std::string(core::movies::XmvParseErrorCodeName(
              fallbackMetadata.error.code)) + "]: " +
            fallbackMetadata.error.message;
    return false;
  }

  std::string movieMode;
  if (!ReadMovieMode(movieMode, error)) {
    return false;
  }

  if (!SetEnvironmentVariableA(
        profile::kEnvironmentVariable,
        profile::kNtscU10Name) ||
      !SetEnvironmentVariableA(kMovieModeVariable, movieMode.c_str()) ||
      !SetEnvironmentVariableW(L"REBURN_XBE_PATH", xbePath.c_str())) {
    error = "Could not publish the validated launch configuration.";
    return false;
  }

  const core::GameInstall &install = *installResult.value();
  summary.liveAssetCount = install.liveAssetIndices.size();
  summary.excludedAssetCount = install.excludedAssetCount;
  summary.movieCount = install.movieAssetIndices.size();
  summary.fallbackDurationMs = fallbackMetadata.metadata.durationMs;
  summary.movieMode = std::move(movieMode);
  error.clear();
  return true;
}

} // namespace reburn::b3
