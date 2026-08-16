#include "movie_catalog.h"
#include "xmv.h"
#include "../game_install.h"

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

namespace fs = std::filesystem;
namespace movies = reburn::core::movies;

void Require(bool condition, const char *message)
{
  if (!condition) {
    throw std::runtime_error(message);
  }
}

void PutU16(std::vector<std::uint8_t> &bytes, std::size_t offset,
            std::uint16_t value)
{
  bytes[offset] = static_cast<std::uint8_t>(value);
  bytes[offset + 1] = static_cast<std::uint8_t>(value >> 8);
}

void PutU32(std::vector<std::uint8_t> &bytes, std::size_t offset,
            std::uint32_t value)
{
  bytes[offset] = static_cast<std::uint8_t>(value);
  bytes[offset + 1] = static_cast<std::uint8_t>(value >> 8);
  bytes[offset + 2] = static_cast<std::uint8_t>(value >> 16);
  bytes[offset + 3] = static_cast<std::uint8_t>(value >> 24);
}

std::vector<std::uint8_t> MakeMinimalXmv(std::uint32_t version = 4)
{
  std::vector<std::uint8_t> bytes(56, 0);
  PutU32(bytes, 0, 0);
  PutU32(bytes, 4, static_cast<std::uint32_t>(bytes.size()));
  PutU32(bytes, 8, 20);
  bytes[12] = 'x';
  bytes[13] = 'o';
  bytes[14] = 'b';
  bytes[15] = 'X';
  PutU32(bytes, 16, version);
  PutU32(bytes, 20, 640);
  PutU32(bytes, 24, 480);
  PutU32(bytes, 28, 34);
  PutU16(bytes, 32, 0);
  PutU16(bytes, 34, 0);

  // One final packet with one four-byte keyframe payload. Raw byte zero has
  // the opposite flag value so the test catches XMV's per-word byte swap.
  PutU32(bytes, 36, 0);
  PutU32(bytes, 40, 8u | (1u << 23));
  PutU32(bytes, 44, 0);
  PutU32(bytes, 48, 34u << 17);
  bytes[52] = 0x80;
  bytes[55] = 0x00;
  return bytes;
}

void TestXmvParser()
{
  auto bytes = MakeMinimalXmv();
  auto parsed = movies::ParseXmv(bytes);
  Require(parsed.success, "minimal version-4 XMV should parse");
  Require(parsed.metadata.version == 4, "version should be retained");
  Require(parsed.metadata.width == 640 && parsed.metadata.height == 480,
          "dimensions should be retained");
  Require(parsed.metadata.durationMs == 34, "duration is milliseconds");
  Require(parsed.metadata.packets.size() == 1, "one packet should be indexed");
  Require(parsed.metadata.frames.size() == 1, "one frame should be indexed");
  Require(parsed.metadata.frames[0].keyFrame, "fixture frame should be keyframe");

  auto deltaFrame = bytes;
  deltaFrame[52] = 0x00;
  deltaFrame[55] = 0x80;
  auto deltaParsed = movies::ParseXmv(deltaFrame);
  Require(deltaParsed.success, "delta-frame fixture should parse");
  Require(!deltaParsed.metadata.frames[0].keyFrame,
          "keyframe flag should use byte-swapped WMV2 payload order");

  auto version2 = MakeMinimalXmv(2);
  Require(static_cast<bool>(movies::ParseXmv(version2)),
          "version-2 XMV layout should parse");

  auto badMagic = bytes;
  badMagic[12] = 'B';
  auto badMagicResult = movies::ParseXmv(badMagic);
  Require(!badMagicResult &&
          badMagicResult.error.code == movies::XmvParseErrorCode::InvalidMagic,
          "bad magic should be rejected");

  auto truncated = bytes;
  truncated.pop_back();
  Require(!movies::ParseXmv(truncated), "truncated packet should be rejected");

  auto trailing = bytes;
  trailing.push_back(0);
  auto trailingResult = movies::ParseXmv(trailing);
  Require(!trailingResult &&
          trailingResult.error.code == movies::XmvParseErrorCode::TrailingData,
          "trailing data should be rejected");

  movies::XmvParseLimits limited;
  limited.maxFrames = 0;
  auto limitedResult = movies::ParseXmv(bytes, limited);
  Require(!limitedResult &&
          limitedResult.error.code == movies::XmvParseErrorCode::LimitExceeded,
          "frame allocation limits should be enforced");
}

