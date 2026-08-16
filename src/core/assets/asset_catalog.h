#pragma once

#include "asset_path.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace reburn::core::assets {

enum class AssetEntryType {
  RegularFile,
  Directory,
};

enum class AssetSymlinkPolicy {
  Reject,
  Skip,
};

struct AssetMetadata {
  XboxAssetPath xbox_path;
  std::filesystem::path host_path;
  AssetEntryType type = AssetEntryType::RegularFile;
  std::uintmax_t size_bytes = 0;
  std::filesystem::file_time_type modified_time{};
  // The first component below the game root has depth 1.
  std::size_t depth = 0;
};

struct AssetCatalogOptions {
  // The scan fails instead of silently truncating if an entry exists below
  // this depth. A value of 0 permits only an empty root directory.
  std::size_t max_depth = 32;
  // Counts every encountered file-system entry, including directories and
  // skipped symlinks, so ignored entries cannot bypass the bound.
  std::size_t max_entries = 100000;
  bool include_directories = false;
  AssetSymlinkPolicy symlink_policy = AssetSymlinkPolicy::Reject;
  // Special host objects (sockets, devices, and similar objects) are rejected
  // by default because they are not portable game assets.
  bool skip_unsupported_file_types = false;
};

namespace detail {
struct AssetCatalogBuilder;
}

class AssetCatalog {
public:
  const std::filesystem::path &root() const noexcept;
  const std::vector<AssetMetadata> &entries() const noexcept;

  // Lookup is ASCII case-insensitive, matching the paths present on original
  // Xbox game media. Catalog construction rejects case-colliding entries.
  AssetResult<const AssetMetadata *> Find(
    std::string_view xbox_path,
    char mapped_drive = 'D'
  ) const;

private:
  friend struct detail::AssetCatalogBuilder;

  AssetCatalog(
    std::filesystem::path root,
    std::vector<AssetMetadata> entries
  );

  std::filesystem::path root_;
  std::vector<AssetMetadata> entries_;
  std::unordered_map<std::string, std::size_t> folded_index_;
};

// Scans without following directory symlinks. Results are globally sorted by
// case-folded Xbox path, with the original path as a stable tie-breaker.
AssetResult<AssetCatalog> ScanAssetCatalog(
  const std::filesystem::path &game_root,
  const AssetCatalogOptions &options = {}
);

} // namespace reburn::core::assets
