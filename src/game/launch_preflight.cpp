#include "launch_preflight.h"

#include <Windows.h>

#include <cstring>
#include <cstdlib>
#include <limits>
#include <sstream>
#include <vector>

#include "xbe_profile.h"
#include "../core/assets/asset_path.h"
#include "../core/game_install.h"
#include "../core/movies/xmv.h"

namespace reburn::b3 {
namespace {

constexpr char kMovieModeVariable[] = "REBURN_MOVIE_MODE";
constexpr char kDefaultMovieMode[] = "short";
constexpr char kFallbackMovie[] = "D:\\ovid\\englis30.xmv";
constexpr char kNativeMovieIdVariable[] = "REBURN_NATIVE_MOVIE_ID";
constexpr wchar_t kFfmpegPathVariable[] = L"REBURN_FFMPEG_PATH";
constexpr std::size_t kMovieIdCount = 129;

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
  if (_stricmp(value, "short") != 0 && _stricmp(value, "original") != 0 &&
      _stricmp(value, "native") != 0) {
    error =
      "REBURN_MOVIE_MODE must be 'short', 'original', or 'native'.";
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

bool IsFiniteMovieId(std::size_t id)
{
  return id <= 25 || (id >= 27 && id <= 33) ||
         (id >= 35 && id <= 81);
}

bool ReadNativeMovieConfiguration(
  std::size_t &movieId,
  std::filesystem::path &ffmpegPath,
  std::string &error
)
{
  char idText[16] = {};
  DWORD idLength = GetEnvironmentVariableA(
    kNativeMovieIdVariable,
    idText,
    static_cast<DWORD>(sizeof(idText))
  );
  if (idLength == 0 && GetLastError() == ERROR_ENVVAR_NOT_FOUND) {
    idText[0] = '1';
    idText[1] = '9';
    idLength = 2;
  }
  if (idLength == 0 || idLength >= sizeof(idText)) {
    error = "REBURN_NATIVE_MOVIE_ID is invalid or too long.";
    return false;
  }

  char *end = nullptr;
  const unsigned long parsed = std::strtoul(idText, &end, 10);
  if (end == idText || *end != '\0' || parsed >= kMovieIdCount ||
      !IsFiniteMovieId(static_cast<std::size_t>(parsed))) {
    error =
      "REBURN_NATIVE_MOVIE_ID must name one of the 80 finite movie IDs.";
    return false;
  }

  const DWORD pathLength = GetEnvironmentVariableW(
    kFfmpegPathVariable, nullptr, 0);
  if (pathLength <= 1) {
    error =
      "Native movie mode requires REBURN_FFMPEG_PATH to point to ffmpeg.exe.";
    return false;
  }
  std::vector<wchar_t> pathText(static_cast<std::size_t>(pathLength) + 1);
  const DWORD copiedLength = GetEnvironmentVariableW(
    kFfmpegPathVariable,
    pathText.data(),
    static_cast<DWORD>(pathText.size())
  );
  if (copiedLength == 0 || copiedLength >= pathText.size()) {
    error = "REBURN_FFMPEG_PATH could not be read.";
    return false;
  }

  ffmpegPath = std::filesystem::path(pathText.data());
  std::error_code filesystemError;
  if (!std::filesystem::is_regular_file(ffmpegPath, filesystemError) ||
      filesystemError) {
    error = "REBURN_FFMPEG_PATH does not name a readable ffmpeg executable.";
    return false;
  }

  movieId = static_cast<std::size_t>(parsed);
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

  std::string movieMode;
  if (!ReadMovieMode(movieMode, error)) {
    return false;
  }

  std::uint32_t fallbackDurationMs = 0;
  if (movieMode == "short") {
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
    fallbackDurationMs = fallbackMetadata.metadata.durationMs;
  }

  std::size_t nativeMovieId = (std::numeric_limits<std::size_t>::max)();
  std::filesystem::path ffmpegPath;
  if (movieMode == "native" && !ReadNativeMovieConfiguration(
        nativeMovieId, ffmpegPath, error)) {
    return false;
  }

  const std::string nativeMovieIdText = movieMode == "native"
    ? std::to_string(nativeMovieId)
    : std::string{};

  if (!SetEnvironmentVariableA(
        profile::kEnvironmentVariable,
        profile::kNtscU10Name) ||
      !SetEnvironmentVariableA(kMovieModeVariable, movieMode.c_str()) ||
      !SetEnvironmentVariableA(
        kNativeMovieIdVariable,
        movieMode == "native" ? nativeMovieIdText.c_str() : nullptr) ||
      !SetEnvironmentVariableW(L"REBURN_XBE_PATH", xbePath.c_str())) {
    error = "Could not publish the validated launch configuration.";
    return false;
  }

  const core::GameInstall &install = *installResult.value();
  summary.liveAssetCount = install.liveAssetIndices.size();
  summary.excludedAssetCount = install.excludedAssetCount;
  summary.movieCount = install.movieAssetIndices.size();
  summary.fallbackDurationMs = fallbackDurationMs;
  summary.movieMode = std::move(movieMode);
  summary.nativeMovieId = nativeMovieId;
  summary.ffmpegPath = std::move(ffmpegPath);
  error.clear();
  return true;
}

} // namespace reburn::b3