void TestMoviePolicy()
{
  Require(
    movies::ClassifyMovieAsset("D:\\ovid\\TrD_ENG.xmv") ==
      movies::MovieKind::FiniteCinematic,
    "ordinary ovid movies should be finite"
  );
  Require(
    movies::ClassifyMovieAsset("ovid/credits.xmv") ==
      movies::MovieKind::LoopingMovie,
    "credits should retain their full-loop behavior"
  );
  Require(
    movies::ClassifyMovieAsset("D:\\Tracks\\Alpine1.xmv") ==
      movies::MovieKind::LoopingMovie,
    "track movies should retain their full-loop behavior"
  );
  Require(
    movies::ClassifyMovieAsset("tracks/_FEMain.xmv") ==
      movies::MovieKind::FrontendLoop,
    "frontend movie should keep its distinct identity"
  );

  movies::MoviePlaybackPolicy policy;
  policy.finiteCinematic = movies::MoviePlaybackBackend::ShortFallback;
  policy.finiteCinematicAudio = movies::MovieAudioBackend::Muted;
  policy.loopingMovie = movies::MoviePlaybackBackend::Native;
  policy.frontendLoop = movies::MoviePlaybackBackend::Original;
  Require(
    policy.Resolve("OVID/TRD_ENG.XMV").backend ==
      movies::MoviePlaybackBackend::ShortFallback,
    "policy paths should be ASCII case-insensitive"
  );
  Require(
    policy.Resolve("OVID/TRD_ENG.XMV").audioBackend ==
      movies::MovieAudioBackend::Muted,
    "short fallback policy should mute the external wave-bank cue"
  );
  Require(policy.Resolve("tracks/Alpine1.xmv").loops,
          "generic track policy should report a loop");
  Require(policy.Resolve("tracks/_FEMain.xmv").loops,
          "frontend policy should report a loop");

  movies::MovieCatalog catalog;
  Require(catalog.Upsert("ovid/englis30.xmv"),
          "fallback movie should enter the catalog");
  Require(catalog.Find("D:\\OVID\\ENGLIS30.XMV") != nullptr,
          "catalog lookup should strip the Xbox optical-disc drive");
  Require(catalog.Find("\\Device\\CdRom0\\ovid\\englis30.xmv") != nullptr,
          "catalog lookup should strip the Xbox CdRom0 device prefix");
}

struct TemporaryInstall {
  fs::path root;

  TemporaryInstall()
  {
    const auto stamp = std::chrono::steady_clock::now()
      .time_since_epoch().count();
    root = fs::temp_directory_path() /
      ("reburn_game_install_" + std::to_string(stamp));
    for (const char *directory : {
           "Data", "Graphics", "ovid", "pveh", "sound", "Tracks",
           "ovid.reburn-backup-test"}) {
      fs::create_directories(root / directory);
    }
    std::ofstream(root / "default.xbe", std::ios::binary).put('x');
    std::ofstream(root / "ovid" / "movie.xwb", std::ios::binary).put('x');
    std::ofstream(root / "ovid" / "movie.xmv", std::ios::binary).put('x');
    std::ofstream(root / "Tracks" / "_FEMain.xmv", std::ios::binary).put('x');
    std::ofstream(root / "ovid.reburn-backup-test" / "movie.xmv",
                  std::ios::binary).put('x');
  }

  ~TemporaryInstall()
  {
    std::error_code ignored;
    fs::remove_all(root, ignored);
  }
};

void TestGameInstallFiltering()
{
  const TemporaryInstall tree;
  auto install = reburn::core::InspectGameInstall(tree.root);
  Require(static_cast<bool>(install),
          "synthetic game install should validate");
  Require(install.value()->liveAssetIndices.size() == 4,
          "default.xbe, movie.xwb, and two live assets should be counted");
  Require(install.value()->movieAssetIndices.size() == 2,
          "only live ovid/Tracks movies should be discovered");
  Require(install.value()->excludedAssetCount == 1,
          "backup movie should be explicitly excluded");
}

} // namespace

int main()
{
  try {
    TestXmvParser();
    TestMoviePolicy();
    TestGameInstallFiltering();
    std::cout << "movie and game-install core tests passed\n";
    return 0;
  } catch (const std::exception &error) {
    std::cerr << "movie and game-install core tests failed: "
              << error.what() << '\n';
    return 1;
  }
}
