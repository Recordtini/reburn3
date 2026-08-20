#include "movie_redirect.h"

#include <Windows.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>

#include "burnout3_addresses.h"
#include "../patch.h"

namespace {

constexpr char kFallbackMovie[] = "D:\\ovid\\englis30.xmv";
constexpr char kMovieModeVariable[] = "REBURN_MOVIE_MODE";
constexpr char kMovieModeShort[] = "short";
constexpr char kMovieModeNative[] = "native";

bool IsFiniteMovie(size_t index)
{
  return index <= 25 || (index >= 27 && index <= 33) ||
         (index >= 35 && index <= 81);
}

bool IsLoopingMovie(size_t index)
{
  return index == 26 || index == 34 || index >= 82;
}

bool IsExpectedPath(uint32_t address, const char *prefix)
{
  // The supported image keeps all table strings together in .rdata. Checking
  // this range before reading prevents an unexpected image from turning the
  // path inspection into an arbitrary pointer dereference.
  if (address < 0x003A8480 || address >= 0x003A9040) {
    return false;
  }

  const size_t prefixLength = std::strlen(prefix);
  if (!reburn::patch::IsReadable(address, 64) ||
      !reburn::patch::Matches(address, prefix, prefixLength)) {
    return false;
  }

  const char *path = reinterpret_cast<const char *>(address);
  const size_t length = strnlen_s(path, 64);
  return length >= 4 && length < 64 &&
         _stricmp(path + length - 4, ".xmv") == 0;
}

bool HasExpectedTableShape()
{
  using namespace reburn::b3::ntscu10;
  if (!reburn::patch::Matches(
        kMoviePathLookupInstruction,
        kMoviePathLookupExpected.data(),
        kMoviePathLookupExpected.size()) ||
      !reburn::patch::Matches(
        kMovieAudioCueLookupInstruction,
        kMovieAudioCueLookupExpected.data(),
        kMovieAudioCueLookupExpected.size()) ||
      !reburn::patch::Matches(
        kMovieAudioCueSentinelCompare,
        kMovieAudioCueSentinelExpected.data(),
        kMovieAudioCueSentinelExpected.size()) ||
      !reburn::patch::Matches(
        kMovieAudioCueNoAudioReturn,
        kMovieAudioCueNoAudioReturnExpected.data(),
        kMovieAudioCueNoAudioReturnExpected.size()) ||
      !reburn::patch::Matches(
        kMovieAudioCueTable,
        kMovieAudioCueTableExpected.data(),
        sizeof(kMovieAudioCueTableExpected))) {
    return false;
  }

  if (!reburn::patch::IsReadable(
        kMoviePathTable,
        (kMoviePathCount + 1) * sizeof(uint32_t)) ||
      !reburn::patch::IsReadable(
        kMovieLoopFlags,
        (kMoviePathCount + 1) * sizeof(uint32_t)) ||
      !reburn::patch::IsReadable(
        kMovieAudioCueTable,
        (kMoviePathCount + 1) * sizeof(uint32_t))) {
    return false;
  }

  const auto *table = reinterpret_cast<const uint32_t *>(kMoviePathTable);
  const auto *audioCues = reinterpret_cast<const uint32_t *>(
    kMovieAudioCueTable
  );
  const auto *loopFlags = reinterpret_cast<const uint32_t *>(kMovieLoopFlags);
  for (size_t index = 0; index < kMoviePathCount; ++index) {
    const bool expectedLoop = IsLoopingMovie(index);
    if (loopFlags[index] != static_cast<uint32_t>(expectedLoop)) {
      return false;
    }
    if (audioCues[index] > kNoMovieAudioCue) {
      return false;
    }

    const char *prefix = index == kFrontendBackgroundMovie ||
                         index >= kFirstTrackMovie
                           ? "D:\\tracks\\"
                           : "D:\\ovid\\";
    if (!IsExpectedPath(table[index], prefix)) {
      return false;
    }
  }

  if (*reinterpret_cast<const uint32_t *>(kMoviePathNullSentinel) != 0 ||
      *reinterpret_cast<const uint32_t *>(kMovieAudioCueNullSentinel) != 0 ||
      loopFlags[kMoviePathCount] != 0) {
    return false;
  }

  constexpr uint32_t frontendPointer = 0x003A8E04;
  constexpr uint32_t firstTrackPointer = 0x003A88D0;
  constexpr uint32_t staticPointer = 0x003A8480;
  constexpr char frontendPath[] = "D:\\tracks\\_FEMain.xmv";
  constexpr char firstTrackPath[] = "D:\\tracks\\Alpine1.xmv";
  constexpr char staticPath[] = "D:\\tracks\\Static.xmv";

  return table[kFrontendBackgroundMovie] == frontendPointer &&
         table[kFirstTrackMovie] == firstTrackPointer &&
         table[kMoviePathCount - 1] == staticPointer &&
         audioCues[11] == 5 &&
         audioCues[19] == 4 &&
         audioCues[kFrontendBackgroundMovie] == 34 &&
         audioCues[kCreditsMovie] == 11 &&
         audioCues[kFirstTrackMovie] == kNoMovieAudioCue &&
         audioCues[kMoviePathCount - 1] == 0 &&
         reburn::patch::Matches(
           frontendPointer, frontendPath, sizeof(frontendPath)) &&
         reburn::patch::Matches(
           firstTrackPointer, firstTrackPath, sizeof(firstTrackPath)) &&
         reburn::patch::Matches(
           staticPointer, staticPath, sizeof(staticPath));
}

} // namespace

