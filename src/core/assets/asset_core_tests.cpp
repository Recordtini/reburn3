#include "asset_catalog.h"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {

namespace assets = reburn::core::assets;
namespace fs = std::filesystem;

void Require(bool condition, const char *message)
{
  if (!condition) {
    throw std::runtime_error(message);
  }
}

struct TemporaryTree {
  fs::path path;

  TemporaryTree()
  {
    const auto stamp = std::chrono::steady_clock::now()
      .time_since_epoch()
      .count();
    path = fs::temp_directory_path() /
      ("reburn_asset_core_" + std::to_string(stamp));
    fs::create_directories(path / "ovid");
    fs::create_directories(path / "Data");
    std::ofstream(path / "ovid" / "foo.xmv", std::ios::binary).put('x');
    std::ofstream(path / "Data" / "Movie.XMV", std::ios::binary)
      .write("movie", 5);
  }

  ~TemporaryTree()
  {
    std::error_code ignored;
    fs::remove_all(path, ignored);
  }
};

void TestNormalization()
{
  auto normalized = assets::NormalizeXboxAssetPath("D:\\ovid\\Foo.XMV");
  Require(static_cast<bool>(normalized), "disc path should normalize");
  Require(
    normalized.value()->generic_path == "ovid/Foo.XMV",
    "normalized path should be drive-free and use forward slashes"
  );

  auto relative = assets::NormalizeXboxAssetPath("ovid/./Foo.XMV");
  Require(static_cast<bool>(relative), "relative path should normalize");
  Require(
    relative.value()->generic_path == "ovid/Foo.XMV",
    "dot components should be removed"
  );

  auto device = assets::NormalizeXboxAssetPath(
    "\\Device\\CdRom0\\ovid\\Foo.XMV"
  );
  Require(static_cast<bool>(device), "Xbox CdRom0 path should normalize");
  Require(
    device.value()->generic_path == "ovid/Foo.XMV",
    "Xbox CdRom0 path should map to the game root"
  );

  Require(
    !assets::NormalizeXboxAssetPath("D:\\ovid\\..\\default.xbe"),
    "parent traversal should be rejected"
  );
  Require(
    !assets::NormalizeXboxAssetPath("C:\\Windows\\system.ini"),
    "an unsupported host drive should be rejected"
  );
  Require(
    !assets::NormalizeXboxAssetPath("\\\\server\\share\\file"),
    "UNC paths should be rejected"
  );
  Require(
    !assets::NormalizeXboxAssetPath("/etc/passwd"),
    "host-absolute POSIX paths should be rejected"
  );
}

void TestResolutionAndCatalog(const TemporaryTree &tree)
{
  auto resolved = assets::ResolveXboxAssetPath(
    tree.path,
    "d:\\OVID\\FOO.XMV"
  );
  Require(static_cast<bool>(resolved), "case-insensitive resolve should work");
  Require(
    resolved.value()->host_path.filename() == "foo.xmv",
    "resolve should retain the actual host spelling"
  );

  assets::AssetResolveOptions directory_options;
  directory_options.target_type = assets::AssetTargetType::Directory;
  auto directory = assets::ResolveXboxAssetPath(
    tree.path,
    "D:\\DATA",
    directory_options
  );
  Require(static_cast<bool>(directory), "directory resolution should work");

  auto catalog = assets::ScanAssetCatalog(tree.path);
  Require(static_cast<bool>(catalog), "catalog scan should succeed");
  Require(catalog.value()->entries().size() == 2, "catalog should contain both files");
  Require(
    catalog.value()->entries()[0].xbox_path.generic_path == "Data/Movie.XMV",
    "catalog ordering should be deterministic and case-insensitive"
  );
  Require(
    catalog.value()->entries()[1].xbox_path.generic_path == "ovid/foo.xmv",
    "catalog ordering should include the second file"
  );

  auto found = catalog.value()->Find("D:\\data\\movie.xmv");
  Require(static_cast<bool>(found), "catalog lookup should ignore ASCII case");
  Require((*found.value())->size_bytes == 5, "catalog should record file size");

  assets::AssetCatalogOptions depth_limited;
  depth_limited.max_depth = 1;
  auto depth_failure = assets::ScanAssetCatalog(tree.path, depth_limited);
  Require(!depth_failure, "depth-limited scan should not silently truncate");
  Require(
    depth_failure.error()->code == assets::AssetErrorCode::RecursionLimitExceeded,
    "depth-limited scan should report the depth guard"
  );

  assets::AssetCatalogOptions entry_limited;
  entry_limited.max_entries = 1;
  auto entry_failure = assets::ScanAssetCatalog(tree.path, entry_limited);
  Require(!entry_failure, "entry-limited scan should not silently truncate");
  Require(
    entry_failure.error()->code == assets::AssetErrorCode::EntryLimitExceeded,
    "entry-limited scan should report the entry guard"
  );
}

} // namespace

int main(int argc, char **argv)
{
  try {
    TestNormalization();
    const TemporaryTree tree;
    TestResolutionAndCatalog(tree);
    if (argc == 2) {
      auto catalog = assets::ScanAssetCatalog(fs::u8path(argv[1]));
      if (!catalog) {
        throw std::runtime_error(
          "real-tree scan failed [" +
          std::string(assets::AssetErrorCodeName(catalog.error()->code)) +
          "]: " + catalog.error()->message
        );
      }
      std::cout << "scanned " << catalog.value()->entries().size()
                << " real assets\n";
    }
    std::cout << "asset core tests passed\n";
    return 0;
  } catch (const std::exception &error) {
    std::cerr << "asset core tests failed: " << error.what() << '\n';
    return 1;
  }
}
