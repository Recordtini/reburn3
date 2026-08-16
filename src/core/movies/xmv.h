#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <optional>
#include <string>
#include <vector>

namespace reburn::core::movies {

// Non-owning input used by the parser. The caller only needs to keep the bytes
// alive for the duration of ParseXmv; all returned metadata owns its state.
struct ByteView {
  const std::uint8_t* data = nullptr;
  std::size_t size = 0;
};

enum class XmvParseErrorCode {
  None,
  IoError,
  FileTooLarge,
  Truncated,
  InvalidMagic,
  UnsupportedVersion,
  InvalidHeader,
  InvalidAudioTrack,
  InvalidPacket,
  InvalidFrame,
  LimitExceeded,
  TrailingData,
};

struct XmvParseError {
  XmvParseErrorCode code = XmvParseErrorCode::None;
  std::uint64_t offset = 0;
  std::string message;
};

const char *XmvParseErrorCodeName(XmvParseErrorCode code) noexcept;

// Limits prevent a corrupt file from turning small packet headers into an
// unbounded metadata allocation. They are deliberately configurable for tools
// which need to inspect unusual, non-Burnout XMV files.
struct XmvParseLimits {
  std::size_t maxFileBytes = (std::numeric_limits<std::size_t>::max)();
  std::size_t maxAudioTracks = 64;
  std::size_t maxPackets = 1'000'000;
  std::size_t maxFrames = 100'000'000;
};

struct XmvAudioTrackMetadata {
  std::uint16_t codecTag = 0;
  std::uint16_t channels = 0;
  std::uint32_t sampleRate = 0;
  std::uint16_t bitsPerSample = 0;
  std::uint16_t flags = 0;
  std::uint64_t nominalBitRate = 0;
  std::uint32_t blockAlignment = 0;
};

struct XmvAudioChunkMetadata {
  std::uint32_t trackIndex = 0;
  std::uint64_t headerOffset = 0;
  std::uint64_t dataOffset = 0;
  std::uint32_t declaredSize = 0;
  std::uint32_t dataSize = 0;
};

struct XmvFrameMetadata {
  std::uint64_t index = 0;
  std::uint32_t packetIndex = 0;
  std::uint32_t indexInPacket = 0;
  std::uint64_t headerOffset = 0;
  std::uint64_t dataOffset = 0;
  std::uint32_t dataSize = 0;
  std::uint32_t timestampDeltaMs = 0;
  std::uint64_t presentationTimestampMs = 0;
  bool keyFrame = false;
};

struct XmvPacketMetadata {
  std::uint32_t index = 0;
  std::uint64_t offset = 0;
  std::uint32_t size = 0;
  std::uint32_t nextPacketSize = 0;
  std::uint64_t payloadOffset = 0;

  // XMV reserves four bytes per audio track in the encoded video size. The
  // adjusted size is the actual video region used to locate the audio chunks.
  std::uint32_t encodedVideoDataSize = 0;
  std::uint32_t adjustedVideoDataSize = 0;
  std::uint64_t videoDataOffset = 0;
  std::uint32_t videoDataSize = 0;
  std::uint32_t videoPaddingSize = 0;

  std::uint8_t declaredFrameCount = 0;
  std::uint32_t timingSliceCount = 0;
  std::uint32_t parsedFrameCount = 0;
  std::uint64_t firstFrameIndex = 0;

  bool hasVideoExtraData = false;
  std::optional<std::uint32_t> rawVideoExtraData;
  std::vector<XmvAudioChunkMetadata> audioChunks;
  std::uint32_t packetPaddingSize = 0;
};

struct XmvMetadata {
  std::uint32_t version = 0;
  std::uint32_t width = 0;
  std::uint32_t height = 0;
  std::uint32_t durationMs = 0;

  std::uint32_t initialNextPacketSize = 0;
  std::uint32_t firstPacketEndOffset = 0;
  std::uint32_t declaredMaxPacketSize = 0;
  std::uint16_t headerReserved = 0;
  std::uint64_t headerSize = 0;
  std::uint64_t fileSize = 0;

  std::vector<XmvAudioTrackMetadata> audioTracks;
  std::vector<XmvPacketMetadata> packets;
  std::vector<XmvFrameMetadata> frames;

  std::uint64_t totalVideoRegionBytes = 0;
  std::vector<std::uint64_t> totalAudioBytes;
};

struct XmvParseResult {
  bool success = false;
  XmvMetadata metadata;
  XmvParseError error;

  explicit operator bool() const noexcept { return success; }
};

// Parse the XMV container and index its packets/frames. Codec payloads are not
// copied or decoded.
XmvParseResult ParseXmv(ByteView bytes,
                        const XmvParseLimits& limits = XmvParseLimits{});

inline XmvParseResult ParseXmv(
  const std::vector<std::uint8_t>& bytes,
  const XmvParseLimits& limits = XmvParseLimits{})
{
  return ParseXmv(ByteView{bytes.data(), bytes.size()}, limits);
}

XmvParseResult ParseXmvFile(
  const std::filesystem::path& path,
  const XmvParseLimits& limits = XmvParseLimits{});

} // namespace reburn::core::movies