namespace reburn::b3::movies {

RedirectMode RequestedRedirectMode()
{
  char value[16] = {};
  const DWORD length = GetEnvironmentVariableA(
    kMovieModeVariable,
    value,
    static_cast<DWORD>(std::size(value))
  );
  if (length > 0 && length < std::size(value) &&
      _stricmp(value, kMovieModeShort) == 0) {
    return RedirectMode::Short;
  }
  if (length > 0 && length < std::size(value) &&
      _stricmp(value, kMovieModeNative) == 0) {
    return RedirectMode::Native;
  }

  return RedirectMode::Original;
}

bool InstallShortMovieRedirect()
{
  static_assert(sizeof(void *) == sizeof(uint32_t),
                "Burnout 3 path pointers require a 32-bit build");
  using namespace reburn::b3::ntscu10;

  if (!HasExpectedTableShape()) {
    return false;
  }

  struct MovieTableBlock {
    std::array<uint32_t, kMoviePathCount> paths;
    uint32_t pathSentinel;
    std::array<uint32_t, kMoviePathCount> audioCues;
    uint32_t audioCueSentinel;
  };
  static_assert(
    sizeof(MovieTableBlock) == 2 * (kMoviePathCount + 1) * sizeof(uint32_t),
    "movie path and cue tables must form one contiguous checked block"
  );
  static_assert(
    offsetof(MovieTableBlock, audioCues) ==
      kMovieAudioCueTable - kMoviePathTable,
    "movie cue table offset must match the supported XBE"
  );

  MovieTableBlock original = {};
  std::memcpy(
    &original,
    reinterpret_cast<const void *>(kMoviePathTable),
    sizeof(original)
  );
  auto replacement = original;

  const uint32_t fallback = static_cast<uint32_t>(
    reinterpret_cast<uintptr_t>(kFallbackMovie)
  );
  size_t patchedCount = 0;
  for (size_t index = 0; index < kMoviePathCount; ++index) {
    if (IsFiniteMovie(index)) {
      replacement.paths[index] = fallback;
      replacement.audioCues[index] = kNoMovieAudioCue;
      ++patchedCount;
    }
  }

  if (patchedCount != 80) {
    return false;
  }

  // Both tables and their sentinels are adjacent in this XBE. Updating the
  // complete block prevents a path/cue mismatch if page-protection cleanup
  // fails after the bytes have already been copied.
  if (!reburn::patch::WriteChecked(
        kMoviePathTable,
        &original,
        &replacement,
        sizeof(original))) {
    if (reburn::patch::Matches(
          kMoviePathTable, &replacement, sizeof(replacement))) {
      reburn::patch::WriteChecked(
        kMoviePathTable,
        &replacement,
        &original,
        sizeof(original)
      );
    }
    return false;
  }

  return true;
}

} // namespace reburn::b3::movies
