#pragma once

#include "assets/asset_catalog.h"

#include <cstddef>
#include <filesystem>
#include <string_view>
#include <vector>

namespace reburn::core {

// A validated, host-independent view of the original disc tree. The raw
// catalog remains available for diagnostics, while liveAssetIndices excludes
// unrelated top-level folders such as local backup directories.
struct GameInstall {
  GameInstall(
    assets::AssetCatalog catalogValue,
    std::vector<std::size_t> liveIndices,
    std::vector<std::size_t> movieIndices,
    std::size_t excludedCount
  );

  assets::AssetCatalog catalog;
  std::vector<std::size_t> liveAssetIndices;
  std::vector<std::size_t> movieAssetIndices;
  std::size_t excludedAssetCount = 0;
};

bool IsLiveGameAssetPath(std::string_view logicalPath);
bool IsLiveMovieAssetPath(std::string_view logicalPath);

assets::AssetResult<GameInstall> InspectGameInstall(
  const std::filesystem::path &gameRoot,
  const assets::AssetCatalogOptions &catalogOptions = {}
);

} // namespace reburn::core
