#include "movie_catalog.h"

#include <utility>
#include <vector>

namespace reburn::core::movies {
namespace {

bool EndsWith(std::string_view value, std::string_view suffix)
{
  return value.size() >= suffix.size() &&
         value.compare(value.size() - suffix.size(), suffix.size(), suffix) == 0;
}

bool IsPathOrSuffix(std::string_view path, std::string_view suffix)
{
  return path == suffix ||
         (path.size() > suffix.size() &&
          path[path.size() - suffix.size() - 1] == '/' &&
          EndsWith(path, suffix));
}

bool IsUnderDirectory(std::string_view path, std::string_view directory)
{
  if (path.size() > directory.size() &&
      path.compare(0, directory.size(), directory) == 0 &&
      path[directory.size()] == '/') {
    return true;
  }

  std::string component;
  component.reserve(directory.size() + 2);
  component.push_back('/');
  component.append(directory);
  component.push_back('/');
  return path.find(component) != std::string_view::npos;
}

MoviePlaybackBackend DefaultBackend(const MoviePlaybackPolicy& policy,
                                    MovieKind kind)
{
  switch (kind) {
    case MovieKind::FiniteCinematic:
      return policy.finiteCinematic;
    case MovieKind::LoopingMovie:
      return policy.loopingMovie;
    case MovieKind::FrontendLoop:
      return policy.frontendLoop;
    case MovieKind::Unknown:
    default:
      return policy.unknownAsset;
  }
}

MovieAudioBackend DefaultAudioBackend(const MoviePlaybackPolicy& policy,
                                      MovieKind kind)
{
  switch (kind) {
    case MovieKind::FiniteCinematic:
      return policy.finiteCinematicAudio;
    case MovieKind::LoopingMovie:
      return policy.loopingMovieAudio;
    case MovieKind::FrontendLoop:
      return policy.frontendLoopAudio;
    case MovieKind::Unknown:
    default:
      return policy.unknownAssetAudio;
  }
}

} // namespace

std::string NormalizeMovieAssetPath(std::string_view logicalPath)
{
  std::vector<std::string> components;
  std::string component;

  auto flush = [&components, &component]() {
    if (component.empty() || component == ".") {
      component.clear();
      return;
    }
    if (component == ".." && !components.empty() &&
        components.back() != "..") {
      components.pop_back();
    } else {
      components.push_back(std::move(component));
    }
    component.clear();
  };

  for (char character : logicalPath) {
    if (character == '/' || character == '\\') {
      flush();
      continue;
    }
    if (character >= 'A' && character <= 'Z') {
      character = static_cast<char>(character - 'A' + 'a');
    }
    component.push_back(character);
  }
  flush();

  if (!components.empty() && components.front() == "d:") {
    components.erase(components.begin());
  } else if (components.size() >= 2 && components[0] == "device" &&
             components[1] == "cdrom0") {
    components.erase(components.begin(), components.begin() + 2);
  }

  std::string normalized;
  std::size_t required = components.empty() ? 0 : components.size() - 1;
  for (const std::string& part : components) {
    required += part.size();
  }
  normalized.reserve(required);
  for (std::size_t i = 0; i < components.size(); ++i) {
    if (i != 0) {
      normalized.push_back('/');
    }
    normalized.append(components[i]);
  }
  return normalized;
}

MovieKind ClassifyMovieAsset(std::string_view logicalPath)
{
  const std::string normalized = NormalizeMovieAssetPath(logicalPath);
  if (!EndsWith(normalized, ".xmv")) {
    return MovieKind::Unknown;
  }

  constexpr std::string_view frontendPath = "tracks/_femain.xmv";
  if (IsPathOrSuffix(normalized, frontendPath)) {
    return MovieKind::FrontendLoop;
  }

  if (IsUnderDirectory(normalized, "tracks") ||
      IsPathOrSuffix(normalized, "ovid/credits.xmv") ||
      normalized == "credits.xmv") {
    return MovieKind::LoopingMovie;
  }
  return MovieKind::FiniteCinematic;
}

bool MovieCatalog::Upsert(std::string logicalPath,
                          std::optional<XmvMetadata> metadata)
{
  std::string normalized = NormalizeMovieAssetPath(logicalPath);
  if (normalized.empty()) {
    return false;
  }

  MovieCatalogEntry entry;
  entry.logicalPath = std::move(logicalPath);
  entry.normalizedPath = normalized;
  entry.kind = ClassifyMovieAsset(normalized);
  entry.metadata = std::move(metadata);
  entries_.insert_or_assign(std::move(normalized), std::move(entry));
  return true;
}

bool MovieCatalog::Remove(std::string_view logicalPath)
{
  return entries_.erase(NormalizeMovieAssetPath(logicalPath)) != 0;
}

const MovieCatalogEntry* MovieCatalog::Find(std::string_view logicalPath) const
{
  const auto found = entries_.find(NormalizeMovieAssetPath(logicalPath));
  return found == entries_.end() ? nullptr : &found->second;
}

void MovieCatalog::Clear() noexcept
{
  entries_.clear();
}

std::size_t MovieCatalog::Size() const noexcept
{
  return entries_.size();
}

const std::unordered_map<std::string, MovieCatalogEntry>&
MovieCatalog::Entries() const noexcept
{
  return entries_;
}

void MoviePlaybackPolicy::SetOverride(std::string logicalPath,
                                      MoviePlaybackBackend backend)
{
  std::string normalized = NormalizeMovieAssetPath(logicalPath);
  if (!normalized.empty()) {
    overrides_.insert_or_assign(std::move(normalized), backend);
  }
}

void MoviePlaybackPolicy::SetAudioOverride(std::string logicalPath,
                                           MovieAudioBackend backend)
{
  std::string normalized = NormalizeMovieAssetPath(logicalPath);
  if (!normalized.empty()) {
    audioOverrides_.insert_or_assign(std::move(normalized), backend);
  }
}

bool MoviePlaybackPolicy::RemoveOverride(std::string_view logicalPath)
{
  return overrides_.erase(NormalizeMovieAssetPath(logicalPath)) != 0;
}

bool MoviePlaybackPolicy::RemoveAudioOverride(std::string_view logicalPath)
{
  return audioOverrides_.erase(NormalizeMovieAssetPath(logicalPath)) != 0;
}

void MoviePlaybackPolicy::ClearOverrides() noexcept
{
  overrides_.clear();
  audioOverrides_.clear();
}

MoviePlaybackBackend MoviePlaybackPolicy::ResolveBackend(
  std::string_view normalizedPath, MovieKind kind) const
{
  const auto override = overrides_.find(std::string(normalizedPath));
  if (override != overrides_.end()) {
    return override->second;
  }
  return DefaultBackend(*this, kind);
}

MovieAudioBackend MoviePlaybackPolicy::ResolveAudioBackend(
  std::string_view normalizedPath, MovieKind kind) const
{
  const auto override = audioOverrides_.find(std::string(normalizedPath));
  if (override != audioOverrides_.end()) {
    return override->second;
  }
  return DefaultAudioBackend(*this, kind);
}

MoviePlaybackDecision MoviePlaybackPolicy::Resolve(
  std::string_view logicalPath) const
{
  MoviePlaybackDecision decision;
  decision.normalizedPath = NormalizeMovieAssetPath(logicalPath);
  decision.kind = ClassifyMovieAsset(decision.normalizedPath);
  decision.backend = ResolveBackend(decision.normalizedPath, decision.kind);
  decision.audioBackend = ResolveAudioBackend(
    decision.normalizedPath,
    decision.kind
  );
  decision.loops = decision.kind == MovieKind::LoopingMovie ||
                   decision.kind == MovieKind::FrontendLoop;
  return decision;
}

MoviePlaybackDecision MoviePlaybackPolicy::Resolve(
  const MovieCatalogEntry& entry) const
{
  MoviePlaybackDecision decision;
  decision.normalizedPath = entry.normalizedPath.empty()
                              ? NormalizeMovieAssetPath(entry.logicalPath)
                              : entry.normalizedPath;
  decision.kind = entry.kind;
  decision.backend = ResolveBackend(decision.normalizedPath, decision.kind);
  decision.audioBackend = ResolveAudioBackend(
    decision.normalizedPath,
    decision.kind
  );
  decision.loops = decision.kind == MovieKind::LoopingMovie ||
                   decision.kind == MovieKind::FrontendLoop;
  return decision;
}

} // namespace reburn::core::movies
