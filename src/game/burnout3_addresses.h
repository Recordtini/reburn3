#ifndef REBURN_BURNOUT3_ADDRESSES_H
#define REBURN_BURNOUT3_ADDRESSES_H

#include <array>
#include <cstddef>
#include <cstdint>

namespace reburn::b3::ntscu10 {

// Address profile for the user's 4,308,992-byte default.xbe:
// SHA-256 9f497acd82adb8edfb72cc31aeeb35010b45d32b13a3f1fc6540717ff24d13f9
//
// The xboxrecomp analysis is useful here as a symbol/address oracle. It is
// deliberately not linked into Reburn's runtime: Reburn continues to execute
// the original game under Cxbx and replaces one understood subsystem at a time.
inline constexpr uintptr_t kBootPatch0 = 0x0003366D;
inline constexpr uintptr_t kBootPatch1 = 0x00033675;
inline constexpr uintptr_t kBootPatch2 = 0x00044A0F;
inline constexpr uintptr_t kBootPatch3 = 0x001AE38A;
inline constexpr uintptr_t kBootPatch4 = 0x001AE391;
inline constexpr uintptr_t kBootPatch5 = 0x001AE731;

inline constexpr std::array<uint8_t, 1> kBootPatch0Expected = {
  0x52
};
inline constexpr std::array<uint8_t, 5> kBootPatch1Expected = {
  0xE8, 0xC6, 0xA9, 0x31, 0x00
};
inline constexpr std::array<uint8_t, 5> kBootPatch2Expected = {
  0xE8, 0x5C, 0xF7, 0xFF, 0xFF
};
inline constexpr std::array<uint8_t, 1> kBootPatch3Expected = {
  0x53
};
inline constexpr std::array<uint8_t, 11> kBootPatch4Expected = {
  0x57, 0x68, 0x70, 0x61, 0x4D, 0x00, 0xE8, 0x84, 0x16, 0xE9, 0xFF
};
inline constexpr std::array<uint8_t, 11> kBootPatch5Expected = {
  0x50, 0x68, 0x70, 0x61, 0x4D, 0x00, 0xE8, 0xA4, 0x17, 0xE9, 0xFF
};

inline constexpr uintptr_t kGraphicsManagerConstruct = 0x0003C8A0;

// sub_000151D0 reads an XMV path pointer from this 129-entry table using the
// movie owner's ID at +0x240. IDs 0-25, 27-33, and 35-81 are finite ovid
// movies. ID 26 is Tracks/_FEMain.xmv, the looping frontend background; ID 34
// is the looping credits movie. IDs 82-128 are looping track previews/static.
// Loop status is corroborated by the adjacent per-ID flags table at 0x383A10.
inline constexpr uintptr_t kMoviePathLookupInstruction = 0x00015280;
inline constexpr std::array<uint8_t, 7> kMoviePathLookupExpected = {
  0x8B, 0x04, 0x85, 0x00, 0x36, 0x38, 0x00
};
inline constexpr uintptr_t kMoviePathTable = 0x00383600;
inline constexpr size_t kMoviePathCount = 129;
inline constexpr uintptr_t kMoviePathNullSentinel = 0x00383804;
inline constexpr uintptr_t kMovieAudioCueTable = 0x00383808;
inline constexpr uintptr_t kMovieAudioCueNullSentinel = 0x00383A0C;
inline constexpr uint32_t kNoMovieAudioCue = 36;
inline constexpr std::array<uint32_t, kMoviePathCount>
    kMovieAudioCueTableExpected = {
  0x0B, 0x17, 0x17, 0x17, 0x17, 0x17, 0x17, 0x17,
  0x17, 0x24, 0x05, 0x05, 0x09, 0x0D, 0x12, 0x15,
  0x1B, 0x05, 0x04, 0x04, 0x08, 0x0C, 0x11, 0x14,
  0x1A, 0x04, 0x22, 0x18, 0x18, 0x02, 0x1E, 0x1F,
  0x20, 0x20, 0x0B, 0x07, 0x07, 0x07, 0x19, 0x19,
  0x19, 0x19, 0x19, 0x19, 0x19, 0x19, 0x19, 0x19,
  0x1D, 0x1D, 0x1D, 0x1D, 0x1D, 0x1D, 0x1D, 0x1D,
  0x1D, 0x1D, 0x1D, 0x1D, 0x1D, 0x1D, 0x1D, 0x1D,
  0x1D, 0x1D, 0x1D, 0x1D, 0x20, 0x20, 0x20, 0x20,
  0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10,
  0x10, 0x10, 0x24, 0x24, 0x24, 0x24, 0x24, 0x24,
  0x24, 0x24, 0x24, 0x24, 0x24, 0x24, 0x24, 0x24,
  0x24, 0x24, 0x24, 0x24, 0x24, 0x24, 0x24, 0x24,
  0x24, 0x24, 0x24, 0x24, 0x24, 0x24, 0x24, 0x24,
  0x24, 0x24, 0x24, 0x24, 0x24, 0x24, 0x24, 0x24,
  0x24, 0x24, 0x24, 0x24, 0x24, 0x24, 0x24, 0x24,
  0x00,
};
inline constexpr uintptr_t kMovieAudioCueLookupInstruction = 0x00014FE2;
inline constexpr std::array<uint8_t, 7> kMovieAudioCueLookupExpected = {
  0x8B, 0x0C, 0x8D, 0x08, 0x38, 0x38, 0x00
};
inline constexpr uintptr_t kMovieAudioCueSentinelCompare = 0x00014FE9;
inline constexpr std::array<uint8_t, 3> kMovieAudioCueSentinelExpected = {
  0x83, 0xF9, 0x24
};
inline constexpr uintptr_t kMovieAudioCueNoAudioReturn = 0x000151BF;
inline constexpr std::array<uint8_t, 17> kMovieAudioCueNoAudioReturnExpected = {
  0xC7, 0x83, 0x58, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00,
  0x00, 0x5F, 0xB0, 0x01, 0x5B, 0xC2, 0x04, 0x00
};
inline constexpr uintptr_t kMovieLoopFlags = 0x00383A10;
inline constexpr size_t kFrontendBackgroundMovie = 26;
inline constexpr size_t kCreditsMovie = 34;
inline constexpr size_t kFirstTrackMovie = 82;

// Native finite-movie bridge. The start/stop prologues contain no relative
// instructions, so their complete seven-byte prefixes can be relocated into
// checked trampolines. The update site is an ordinary relative call.
inline constexpr uintptr_t kMovieStart = 0x000151D0;
inline constexpr std::array<uint8_t, 7> kMovieStartExpected = {
  0x51, 0x8B, 0x86, 0x3C, 0x02, 0x00, 0x00
};
inline constexpr uintptr_t kMovieUpdateCall = 0x00014CA9;
inline constexpr std::array<uint8_t, 5> kMovieUpdateCallExpected = {
  0xE8, 0x22, 0x47, 0x1B, 0x00
};
inline constexpr uintptr_t kMovieUpdateOriginal = 0x001C93D0;
inline constexpr uintptr_t kMovieStop = 0x000154A0;
inline constexpr std::array<uint8_t, 7> kMovieStopExpected = {
  0x83, 0xBF, 0x3C, 0x02, 0x00, 0x00, 0x18
};

} // namespace reburn::b3::ntscu10

#endif // REBURN_BURNOUT3_ADDRESSES_H
