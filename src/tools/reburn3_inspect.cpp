#include "core/game_install.h"
#include "core/movies/movie_catalog.h"
#include "core/movies/xmv.h"

#include <cstdint>
#include <filesystem>
#include <iostream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

namespace fs = std::filesystem;
namespace assets = reburn::core::assets;
namespace movies = reburn::core::movies;

struct InvalidMovie {
  std::string path;
  movies::XmvParseError error;
};

struct InspectionStats {
  std::size_t validMovies = 0;
  std::size_t finiteMovies = 0;
  std::size_t loopingMovies = 0;
  std::size_t frontendMovies = 0;
  std::uint64_t packets = 0;
  std::uint64_t frames = 0;
  std::vector<InvalidMovie> invalidMovies;
};

std::string JsonEscape(std::string_view input)
{
  std::string output;
  output.reserve(input.size() + 8);
  for (const unsigned char character : input) {
    switch (character) {
    case '"': output += "\\\""; break;
    case '\\': output += "\\\\"; break;
    case '\b': output += "\\b"; break;
    case '\f': output += "\\f"; break;
    case '\n': output += "\\n"; break;
    case '\r': output += "\\r"; break;
    case '\t': output += "\\t"; break;
    default:
      if (character < 0x20) {
        constexpr char hex[] = "0123456789abcdef";
        output += "\\u00";
        output.push_back(hex[character >> 4]);
        output.push_back(hex[character & 0x0F]);
      } else {
        output.push_back(static_cast<char>(character));
      }
      break;
    }
  }
  return output;
}

void CountKind(InspectionStats &stats, movies::MovieKind kind)
{
  switch (kind) {
  case movies::MovieKind::FiniteCinematic:
    ++stats.finiteMovies;
    break;
  case movies::MovieKind::LoopingMovie:
    ++stats.loopingMovies;
    break;
  case movies::MovieKind::FrontendLoop:
    ++stats.frontendMovies;
    break;
  case movies::MovieKind::Unknown:
    break;
  }
}

void PrintUsage()
{
  std::cerr << "Usage: reburn3-inspect --game-root <folder> [--json]\n";
}

} // namespace

