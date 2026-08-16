#pragma once

#include "asset_error.h"

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace reburn::core::assets {

// Canonical Xbox asset paths always use forward slashes, have no drive prefix,
// and contain neither "." nor ".." components.
struct XboxAssetPath {
  std::string generic_path;
  std::vector<std::string> components;
};

enum class AssetTargetType {
  Any,
  RegularFile,
  Directory,
};

struct AssetResolveOptions {
  // D: is the Xbox optical-disc mapping used by Burnout 3. Other virtual
  // drives require an explicit, separate host-root mapping and are rejected.
  char mapped_drive = 'D';
  AssetTargetType target_type = AssetTargetType::RegularFile;
};

struct ResolvedAssetPath {
  XboxAssetPath xbox_path;
  std::filesystem::path host_path;
};

// Accepts a disc-rooted path such as D:\\ovid\\foo.xmv, the matching Xbox
// kernel form \\Device\\CdRom0\\ovid\\foo.xmv, or a relative path such as
// ovid/foo.xmv. Other host/UNC/device paths, drive-relative paths, unsupported
// drives, and every ".." component are rejected.
AssetResult<XboxAssetPath> NormalizeXboxAssetPath(
  std::string_view input,
  char mapped_drive = 'D'
);

// Resolves each path component case-insensitively. This deliberately detects
// case-colliding files rather than choosing one arbitrarily, and verifies that
// symlinks cannot escape game_root.
AssetResult<ResolvedAssetPath> ResolveXboxAssetPath(
  const std::filesystem::path &game_root,
  std::string_view xbox_path,
  const AssetResolveOptions &options = {}
);

} // namespace reburn::core::assets
