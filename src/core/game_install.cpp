#include "game_install.h"

#include <algorithm>
#include <array>
#include <string>
#include <utility>

namespace reburn::core {
namespace {

std::string FoldAscii(std::string_view value)
{
  std::string folded(value);
  std::transform(folded.begin(), folded.end(), folded.begin(), [](char ch) {
    if (ch >= 'A' && ch <= 'Z') {
      return static_cast<char>(ch + ('a' - 'A'));
    }
    return ch;
  });
  return folded;
}

std::string_view FirstComponent(std::string_view value)
{
  const std::size_t separator = value.find('/');
  return value.substr(0, separator);
}

bool EndsWith(std::string_view value, std::string_view suffix)
{
  return value.size() >= suffix.size() &&
         value.compare(value.size() - suffix.size(), suffix.size(), suffix) == 0;
}

assets::AssetError RequiredAssetError(
  const assets::AssetError &source,
  std::string message
)
{
  assets::AssetError result = source;
  result.message = std::move(message) + ": " + source.message;
  return result;
}

} // namespace

GameInstall::GameInstall(
  assets::AssetCatalog catalogValue,
  std::vector<std::size_t> liveIndices,
  std::vector<std::size_t> movieIndices,
  std::size_t excludedCount
)
  : catalog(std::move(catalogValue)),
    liveAssetIndices(std::move(liveIndices)),
    movieAssetIndices(std::move(movieIndices)),
    excludedAssetCount(excludedCount)
{
}

bool IsLiveGameAssetPath(std::string_view logicalPath)
{
  const std::string folded = FoldAscii(logicalPath);
  if (folded == "default.xbe" || folded == "dashupdate.xbe" ||
      folded == "update.xbe") {
    return true;
  }

  const std::string_view first = FirstComponent(folded);
  constexpr std::array<std::string_view, 6> roots = {
    "data", "graphics", "ovid", "pveh", "sound", "tracks"
  };
  return std::find(roots.begin(), roots.end(), first) != roots.end() &&
         folded.size() > first.size();
}

bool IsLiveMovieAssetPath(std::string_view logicalPath)
{
  const std::string folded = FoldAscii(logicalPath);
  const std::string_view first = FirstComponent(folded);
  return (first == "ovid" || first == "tracks") &&
         EndsWith(folded, ".xmv");
}

assets::AssetResult<GameInstall> InspectGameInstall(
  const std::filesystem::path &gameRoot,
  const assets::AssetCatalogOptions &catalogOptions
)
{
  constexpr std::array<std::string_view, 6> requiredDirectories = {
    "Data", "Graphics", "ovid", "pveh", "sound", "Tracks"
  };
  assets::AssetResolveOptions directoryOptions;
  directoryOptions.target_type = assets::AssetTargetType::Directory;
  for (const std::string_view directory : requiredDirectories) {
    auto resolved = assets::ResolveXboxAssetPath(
      gameRoot,
      directory,
      directoryOptions
    );
    if (!resolved) {
      return assets::AssetResult<GameInstall>::Failure(RequiredAssetError(
        *resolved.error(),
        "Required Burnout 3 directory is missing"
      ));
    }
  }

  auto defaultXbe = assets::ResolveXboxAssetPath(gameRoot, "default.xbe");
  if (!defaultXbe) {
    return assets::AssetResult<GameInstall>::Failure(RequiredAssetError(
      *defaultXbe.error(),
      "Required Burnout 3 executable is missing"
    ));
  }

  auto movieWaveBank = assets::ResolveXboxAssetPath(
    gameRoot,
    "ovid/movie.xwb"
  );
  if (!movieWaveBank) {
    return assets::AssetResult<GameInstall>::Failure(RequiredAssetError(
      *movieWaveBank.error(),
      "Required external movie audio bank is missing"
    ));
  }

  auto catalogResult = assets::ScanAssetCatalog(gameRoot, catalogOptions);
  if (!catalogResult) {
    return assets::AssetResult<GameInstall>::Failure(
      std::move(*catalogResult.error())
    );
  }

  assets::AssetCatalog catalog = std::move(*catalogResult.value());
  std::vector<std::size_t> liveIndices;
  std::vector<std::size_t> movieIndices;
  liveIndices.reserve(catalog.entries().size());
  movieIndices.reserve(128);
  std::size_t excluded = 0;
  for (std::size_t index = 0; index < catalog.entries().size(); ++index) {
    const std::string &path = catalog.entries()[index].xbox_path.generic_path;
    if (!IsLiveGameAssetPath(path)) {
      ++excluded;
      continue;
    }

    liveIndices.push_back(index);
    if (IsLiveMovieAssetPath(path)) {
      movieIndices.push_back(index);
    }
  }

  return assets::AssetResult<GameInstall>::Success(GameInstall(
    std::move(catalog),
    std::move(liveIndices),
    std::move(movieIndices),
    excluded
  ));
}

} // namespace reburn::core
