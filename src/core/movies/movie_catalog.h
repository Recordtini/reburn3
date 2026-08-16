#pragma once

#include "xmv.h"

#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>

namespace reburn::core::movies {

enum class MovieKind {
  Unknown,
  FiniteCinematic,
  LoopingMovie,
  FrontendLoop,
};

enum class MoviePlaybackBackend {
  Original,
  ShortFallback,
  Skip,
  Native,
};

enum class MovieAudioBackend {
  OriginalWaveBank,
  Muted,
  Native,
};

// Produces a portable, case-insensitive key for paths stored by the Xbox game.
// It does not touch the filesystem and therefore behaves identically on every
// host platform.
std::string NormalizeMovieAssetPath(std::string_view logicalPath);

// Burnout's Tracks/*.xmv assets and ovid/credits.xmv are full-loop movies.
// Tracks/_FEMain.xmv retains its distinct frontend-background identity. Other
// XMV assets are finite cinematics; non-XMV paths remain Unknown.
MovieKind ClassifyMovieAsset(std::string_view logicalPath);

struct MovieCatalogEntry {
  std::string logicalPath;
  std::string normalizedPath;
  MovieKind kind = MovieKind::Unknown;
  std::optional<XmvMetadata> metadata;
};

class MovieCatalog {
public:
  // Inserts or replaces an entry. Returns false only when the supplied path
  // cannot produce a non-empty normalized catalog key.
  bool Upsert(std::string logicalPath,
              std::optional<XmvMetadata> metadata = std::nullopt);
  bool Remove(std::string_view logicalPath);
  const MovieCatalogEntry* Find(std::string_view logicalPath) const;
  void Clear() noexcept;
  std::size_t Size() const noexcept;

  const std::unordered_map<std::string, MovieCatalogEntry>& Entries()
    const noexcept;

private:
  std::unordered_map<std::string, MovieCatalogEntry> entries_;
};

struct MoviePlaybackDecision {
  std::string normalizedPath;
  MovieKind kind = MovieKind::Unknown;
  MoviePlaybackBackend backend = MoviePlaybackBackend::Original;
  MovieAudioBackend audioBackend = MovieAudioBackend::OriginalWaveBank;
  bool loops = false;
};

class MoviePlaybackPolicy {
public:
  MoviePlaybackBackend finiteCinematic = MoviePlaybackBackend::Original;
  MoviePlaybackBackend loopingMovie = MoviePlaybackBackend::Original;
  MoviePlaybackBackend frontendLoop = MoviePlaybackBackend::Original;
  MoviePlaybackBackend unknownAsset = MoviePlaybackBackend::Original;
  MovieAudioBackend finiteCinematicAudio = MovieAudioBackend::OriginalWaveBank;
  MovieAudioBackend loopingMovieAudio = MovieAudioBackend::OriginalWaveBank;
  MovieAudioBackend frontendLoopAudio = MovieAudioBackend::OriginalWaveBank;
  MovieAudioBackend unknownAssetAudio = MovieAudioBackend::OriginalWaveBank;

  void SetOverride(std::string logicalPath, MoviePlaybackBackend backend);
  void SetAudioOverride(std::string logicalPath, MovieAudioBackend backend);
  bool RemoveOverride(std::string_view logicalPath);
  bool RemoveAudioOverride(std::string_view logicalPath);
  void ClearOverrides() noexcept;

  MoviePlaybackDecision Resolve(std::string_view logicalPath) const;
  MoviePlaybackDecision Resolve(const MovieCatalogEntry& entry) const;

private:
  MoviePlaybackBackend ResolveBackend(std::string_view normalizedPath,
                                      MovieKind kind) const;
  MovieAudioBackend ResolveAudioBackend(std::string_view normalizedPath,
                                        MovieKind kind) const;

  std::unordered_map<std::string, MoviePlaybackBackend> overrides_;
  std::unordered_map<std::string, MovieAudioBackend> audioOverrides_;
};

} // namespace reburn::core::movies