int main(int argc, char **argv)
{
  fs::path gameRoot;
  bool json = false;
  for (int index = 1; index < argc; ++index) {
    const std::string_view argument(argv[index]);
    if (argument == "--json") {
      json = true;
    } else if (argument == "--game-root" && index + 1 < argc) {
      gameRoot = fs::u8path(argv[++index]);
    } else {
      PrintUsage();
      return 2;
    }
  }
  if (gameRoot.empty()) {
    PrintUsage();
    return 2;
  }

  auto installResult = reburn::core::InspectGameInstall(gameRoot);
  if (!installResult) {
    const assets::AssetError &error = *installResult.error();
    std::cerr << "install validation failed ["
              << assets::AssetErrorCodeName(error.code) << "]: "
              << error.message << '\n';
    return 1;
  }
  reburn::core::GameInstall &install = *installResult.value();

  movies::MovieCatalog movieCatalog;
  movies::XmvParseLimits limits;
  limits.maxFileBytes = 512u * 1024u * 1024u;
  InspectionStats stats;
  for (const std::size_t assetIndex : install.movieAssetIndices) {
    const assets::AssetMetadata &asset = install.catalog.entries()[assetIndex];
    const std::string &logicalPath = asset.xbox_path.generic_path;
    const movies::MovieKind kind = movies::ClassifyMovieAsset(logicalPath);
    CountKind(stats, kind);

    movies::XmvParseResult parsed = movies::ParseXmvFile(
      asset.host_path,
      limits
    );
    if (!parsed) {
      stats.invalidMovies.push_back({logicalPath, std::move(parsed.error)});
      movieCatalog.Upsert(logicalPath);
      continue;
    }

    ++stats.validMovies;
    stats.packets += parsed.metadata.packets.size();
    stats.frames += parsed.metadata.frames.size();
    movieCatalog.Upsert(logicalPath, std::move(parsed.metadata));
  }

  const movies::MovieCatalogEntry *fallback = movieCatalog.Find(
    "D:\\ovid\\englis30.xmv"
  );
  const bool fallbackValid = fallback != nullptr && fallback->metadata.has_value();
  const std::uint32_t fallbackDuration = fallbackValid
    ? fallback->metadata->durationMs
    : 0;
  const auto movieAudioBank = install.catalog.Find("D:\\ovid\\movie.xwb");
  const std::uintmax_t movieAudioBankBytes = movieAudioBank
    ? (*movieAudioBank.value())->size_bytes
    : 0;

  if (json) {
    std::cout
      << "{\n"
      << "  \"game_root\": \""
      << JsonEscape(install.catalog.root().generic_u8string()) << "\",\n"
      << "  \"assets\": {\"live\": " << install.liveAssetIndices.size()
      << ", \"cataloged\": " << install.catalog.entries().size()
      << ", \"excluded\": " << install.excludedAssetCount << "},\n"
      << "  \"movies\": {\"total\": " << install.movieAssetIndices.size()
      << ", \"valid\": " << stats.validMovies
      << ", \"invalid\": " << stats.invalidMovies.size()
      << ", \"finite\": " << stats.finiteMovies
      << ", \"looping\": " << stats.loopingMovies
      << ", \"frontend_loop\": " << stats.frontendMovies
      << ", \"packets\": " << stats.packets
      << ", \"frames\": " << stats.frames << "},\n"
      << "  \"fallback\": {\"path\": \"ovid/englis30.xmv\", \"valid\": "
      << (fallbackValid ? "true" : "false")
      << ", \"duration_ms\": " << fallbackDuration << "},\n"
      << "  \"external_movie_audio\": {\"path\": \"ovid/movie.xwb\", "
      << "\"size_bytes\": " << movieAudioBankBytes
      << ", \"short_mode_cue\": 36},\n"
      << "  \"invalid_movies\": [";
    for (std::size_t index = 0; index < stats.invalidMovies.size(); ++index) {
      const InvalidMovie &invalid = stats.invalidMovies[index];
      if (index != 0) {
        std::cout << ',';
      }
      std::cout << "\n    {\"path\": \"" << JsonEscape(invalid.path)
                << "\", \"code\": \""
                << movies::XmvParseErrorCodeName(invalid.error.code)
                << "\", \"offset\": " << invalid.error.offset
                << ", \"message\": \""
                << JsonEscape(invalid.error.message) << "\"}";
    }
    if (!stats.invalidMovies.empty()) {
      std::cout << '\n';
    }
    std::cout << "  ]\n}\n";
  } else {
    std::cout << "Game root: " << install.catalog.root().generic_u8string() << '\n'
              << "Live assets: " << install.liveAssetIndices.size()
              << " (" << install.excludedAssetCount
              << " local/backup files excluded)\n"
              << "Movies: " << install.movieAssetIndices.size()
              << " total, " << stats.validMovies << " valid, "
              << stats.invalidMovies.size() << " invalid\n"
              << "Policy: " << stats.finiteMovies << " finite, "
              << stats.loopingMovies << " looping, "
              << stats.frontendMovies << " frontend loop\n"
              << "Indexed: " << stats.packets << " packets, "
              << stats.frames << " frames\n"
              << "Short fallback: ovid/englis30.xmv ("
              << (fallbackValid ? "valid, " : "invalid, ")
              << fallbackDuration << " ms)\n";
    std::cout << "External movie audio: ovid/movie.xwb ("
              << movieAudioBankBytes
              << " bytes; finite short-mode cue 36 = none)\n";
    for (const InvalidMovie &invalid : stats.invalidMovies) {
      std::cerr << "Invalid XMV " << invalid.path << " ["
                << movies::XmvParseErrorCodeName(invalid.error.code)
                << " @ " << invalid.error.offset << "]: "
                << invalid.error.message << '\n';
    }
  }

  return stats.invalidMovies.empty() && fallbackValid ? 0 : 3;
}
