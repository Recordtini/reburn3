#pragma once

#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace reburn::movies::ipc {

// Both sides of the movie bridge open a per-launch set of named kernel
// objects. The launcher chooses a unique base name (normally containing its
// PID and a nonce) and appends these suffixes. Request, cancel, and status
// events are auto-reset events; the mapped control block is the source of
// truth after an event wakes a process.
inline constexpr wchar_t kControlMappingSuffix[] = L".Control";
inline constexpr wchar_t kRequestEventSuffix[] = L".Request";
inline constexpr wchar_t kCancelEventSuffix[] = L".Cancel";
inline constexpr wchar_t kStatusEventSuffix[] = L".Status";

inline constexpr std::size_t kObjectNameCapacity = 128;
inline constexpr std::size_t kLogicalXboxPathCapacity = 260;
inline constexpr std::size_t kMovieErrorTextCapacity = 512;

inline constexpr std::uint32_t kMovieProtocolMagic = 0x334D4252u; // "RBM3"
inline constexpr std::uint32_t kMovieProtocolVersion = 1;
inline constexpr std::uint32_t kInvalidMovieId = 0xFFFFFFFFu;

// Status is stored as a uint32_t in MovieControlBlock so the field can be
// published with InterlockedExchange on both x86 and x64.
enum class MovieStatus : std::uint32_t {
  Offline = 0,
  Idle = 1,
  Requested = 2,
  Starting = 3,
  Playing = 4,
  Completed = 5,
  Cancelled = 6,
  Failed = 7,
};

// Names are exchanged out-of-band (for example through the child process
// environment). Keeping them in a fixed-size POD avoids passing an STL ABI
// across the 32-bit Cxbx process and a potentially 64-bit movie host.
struct MovieIpcObjectNames {
  wchar_t controlMapping[kObjectNameCapacity];
  wchar_t requestEvent[kObjectNameCapacity];
  wchar_t cancelEvent[kObjectNameCapacity];
  wchar_t statusEvent[kObjectNameCapacity];
};

// Protocol publication rules:
//
//  * requestSequence is an odd/even seqlock. The game-side producer increments
//    it to odd, writes generation/movieId/loop/path, then increments it to even
//    and signals Request. Zero means no request has been published.
//  * The host accepts request fields only when equal sequence snapshots bracket
//    the copy and that sequence is nonzero and even.
//  * statusSequence and frameSequence use the same odd/even seqlock rule.
//    Each response also carries its request generation, so an old decoder can
//    never complete or present frames for a newer playback.
//  * hostReady is changed only with InterlockedExchange. Generation changes
//    whenever the launcher replaces its movie host/session, so stale replies
//    from an earlier host can be ignored.
//  * The producer increments cancelSequence before signalling Cancel.
//
// All synchronization fields are naturally aligned 32-bit values. Do not pack
// this structure: unaligned Interlocked operations are not supported.
struct alignas(4) MovieControlBlock {
  std::uint32_t magic;
  std::uint32_t protocolVersion;
  std::uint32_t structSize;
  std::uint32_t reservedHeader;

  volatile std::uint32_t generation;
  volatile std::uint32_t movieId;
  volatile std::uint32_t loop;
  char logicalXboxPath[kLogicalXboxPathCapacity];

  volatile std::uint32_t status;
  volatile std::uint32_t statusGeneration;
  volatile std::uint32_t requestSequence;
  volatile std::uint32_t cancelSequence;
  volatile std::uint32_t statusSequence;
  volatile std::uint32_t frameSequence;
  volatile std::uint32_t hostReady;

  volatile std::uint32_t hostProcessId;
  volatile std::uint32_t frameWidth;
  volatile std::uint32_t frameHeight;
  volatile std::uint32_t frameStride;
  volatile std::uint32_t frameGeneration;
  volatile std::uint32_t lastNativeError;
  char errorText[kMovieErrorTextCapacity];

  // Reserved space lets version 1 readers tolerate additive fields in a
  // future structSize without changing the offsets above.
  volatile std::uint32_t reserved[16];
};

static_assert(std::is_standard_layout<MovieIpcObjectNames>::value,
              "IPC names must remain standard-layout");
static_assert(std::is_trivially_copyable<MovieIpcObjectNames>::value,
              "IPC names must remain trivially copyable");
static_assert(std::is_standard_layout<MovieControlBlock>::value,
              "movie IPC block must remain standard-layout");
static_assert(std::is_trivially_copyable<MovieControlBlock>::value,
              "movie IPC block must remain trivially copyable");
static_assert(sizeof(MovieControlBlock) == 916,
              "movie IPC v1 layout changed; bump the protocol version");
static_assert(alignof(MovieControlBlock) >= 4,
              "movie IPC fields require four-byte alignment");
static_assert(offsetof(MovieControlBlock, generation) % 4 == 0,
              "generation must be interlocked-aligned");
static_assert(offsetof(MovieControlBlock, status) % 4 == 0,
              "status must be interlocked-aligned");
static_assert(offsetof(MovieControlBlock, requestSequence) % 4 == 0,
              "request sequence must be interlocked-aligned");
static_assert(offsetof(MovieControlBlock, hostReady) % 4 == 0,
              "hostReady must be interlocked-aligned");

} // namespace reburn::movies::ipc
