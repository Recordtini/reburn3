#include "asset_path.h"

#include <algorithm>
#include <cctype>
#include <system_error>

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

bool IsAsciiAlpha(char value) noexcept
{
  const char folded = FoldAscii(value);
  return folded >= 'a' && folded <= 'z';
}

bool IsInvalidXboxFilenameCharacter(unsigned char value) noexcept
{
  if (value < 0x20) {
    return true;
  }

  switch (value) {
  case '<':
  case '>':
  case ':':
  case '"':
  case '|':
  case '?':
  case '*':
    return true;
  default:
    return false;
  }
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

} // namespace

AssetResult<XboxAssetPath> NormalizeXboxAssetPath(
  std::string_view input,
  char mapped_drive
)
{
  const std::string original(input);
  if (input.empty()) {
    return AssetResult<XboxAssetPath>::Failure(MakeError(
      AssetErrorCode::InvalidXboxPath,
      "The Xbox asset path is empty."
    ));
  }
  if (!IsAsciiAlpha(mapped_drive)) {
    return AssetResult<XboxAssetPath>::Failure(MakeError(
      AssetErrorCode::InvalidArgument,
      "The mapped Xbox drive must be an ASCII letter.",
      original
    ));
  }

  std::string path(input);
  if (path.find('\0') != std::string::npos) {
    return AssetResult<XboxAssetPath>::Failure(MakeError(
      AssetErrorCode::InvalidXboxPath,
      "The Xbox asset path contains a null byte.",
      original
    ));
  }

  std::replace(path.begin(), path.end(), '\\', '/');

  const std::string folded_path = FoldAscii(path);
  constexpr std::string_view devicePrefix = "/device/cdrom0/";
  constexpr std::string_view doubleSlashDevicePrefix = "//device/cdrom0/";
  if (folded_path.rfind(doubleSlashDevicePrefix, 0) == 0) {
    path.erase(0, doubleSlashDevicePrefix.size());
  } else if (folded_path.rfind(devicePrefix, 0) == 0) {
    path.erase(0, devicePrefix.size());
  }

  if (path.rfind("//", 0) == 0) {
    return AssetResult<XboxAssetPath>::Failure(MakeError(
      AssetErrorCode::HostAbsolutePath,
      "UNC and device paths cannot be mapped as Xbox assets.",
      original
    ));
  }

  if (path.size() >= 2 && IsAsciiAlpha(path[0]) && path[1] == ':') {
    if (FoldAscii(path[0]) != FoldAscii(mapped_drive)) {
      return AssetResult<XboxAssetPath>::Failure(MakeError(
        AssetErrorCode::UnsupportedXboxDrive,
        "The Xbox path uses a drive that is not mapped to this game root.",
        original
      ));
    }
    if (path.size() == 2 || path[2] != '/') {
      return AssetResult<XboxAssetPath>::Failure(MakeError(
        AssetErrorCode::InvalidXboxPath,
        "Xbox drive-relative paths are ambiguous; use a drive-rooted path such as D:\\ovid\\file.xmv.",
        original
      ));
    }

    std::size_t first_component = 2;
    while (first_component < path.size() && path[first_component] == '/') {
      ++first_component;
    }
    path.erase(0, first_component);
  } else if (!path.empty() && path[0] == '/') {
    return AssetResult<XboxAssetPath>::Failure(MakeError(
      AssetErrorCode::HostAbsolutePath,
      "Host-absolute paths cannot be mapped as Xbox assets.",
      original
    ));
  }

  XboxAssetPath normalized;
  std::size_t begin = 0;
  while (begin <= path.size()) {
    const std::size_t end = path.find('/', begin);
    const std::size_t count =
      end == std::string::npos ? path.size() - begin : end - begin;
    const std::string component = path.substr(begin, count);

    if (!component.empty() && component != ".") {
      if (component == "..") {
        return AssetResult<XboxAssetPath>::Failure(MakeError(
          AssetErrorCode::TraversalNotAllowed,
          "Parent-directory components are not allowed in Xbox asset paths.",
          original
        ));
      }

      const auto invalid = std::find_if(
        component.begin(),
        component.end(),
        [](char value) {
          return IsInvalidXboxFilenameCharacter(
            static_cast<unsigned char>(value)
          );
        }
      );
      if (invalid != component.end()) {
        return AssetResult<XboxAssetPath>::Failure(MakeError(
          AssetErrorCode::InvalidXboxPath,
          "An Xbox path component contains a reserved or control character.",
          original
        ));
      }

      normalized.components.push_back(component);
    }

    if (end == std::string::npos) {
      break;
    }
    begin = end + 1;
  }

  if (normalized.components.empty()) {
    return AssetResult<XboxAssetPath>::Failure(MakeError(
      AssetErrorCode::InvalidXboxPath,
      "The Xbox asset path does not name an asset.",
      original
    ));
  }

  for (const std::string &component : normalized.components) {
    if (!normalized.generic_path.empty()) {
      normalized.generic_path.push_back('/');
    }
    normalized.generic_path.append(component);
  }

  return AssetResult<XboxAssetPath>::Success(std::move(normalized));
}

