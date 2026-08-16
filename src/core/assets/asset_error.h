#pragma once

#include <filesystem>
#include <string>
#include <string_view>
#include <utility>
#include <variant>

namespace reburn::core::assets {

enum class AssetErrorCode {
  None = 0,
  InvalidArgument,
  InvalidXboxPath,
  UnsupportedXboxDrive,
  HostAbsolutePath,
  TraversalNotAllowed,
  RootNotFound,
  RootNotDirectory,
  PathNotFound,
  AmbiguousCaseMatch,
  PathEscapesRoot,
  ExpectedRegularFile,
  ExpectedDirectory,
  CaseCollision,
  SymlinkNotAllowed,
  RecursionLimitExceeded,
  EntryLimitExceeded,
  UnsupportedFileType,
  FilesystemError,
};

struct AssetError {
  AssetErrorCode code = AssetErrorCode::None;
  std::string message;
  std::string xbox_path;
  std::filesystem::path host_path;
};

std::string_view AssetErrorCodeName(AssetErrorCode code) noexcept;

// A small exception-free result type. Callers can test the result directly,
// then access either value() or error(). The returned pointers remain valid for
// the lifetime of the result object.
template <typename T>
class AssetResult {
public:
  static AssetResult Success(T value)
  {
    return AssetResult(std::in_place_type<T>, std::move(value));
  }

  static AssetResult Failure(AssetError error)
  {
    return AssetResult(std::in_place_type<AssetError>, std::move(error));
  }

  bool hasValue() const noexcept
  {
    return std::holds_alternative<T>(storage_);
  }

  explicit operator bool() const noexcept
  {
    return hasValue();
  }

  T *value() noexcept
  {
    return std::get_if<T>(&storage_);
  }

  const T *value() const noexcept
  {
    return std::get_if<T>(&storage_);
  }

  AssetError *error() noexcept
  {
    return std::get_if<AssetError>(&storage_);
  }

  const AssetError *error() const noexcept
  {
    return std::get_if<AssetError>(&storage_);
  }

private:
  template <typename U>
  explicit AssetResult(std::in_place_type_t<U>, U value)
    : storage_(std::in_place_type<U>, std::move(value))
  {
  }

  std::variant<T, AssetError> storage_;
};

} // namespace reburn::core::assets
