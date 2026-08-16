#include "asset_catalog.h"

#include <algorithm>
#include <system_error>
#include <unordered_map>
#include <utility>

namespace reburn::core::assets {
namespace {

namespace fs = std::filesystem;

AssetError MakeError(
  AssetErrorCode code,
  std::string message,
  std::string xbox_path = {},
  fs::path host_path = {}
)
{
  return {code, std::move(message), std::move(xbox_path), std::move(host_path)};
}

char FoldAscii(char value) noexcept
{
  if (value >= 'A' && value <= 'Z') {
    return static_cast<char>(value + ('a' - 'A'));
  }
  return value;
}

std::string FoldAscii(std::string_view value)
{
  std::string folded(value);
  std::transform(folded.begin(), folded.end(), folded.begin(), [](char ch) {
    return FoldAscii(ch);
  });
  return folded;
}

bool IsWithinRoot(const fs::path &root, const fs::path &candidate) noexcept
{
  auto root_part = root.begin();
  auto candidate_part = candidate.begin();
  for (; root_part != root.end(); ++root_part, ++candidate_part) {
    if (candidate_part == candidate.end() || *root_part != *candidate_part) {
      return false;
    }
  }
  return true;
}

struct PendingDirectory {
  fs::path host_path;
  std::vector<std::string> components;
  std::size_t depth = 0;
};

std::string JoinComponents(const std::vector<std::string> &components)
{
  std::string result;
  for (const std::string &component : components) {
    if (!result.empty()) {
      result.push_back('/');
    }
    result.append(component);
  }
  return result;
}

AssetResult<fs::path> CanonicalGameRoot(const fs::path &game_root)
{
  if (game_root.empty()) {
    return AssetResult<fs::path>::Failure(MakeError(
      AssetErrorCode::InvalidArgument,
      "The host game root is empty."
    ));
  }

  std::error_code error;
  const bool exists = fs::exists(game_root, error);
  if (error) {
    return AssetResult<fs::path>::Failure(MakeError(
      AssetErrorCode::FilesystemError,
      "Could not inspect the host game root: " + error.message(),
      {},
      game_root
    ));
  }
  if (!exists) {
    return AssetResult<fs::path>::Failure(MakeError(
      AssetErrorCode::RootNotFound,
      "The host game root does not exist.",
      {},
      game_root
    ));
  }

  const bool is_directory = fs::is_directory(game_root, error);
  if (error) {
    return AssetResult<fs::path>::Failure(MakeError(
      AssetErrorCode::FilesystemError,
      "Could not inspect the host game root type: " + error.message(),
      {},
      game_root
    ));
  }
  if (!is_directory) {
    return AssetResult<fs::path>::Failure(MakeError(
      AssetErrorCode::RootNotDirectory,
      "The host game root is not a directory.",
      {},
      game_root
    ));
  }

  fs::path canonical_root = fs::canonical(game_root, error);
  if (error) {
    return AssetResult<fs::path>::Failure(MakeError(
      AssetErrorCode::FilesystemError,
      "Could not canonicalize the host game root: " + error.message(),
      {},
      game_root
    ));
  }
  return AssetResult<fs::path>::Success(std::move(canonical_root));
}

AssetResult<XboxAssetPath> XboxPathFromComponents(
  const std::vector<std::string> &components,
  const fs::path &host_path
)
{
  const std::string joined = JoinComponents(components);
  auto normalized = NormalizeXboxAssetPath(joined);
  if (!normalized) {
    AssetError error = std::move(*normalized.error());
    error.host_path = host_path;
    error.message = "A host entry cannot be represented as a portable Xbox asset path: " +
      error.message;
    return AssetResult<XboxAssetPath>::Failure(std::move(error));
  }
  return normalized;
}

} // namespace

namespace detail {

struct AssetCatalogBuilder {
  static AssetCatalog Build(
    fs::path root,
    std::vector<AssetMetadata> entries
  )
  {
    return AssetCatalog(std::move(root), std::move(entries));
  }
};

} // namespace detail

AssetCatalog::AssetCatalog(
  fs::path root,
  std::vector<AssetMetadata> entries
)
  : root_(std::move(root)), entries_(std::move(entries))
{
  for (std::size_t index = 0; index < entries_.size(); ++index) {
    folded_index_.emplace(
      FoldAscii(entries_[index].xbox_path.generic_path),
      index
    );
  }
}

const fs::path &AssetCatalog::root() const noexcept
{
  return root_;
}

const std::vector<AssetMetadata> &AssetCatalog::entries() const noexcept
{
  return entries_;
}

AssetResult<const AssetMetadata *> AssetCatalog::Find(
  std::string_view xbox_path,
  char mapped_drive
) const
{
  auto normalized = NormalizeXboxAssetPath(xbox_path, mapped_drive);
  if (!normalized) {
    return AssetResult<const AssetMetadata *>::Failure(
      std::move(*normalized.error())
    );
  }

  const std::string folded = FoldAscii(normalized.value()->generic_path);
  const auto match = folded_index_.find(folded);
  if (match == folded_index_.end()) {
    return AssetResult<const AssetMetadata *>::Failure(MakeError(
      AssetErrorCode::PathNotFound,
      "The Xbox asset is not present in this catalog.",
      normalized.value()->generic_path,
      root_ / fs::u8path(normalized.value()->generic_path)
    ));
  }

  return AssetResult<const AssetMetadata *>::Success(
    &entries_[match->second]
  );
}

AssetResult<AssetCatalog> ScanAssetCatalog(
  const fs::path &game_root,
  const AssetCatalogOptions &options
)
{
  auto root_result = CanonicalGameRoot(game_root);
  if (!root_result) {
    return AssetResult<AssetCatalog>::Failure(
      std::move(*root_result.error())
    );
  }
  fs::path canonical_root = std::move(*root_result.value());

  std::vector<AssetMetadata> assets;
  std::unordered_map<std::string, std::string> seen_paths;
  std::unordered_map<std::string, std::string> visited_directories;
  visited_directories.emplace(
    FoldAscii(canonical_root.generic_u8string()),
    std::string{}
  );
  std::vector<PendingDirectory> pending;
  pending.push_back({canonical_root, {}, 0});
  std::size_t encountered_entries = 0;

  while (!pending.empty()) {
    PendingDirectory directory = std::move(pending.back());
    pending.pop_back();

    std::error_code error;
    fs::directory_iterator iterator(directory.host_path, error);
    const fs::directory_iterator end;
    if (error) {
      return AssetResult<AssetCatalog>::Failure(MakeError(
        AssetErrorCode::FilesystemError,
        "Could not enumerate the asset catalog directory: " + error.message(),
        JoinComponents(directory.components),
        directory.host_path
      ));
    }

    std::vector<fs::directory_entry> children;
    while (iterator != end) {
      children.push_back(*iterator);
      iterator.increment(error);
      if (error) {
        return AssetResult<AssetCatalog>::Failure(MakeError(
          AssetErrorCode::FilesystemError,
          "Could not continue enumerating the asset catalog directory: " + error.message(),
          JoinComponents(directory.components),
          directory.host_path
        ));
      }
    }

    std::sort(children.begin(), children.end(), [](const auto &left, const auto &right) {
      const std::string left_name = left.path().filename().generic_u8string();
      const std::string right_name = right.path().filename().generic_u8string();
      const std::string left_folded = FoldAscii(left_name);
      const std::string right_folded = FoldAscii(right_name);
      if (left_folded != right_folded) {
        return left_folded < right_folded;
      }
      return left_name < right_name;
    });

    std::vector<PendingDirectory> child_directories;
    for (const fs::directory_entry &child : children) {
      ++encountered_entries;
      if (encountered_entries > options.max_entries) {
        return AssetResult<AssetCatalog>::Failure(MakeError(
          AssetErrorCode::EntryLimitExceeded,
          "The asset catalog entry limit was exceeded.",
          JoinComponents(directory.components),
          child.path()
        ));
      }

      const std::size_t child_depth = directory.depth + 1;
      const std::string name = child.path().filename().generic_u8string();
      std::vector<std::string> child_components = directory.components;
      child_components.push_back(name);

      auto xbox_path_result = XboxPathFromComponents(
        child_components,
        child.path()
      );
      if (!xbox_path_result) {
        return AssetResult<AssetCatalog>::Failure(
          std::move(*xbox_path_result.error())
        );
      }
      XboxAssetPath xbox_path = std::move(*xbox_path_result.value());

      if (child_depth > options.max_depth) {
        return AssetResult<AssetCatalog>::Failure(MakeError(
          AssetErrorCode::RecursionLimitExceeded,
          "The asset catalog recursion depth was exceeded.",
          xbox_path.generic_path,
          child.path()
        ));
      }

      const std::string folded_path = FoldAscii(xbox_path.generic_path);
      const auto collision = seen_paths.find(folded_path);
      if (collision != seen_paths.end() &&
          collision->second != xbox_path.generic_path) {
        return AssetResult<AssetCatalog>::Failure(MakeError(
          AssetErrorCode::CaseCollision,
          "Two host entries differ only by ASCII case and map to the same Xbox asset path: " +
            collision->second + " and " + xbox_path.generic_path,
          xbox_path.generic_path,
          child.path()
        ));
      }
      seen_paths.emplace(folded_path, xbox_path.generic_path);

      const fs::file_status status = child.symlink_status(error);
      if (error) {
        return AssetResult<AssetCatalog>::Failure(MakeError(
          AssetErrorCode::FilesystemError,
          "Could not inspect an asset catalog entry: " + error.message(),
          xbox_path.generic_path,
          child.path()
        ));
      }

      if (fs::is_symlink(status)) {
        if (options.symlink_policy == AssetSymlinkPolicy::Reject) {
          return AssetResult<AssetCatalog>::Failure(MakeError(
            AssetErrorCode::SymlinkNotAllowed,
            "Asset catalog scans do not follow symlinks.",
            xbox_path.generic_path,
            child.path()
          ));
        }
        continue;
      }

      if (fs::is_directory(status)) {
        fs::path canonical_directory = fs::canonical(child.path(), error);
        if (error) {
          return AssetResult<AssetCatalog>::Failure(MakeError(
            AssetErrorCode::FilesystemError,
            "Could not canonicalize an asset directory: " + error.message(),
            xbox_path.generic_path,
            child.path()
          ));
        }
        if (!IsWithinRoot(canonical_root, canonical_directory)) {
          return AssetResult<AssetCatalog>::Failure(MakeError(
            AssetErrorCode::PathEscapesRoot,
            "An asset directory escapes the host game root through a link or junction.",
            xbox_path.generic_path,
            canonical_directory
          ));
        }

        const std::string canonical_key = FoldAscii(
          canonical_directory.generic_u8string()
        );
        const auto visited = visited_directories.find(canonical_key);
        if (visited != visited_directories.end()) {
          if (options.symlink_policy == AssetSymlinkPolicy::Reject) {
            return AssetResult<AssetCatalog>::Failure(MakeError(
              AssetErrorCode::SymlinkNotAllowed,
              "Multiple asset paths resolve to the same host directory; following the alias could create a scan cycle.",
              xbox_path.generic_path,
              child.path()
            ));
          }
          continue;
        }
        visited_directories.emplace(canonical_key, xbox_path.generic_path);

        if (options.include_directories) {
          const fs::file_time_type modified = child.last_write_time(error);
          if (error) {
            return AssetResult<AssetCatalog>::Failure(MakeError(
              AssetErrorCode::FilesystemError,
              "Could not read an asset directory timestamp: " + error.message(),
              xbox_path.generic_path,
              child.path()
            ));
          }
          assets.push_back({
            xbox_path,
            child.path(),
            AssetEntryType::Directory,
            0,
            modified,
            child_depth,
          });
        }

        child_directories.push_back({
          std::move(canonical_directory),
          std::move(child_components),
          child_depth,
        });
        continue;
      }

      if (fs::is_regular_file(status)) {
        const std::uintmax_t size = child.file_size(error);
        if (error) {
          return AssetResult<AssetCatalog>::Failure(MakeError(
            AssetErrorCode::FilesystemError,
            "Could not read an asset file size: " + error.message(),
            xbox_path.generic_path,
            child.path()
          ));
        }
        const fs::file_time_type modified = child.last_write_time(error);
        if (error) {
          return AssetResult<AssetCatalog>::Failure(MakeError(
            AssetErrorCode::FilesystemError,
            "Could not read an asset file timestamp: " + error.message(),
            xbox_path.generic_path,
            child.path()
          ));
        }

        assets.push_back({
          std::move(xbox_path),
          child.path(),
          AssetEntryType::RegularFile,
          size,
          modified,
          child_depth,
        });
        continue;
      }

      if (!options.skip_unsupported_file_types) {
        return AssetResult<AssetCatalog>::Failure(MakeError(
          AssetErrorCode::UnsupportedFileType,
          "The host entry is not a regular file or directory.",
          xbox_path.generic_path,
          child.path()
        ));
      }
    }

    // The pending list is LIFO. Reverse insertion preserves deterministic
    // ascending traversal, which also makes the first reported error stable.
    for (auto child = child_directories.rbegin();
         child != child_directories.rend();
         ++child) {
      pending.push_back(std::move(*child));
    }
  }

  std::sort(assets.begin(), assets.end(), [](const AssetMetadata &left, const AssetMetadata &right) {
    const std::string left_folded = FoldAscii(left.xbox_path.generic_path);
    const std::string right_folded = FoldAscii(right.xbox_path.generic_path);
    if (left_folded != right_folded) {
      return left_folded < right_folded;
    }
    return left.xbox_path.generic_path < right.xbox_path.generic_path;
  });

  return AssetResult<AssetCatalog>::Success(
    detail::AssetCatalogBuilder::Build(
      std::move(canonical_root),
      std::move(assets)
    )
  );
}

} // namespace reburn::core::assets