AssetResult<ResolvedAssetPath> ResolveXboxAssetPath(
  const fs::path &game_root,
  std::string_view xbox_path,
  const AssetResolveOptions &options
)
{
  auto normalized_result = NormalizeXboxAssetPath(
    xbox_path,
    options.mapped_drive
  );
  if (!normalized_result) {
    return AssetResult<ResolvedAssetPath>::Failure(
      std::move(*normalized_result.error())
    );
  }
  XboxAssetPath normalized = std::move(*normalized_result.value());

  auto root_result = CanonicalGameRoot(game_root);
  if (!root_result) {
    AssetError error = std::move(*root_result.error());
    error.xbox_path = normalized.generic_path;
    return AssetResult<ResolvedAssetPath>::Failure(std::move(error));
  }
  const fs::path canonical_root = std::move(*root_result.value());

  fs::path current = canonical_root;
  for (std::size_t index = 0; index < normalized.components.size(); ++index) {
    std::error_code error;
    if (!fs::is_directory(current, error) || error) {
      return AssetResult<ResolvedAssetPath>::Failure(MakeError(
        error ? AssetErrorCode::FilesystemError : AssetErrorCode::ExpectedDirectory,
        error
          ? "Could not inspect an Xbox path directory: " + error.message()
          : "An intermediate Xbox path component is not a directory.",
        normalized.generic_path,
        current
      ));
    }

    const std::string wanted = FoldAscii(normalized.components[index]);
    std::vector<fs::path> matches;
    fs::directory_iterator iterator(current, error);
    const fs::directory_iterator end;
    if (error) {
      return AssetResult<ResolvedAssetPath>::Failure(MakeError(
        AssetErrorCode::FilesystemError,
        "Could not enumerate an Xbox path directory: " + error.message(),
        normalized.generic_path,
        current
      ));
    }

    while (iterator != end) {
      const std::string candidate_name =
        iterator->path().filename().generic_u8string();
      if (FoldAscii(candidate_name) == wanted) {
        matches.push_back(iterator->path());
      }

      iterator.increment(error);
      if (error) {
        return AssetResult<ResolvedAssetPath>::Failure(MakeError(
          AssetErrorCode::FilesystemError,
          "Could not continue enumerating an Xbox path directory: " + error.message(),
          normalized.generic_path,
          current
        ));
      }
    }

    std::sort(matches.begin(), matches.end(), [](const fs::path &left, const fs::path &right) {
      return left.generic_u8string() < right.generic_u8string();
    });

    if (matches.empty()) {
      return AssetResult<ResolvedAssetPath>::Failure(MakeError(
        AssetErrorCode::PathNotFound,
        "No case-insensitive match exists for an Xbox path component.",
        normalized.generic_path,
        current / fs::u8path(normalized.components[index])
      ));
    }
    if (matches.size() > 1) {
      return AssetResult<ResolvedAssetPath>::Failure(MakeError(
        AssetErrorCode::AmbiguousCaseMatch,
        "Multiple host entries differ only by case and match the same Xbox path component.",
        normalized.generic_path,
        current
      ));
    }

    fs::path resolved = fs::canonical(matches.front(), error);
    if (error) {
      return AssetResult<ResolvedAssetPath>::Failure(MakeError(
        AssetErrorCode::FilesystemError,
        "Could not canonicalize a resolved Xbox asset path: " + error.message(),
        normalized.generic_path,
        matches.front()
      ));
    }
    if (!IsWithinRoot(canonical_root, resolved)) {
      return AssetResult<ResolvedAssetPath>::Failure(MakeError(
        AssetErrorCode::PathEscapesRoot,
        "A resolved Xbox asset path escapes the host game root through a symlink.",
        normalized.generic_path,
        resolved
      ));
    }

    current = std::move(resolved);
  }

  std::error_code error;
  switch (options.target_type) {
  case AssetTargetType::Any:
    break;
  case AssetTargetType::RegularFile:
    if (!fs::is_regular_file(current, error) || error) {
      return AssetResult<ResolvedAssetPath>::Failure(MakeError(
        error ? AssetErrorCode::FilesystemError : AssetErrorCode::ExpectedRegularFile,
        error
          ? "Could not inspect the resolved asset type: " + error.message()
          : "The resolved Xbox asset is not a regular file.",
        normalized.generic_path,
        current
      ));
    }
    break;
  case AssetTargetType::Directory:
    if (!fs::is_directory(current, error) || error) {
      return AssetResult<ResolvedAssetPath>::Failure(MakeError(
        error ? AssetErrorCode::FilesystemError : AssetErrorCode::ExpectedDirectory,
        error
          ? "Could not inspect the resolved asset type: " + error.message()
          : "The resolved Xbox asset is not a directory.",
        normalized.generic_path,
        current
      ));
    }
    break;
  }

  return AssetResult<ResolvedAssetPath>::Success({
    std::move(normalized),
    std::move(current),
  });
}

} // namespace reburn::core::assets
