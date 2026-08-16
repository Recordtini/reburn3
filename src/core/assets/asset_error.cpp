#include "asset_error.h"

namespace reburn::core::assets {

std::string_view AssetErrorCodeName(AssetErrorCode code) noexcept
{
  switch (code) {
  case AssetErrorCode::None:
    return "none";
  case AssetErrorCode::InvalidArgument:
    return "invalid_argument";
  case AssetErrorCode::InvalidXboxPath:
    return "invalid_xbox_path";
  case AssetErrorCode::UnsupportedXboxDrive:
    return "unsupported_xbox_drive";
  case AssetErrorCode::HostAbsolutePath:
    return "host_absolute_path";
  case AssetErrorCode::TraversalNotAllowed:
    return "traversal_not_allowed";
  case AssetErrorCode::RootNotFound:
    return "root_not_found";
  case AssetErrorCode::RootNotDirectory:
    return "root_not_directory";
  case AssetErrorCode::PathNotFound:
    return "path_not_found";
  case AssetErrorCode::AmbiguousCaseMatch:
    return "ambiguous_case_match";
  case AssetErrorCode::PathEscapesRoot:
    return "path_escapes_root";
  case AssetErrorCode::ExpectedRegularFile:
    return "expected_regular_file";
  case AssetErrorCode::ExpectedDirectory:
    return "expected_directory";
  case AssetErrorCode::CaseCollision:
    return "case_collision";
  case AssetErrorCode::SymlinkNotAllowed:
    return "symlink_not_allowed";
  case AssetErrorCode::RecursionLimitExceeded:
    return "recursion_limit_exceeded";
  case AssetErrorCode::EntryLimitExceeded:
    return "entry_limit_exceeded";
  case AssetErrorCode::UnsupportedFileType:
    return "unsupported_file_type";
  case AssetErrorCode::FilesystemError:
    return "filesystem_error";
  }

  return "unknown";
}

} // namespace reburn::core::assets
