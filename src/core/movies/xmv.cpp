#include "xmv.h"

#include <array>
#include <fstream>
#include <new>
#include <sstream>
#include <stdexcept>
#include <system_error>
#include <utility>

namespace reburn::core::movies {
namespace {

constexpr std::size_t kMinimumHeaderSize = 36;
constexpr std::size_t kAudioTrackHeaderSize = 12;
constexpr std::size_t kPacketBaseHeaderSize = 12;
constexpr std::size_t kAudioPacketHeaderSize = 4;
constexpr std::uint32_t kPacketDataSizeMask = 0x007FFFFFu;
constexpr std::uint32_t kFrameSizeMask = 0x0001FFFFu;

bool CheckedAdd(std::size_t left, std::size_t right, std::size_t& result)
{
  if (right > (std::numeric_limits<std::size_t>::max)() - left) {
    return false;
  }
  result = left + right;
  return true;
}

bool CheckedMultiply(std::size_t left, std::size_t right, std::size_t& result)
{
  if (left != 0 && right > (std::numeric_limits<std::size_t>::max)() / left) {
    return false;
  }
  result = left * right;
  return true;
}

bool CheckedAdd64(std::uint64_t left, std::uint64_t right,
                  std::uint64_t& result)
{
  if (right > (std::numeric_limits<std::uint64_t>::max)() - left) {
    return false;
  }
  result = left + right;
  return true;
}

class Reader {
public:
  explicit Reader(ByteView bytes) : bytes_(bytes) {}

  bool Contains(std::size_t offset, std::size_t count) const
  {
    return offset <= bytes_.size && count <= bytes_.size - offset;
  }

  bool ReadU16(std::size_t offset, std::uint16_t& value) const
  {
    if (!Contains(offset, 2)) {
      return false;
    }
    value = static_cast<std::uint16_t>(bytes_.data[offset]) |
            (static_cast<std::uint16_t>(bytes_.data[offset + 1]) << 8);
    return true;
  }

  bool ReadU32(std::size_t offset, std::uint32_t& value) const
  {
    if (!Contains(offset, 4)) {
      return false;
    }
    value = static_cast<std::uint32_t>(bytes_.data[offset]) |
            (static_cast<std::uint32_t>(bytes_.data[offset + 1]) << 8) |
            (static_cast<std::uint32_t>(bytes_.data[offset + 2]) << 16) |
            (static_cast<std::uint32_t>(bytes_.data[offset + 3]) << 24);
    return true;
  }

  std::uint8_t Byte(std::size_t offset) const { return bytes_.data[offset]; }

private:
  ByteView bytes_;
};

XmvParseResult Failure(XmvParseErrorCode code, std::size_t offset,
                       std::string message)
{
  XmvParseResult result;
  result.error.code = code;
  result.error.offset = static_cast<std::uint64_t>(offset);
  result.error.message = std::move(message);
  return result;
}

std::string AtIndex(const char* label, std::size_t index,
                    const char* detail)
{
  std::ostringstream message;
  message << label << ' ' << index << ' ' << detail;
  return message.str();
}

} // namespace

const char *XmvParseErrorCodeName(XmvParseErrorCode code) noexcept
{
  switch (code) {
  case XmvParseErrorCode::None:
    return "none";
  case XmvParseErrorCode::IoError:
    return "io_error";
  case XmvParseErrorCode::FileTooLarge:
    return "file_too_large";
  case XmvParseErrorCode::Truncated:
    return "truncated";
  case XmvParseErrorCode::InvalidMagic:
    return "invalid_magic";
  case XmvParseErrorCode::UnsupportedVersion:
    return "unsupported_version";
  case XmvParseErrorCode::InvalidHeader:
    return "invalid_header";
  case XmvParseErrorCode::InvalidAudioTrack:
    return "invalid_audio_track";
  case XmvParseErrorCode::InvalidPacket:
    return "invalid_packet";
  case XmvParseErrorCode::InvalidFrame:
    return "invalid_frame";
  case XmvParseErrorCode::LimitExceeded:
    return "limit_exceeded";
  case XmvParseErrorCode::TrailingData:
    return "trailing_data";
  }
  return "unknown";
}

XmvParseResult ParseXmv(ByteView bytes, const XmvParseLimits& limits)
{
  if (bytes.size > 0 && bytes.data == nullptr) {
    return Failure(XmvParseErrorCode::InvalidHeader, 0,
                   "non-empty byte view has a null data pointer");
  }
  if (bytes.size > limits.maxFileBytes) {
    return Failure(XmvParseErrorCode::FileTooLarge, 0,
                   "XMV exceeds the configured file-size limit");
  }
  if (bytes.size < kMinimumHeaderSize) {
    return Failure(XmvParseErrorCode::Truncated, bytes.size,
                   "file is smaller than the 36-byte XMV header");
  }

  const Reader reader(bytes);
  if (reader.Byte(12) != 'x' || reader.Byte(13) != 'o' ||
      reader.Byte(14) != 'b' || reader.Byte(15) != 'X') {
    return Failure(XmvParseErrorCode::InvalidMagic, 12,
                   "expected XMV magic xobX");
  }

  XmvParseResult result;
  XmvMetadata& movie = result.metadata;
  movie.fileSize = static_cast<std::uint64_t>(bytes.size);

  std::uint16_t audioTrackCount = 0;
  reader.ReadU32(0, movie.initialNextPacketSize);
  reader.ReadU32(4, movie.firstPacketEndOffset);
  reader.ReadU32(8, movie.declaredMaxPacketSize);
  reader.ReadU32(16, movie.version);
  reader.ReadU32(20, movie.width);
  reader.ReadU32(24, movie.height);
  reader.ReadU32(28, movie.durationMs);
  reader.ReadU16(32, audioTrackCount);
  reader.ReadU16(34, movie.headerReserved);

  if (movie.version != 2 && movie.version != 4) {
    return Failure(XmvParseErrorCode::UnsupportedVersion, 16,
                   "only XMV versions 2 and 4 are supported");
  }
  if (movie.width == 0 || movie.height == 0) {
    return Failure(XmvParseErrorCode::InvalidHeader, 20,
                   "video dimensions must be non-zero");
  }
  if (audioTrackCount > limits.maxAudioTracks) {
    return Failure(XmvParseErrorCode::LimitExceeded, 32,
                   "audio-track count exceeds the configured limit");
  }

  std::size_t audioHeadersSize = 0;
  std::size_t headerSize = 0;
  if (!CheckedMultiply(audioTrackCount, kAudioTrackHeaderSize,
                       audioHeadersSize) ||
      !CheckedAdd(kMinimumHeaderSize, audioHeadersSize, headerSize)) {
    return Failure(XmvParseErrorCode::InvalidHeader, 32,
                   "audio-track headers overflow the address space");
  }
  if (!reader.Contains(0, headerSize)) {
    return Failure(XmvParseErrorCode::Truncated, bytes.size,
                   "file ends inside the audio-track headers");
  }
  movie.headerSize = static_cast<std::uint64_t>(headerSize);

  try {
    movie.audioTracks.reserve(audioTrackCount);
    movie.totalAudioBytes.assign(audioTrackCount, 0);
  } catch (const std::exception&) {
    return Failure(XmvParseErrorCode::LimitExceeded, 32,
                   "could not allocate audio-track metadata");
  }

  for (std::size_t i = 0; i < audioTrackCount; ++i) {
    const std::size_t offset = kMinimumHeaderSize + i * kAudioTrackHeaderSize;
    XmvAudioTrackMetadata track;
    reader.ReadU16(offset, track.codecTag);
    reader.ReadU16(offset + 2, track.channels);
    reader.ReadU32(offset + 4, track.sampleRate);
    reader.ReadU16(offset + 8, track.bitsPerSample);
    reader.ReadU16(offset + 10, track.flags);

    if (track.channels == 0 || track.sampleRate == 0) {
      return Failure(XmvParseErrorCode::InvalidAudioTrack, offset,
                     AtIndex("audio track", i,
                             "has zero channels or sample rate"));
    }

    track.nominalBitRate = static_cast<std::uint64_t>(track.bitsPerSample) *
                           track.sampleRate * track.channels;
    track.blockAlignment = 36u * static_cast<std::uint32_t>(track.channels);
    movie.audioTracks.push_back(track);
  }

  if (movie.firstPacketEndOffset < headerSize) {
    return Failure(XmvParseErrorCode::InvalidHeader, 4,
                   "first-packet end precedes the variable-length header");
  }
  if (movie.firstPacketEndOffset > bytes.size) {
    return Failure(XmvParseErrorCode::Truncated, 4,
                   "first packet extends beyond the file");
  }

  const std::size_t firstPacketSize =
    static_cast<std::size_t>(movie.firstPacketEndOffset) - headerSize;
  if (firstPacketSize == 0) {
    if (headerSize != bytes.size) {
      return Failure(XmvParseErrorCode::TrailingData, headerSize,
                     "empty XMV has trailing bytes");
    }
    if (movie.initialNextPacketSize != 0) {
      return Failure(XmvParseErrorCode::InvalidHeader, 0,
                     "empty XMV advertises another packet");
    }
    result.success = true;
    return result;
  }
  if (firstPacketSize > (std::numeric_limits<std::uint32_t>::max)()) {
    return Failure(XmvParseErrorCode::InvalidHeader, 4,
                   "first packet size cannot be represented by XMV");
  }

  std::size_t packetOffset = headerSize;
  std::uint32_t packetSize = static_cast<std::uint32_t>(firstPacketSize);
  std::uint64_t runningTimestampMs = 0;
  bool firstPacket = true;

  while (packetSize != 0) {
    if (movie.packets.size() >= limits.maxPackets) {
      return Failure(XmvParseErrorCode::LimitExceeded, packetOffset,
                     "packet count exceeds the configured limit");
    }
    if (movie.packets.size() >
        (std::numeric_limits<std::uint32_t>::max)()) {
      return Failure(XmvParseErrorCode::LimitExceeded, packetOffset,
                     "packet index cannot be represented in metadata");
    }

    std::size_t audioPacketHeadersSize = 0;
    std::size_t packetHeaderSize = 0;
    if (!CheckedMultiply(audioTrackCount, kAudioPacketHeaderSize,
                         audioPacketHeadersSize) ||
        !CheckedAdd(kPacketBaseHeaderSize, audioPacketHeadersSize,
                    packetHeaderSize)) {
      return Failure(XmvParseErrorCode::InvalidPacket, packetOffset,
                     "packet header size overflows the address space");
    }
    if (packetSize < packetHeaderSize) {
      return Failure(XmvParseErrorCode::InvalidPacket, packetOffset,
                     "packet is smaller than its stream headers");
    }
    if (movie.declaredMaxPacketSize != 0 &&
        packetSize > movie.declaredMaxPacketSize) {
      return Failure(XmvParseErrorCode::InvalidPacket, packetOffset,
                     "packet exceeds the file's declared maximum size");
    }

    std::size_t packetEnd = 0;
    if (!CheckedAdd(packetOffset, packetSize, packetEnd) ||
        packetEnd > bytes.size) {
      return Failure(XmvParseErrorCode::Truncated, packetOffset,
                     "packet extends beyond the file");
    }

    XmvPacketMetadata packet;
    packet.index = static_cast<std::uint32_t>(movie.packets.size());
    packet.offset = static_cast<std::uint64_t>(packetOffset);
    packet.size = packetSize;
    packet.firstFrameIndex = static_cast<std::uint64_t>(movie.frames.size());
    packet.payloadOffset = static_cast<std::uint64_t>(packetOffset +
                                                      packetHeaderSize);

    std::uint32_t videoWord = 0;
    reader.ReadU32(packetOffset, packet.nextPacketSize);
    reader.ReadU32(packetOffset + 4, videoWord);
    packet.encodedVideoDataSize = videoWord & kPacketDataSizeMask;
    packet.declaredFrameCount = static_cast<std::uint8_t>((videoWord >> 23) &
                                                          0xFFu);
    packet.timingSliceCount = packet.declaredFrameCount == 0
                                ? 1u
                                : packet.declaredFrameCount;
    packet.hasVideoExtraData = (videoWord & 0x80000000u) != 0;

    if (firstPacket && packet.nextPacketSize != movie.initialNextPacketSize) {
      return Failure(XmvParseErrorCode::InvalidHeader, 0,
                     "initial next-packet size disagrees with packet zero");
    }
    firstPacket = false;

    const std::uint32_t videoAlignmentAdjustment =
      static_cast<std::uint32_t>(audioTrackCount) * 4u;
    if (packet.encodedVideoDataSize < videoAlignmentAdjustment) {
      return Failure(XmvParseErrorCode::InvalidPacket, packetOffset + 4,
                     "video size is smaller than the audio alignment quirk");
    }
    packet.adjustedVideoDataSize = packet.encodedVideoDataSize -
                                   videoAlignmentAdjustment;

    try {
      packet.audioChunks.reserve(audioTrackCount);
    } catch (const std::exception&) {
      return Failure(XmvParseErrorCode::LimitExceeded, packetOffset,
                     "could not allocate packet audio metadata");
    }

    std::size_t audioHeaderOffset = packetOffset + kPacketBaseHeaderSize;
    std::uint32_t previousAudioSize = 0;
    for (std::size_t trackIndex = 0; trackIndex < audioTrackCount;
         ++trackIndex) {
      std::uint32_t audioWord = 0;
      reader.ReadU32(audioHeaderOffset, audioWord);
      XmvAudioChunkMetadata chunk;
      chunk.trackIndex = static_cast<std::uint32_t>(trackIndex);
      chunk.headerOffset = static_cast<std::uint64_t>(audioHeaderOffset);
      chunk.declaredSize = audioWord & kPacketDataSizeMask;
      chunk.dataSize = chunk.declaredSize;
      if (chunk.dataSize == 0 && trackIndex != 0) {
        chunk.dataSize = previousAudioSize;
      }
      previousAudioSize = chunk.dataSize;
      packet.audioChunks.push_back(chunk);
      audioHeaderOffset += kAudioPacketHeaderSize;
    }

    std::size_t videoRegionOffset = packetOffset + packetHeaderSize;
    std::size_t videoRegionEnd = 0;
    if (!CheckedAdd(videoRegionOffset, packet.adjustedVideoDataSize,
                    videoRegionEnd) || videoRegionEnd > packetEnd) {
      return Failure(XmvParseErrorCode::InvalidPacket, packetOffset + 4,
                     "video region extends beyond its packet");
    }

    std::size_t dataEnd = videoRegionEnd;
    for (std::size_t trackIndex = 0; trackIndex < packet.audioChunks.size();
         ++trackIndex) {
      XmvAudioChunkMetadata& chunk = packet.audioChunks[trackIndex];
      chunk.dataOffset = static_cast<std::uint64_t>(dataEnd);
      std::size_t chunkEnd = 0;
      if (!CheckedAdd(dataEnd, chunk.dataSize, chunkEnd) ||
          chunkEnd > packetEnd) {
        return Failure(XmvParseErrorCode::InvalidPacket,
                       static_cast<std::size_t>(chunk.headerOffset),
                       AtIndex("audio chunk", trackIndex,
                               "extends beyond its packet"));
      }
      dataEnd = chunkEnd;
      std::uint64_t audioTotal = 0;
      if (!CheckedAdd64(movie.totalAudioBytes[trackIndex], chunk.dataSize,
                        audioTotal)) {
        return Failure(XmvParseErrorCode::InvalidPacket, packetOffset,
                       "total audio byte count overflows");
      }
      movie.totalAudioBytes[trackIndex] = audioTotal;
    }
    packet.packetPaddingSize = static_cast<std::uint32_t>(packetEnd - dataEnd);

    std::size_t frameOffset = videoRegionOffset;
    std::size_t videoPayloadSize = packet.adjustedVideoDataSize;
    if (packet.hasVideoExtraData) {
      if (videoPayloadSize < 4) {
        return Failure(XmvParseErrorCode::InvalidPacket, videoRegionOffset,
                       "extradata flag is set without four bytes of data");
      }
      std::uint32_t extraData = 0;
      reader.ReadU32(frameOffset, extraData);
      packet.rawVideoExtraData = extraData;
      frameOffset += 4;
      videoPayloadSize -= 4;
    }
    packet.videoDataOffset = static_cast<std::uint64_t>(frameOffset);
    packet.videoDataSize = static_cast<std::uint32_t>(videoPayloadSize);

    // A zero frame count is an audio-only timing slice when audio tracks are
    // present. FFmpeg normalizes it to one slice but does not consume video.
    const std::uint32_t framesToParse =
      packet.declaredFrameCount == 0 && audioTrackCount != 0
        ? 0u
        : packet.timingSliceCount;

    if (framesToParse > limits.maxFrames - movie.frames.size()) {
      return Failure(XmvParseErrorCode::LimitExceeded, packetOffset + 4,
                     "frame count exceeds the configured limit");
    }
    try {
      movie.frames.reserve(movie.frames.size() + framesToParse);
    } catch (const std::exception&) {
      return Failure(XmvParseErrorCode::LimitExceeded, packetOffset,
                     "could not allocate frame metadata");
    }

    const std::size_t videoPayloadEnd = frameOffset + videoPayloadSize;
    for (std::uint32_t frameIndex = 0; frameIndex < framesToParse;
         ++frameIndex) {
      if (frameOffset > videoPayloadEnd || videoPayloadEnd - frameOffset < 4) {
        return Failure(XmvParseErrorCode::InvalidFrame, frameOffset,
                       AtIndex("frame", frameIndex,
                               "has no complete four-byte header"));
      }

      std::uint32_t frameWord = 0;
      reader.ReadU32(frameOffset, frameWord);
      const std::uint32_t frameSizeWords = frameWord & kFrameSizeMask;
      const std::uint32_t frameSize = frameSizeWords * 4u + 4u;
      const std::uint32_t timestampDelta = frameWord >> 17;
      const std::size_t frameDataOffset = frameOffset + 4;

      if (frameSize > videoPayloadEnd - frameDataOffset) {
        return Failure(XmvParseErrorCode::InvalidFrame, frameOffset,
                       AtIndex("frame", frameIndex,
                               "payload extends beyond the video region"));
      }

      std::uint64_t presentationTimestamp = 0;
      if (!CheckedAdd64(runningTimestampMs, timestampDelta,
                        presentationTimestamp)) {
        return Failure(XmvParseErrorCode::InvalidFrame, frameOffset,
                       "frame timestamp overflows 64 bits");
      }
      runningTimestampMs = presentationTimestamp;

      XmvFrameMetadata frame;
      frame.index = static_cast<std::uint64_t>(movie.frames.size());
      frame.packetIndex = packet.index;
      frame.indexInPacket = frameIndex;
      frame.headerOffset = static_cast<std::uint64_t>(frameOffset);
      frame.dataOffset = static_cast<std::uint64_t>(frameDataOffset);
      frame.dataSize = frameSize;
      frame.timestampDeltaMs = timestampDelta;
      frame.presentationTimestampMs = presentationTimestamp;
      // XMV stores WMV2 payload words in the opposite byte order from the
      // elementary stream consumed by the decoder. The frame-type flag is in
      // the first decoded byte, which is byte 3 of the first raw word.
      frame.keyFrame = (reader.Byte(frameDataOffset + 3) & 0x80u) == 0;
      movie.frames.push_back(frame);

      frameOffset = frameDataOffset + frameSize;
    }

    packet.parsedFrameCount = framesToParse;
    packet.videoPaddingSize = static_cast<std::uint32_t>(videoPayloadEnd -
                                                         frameOffset);
    std::uint64_t videoTotal = 0;
    if (!CheckedAdd64(movie.totalVideoRegionBytes,
                      packet.adjustedVideoDataSize, videoTotal)) {
      return Failure(XmvParseErrorCode::InvalidPacket, packetOffset,
                     "total video byte count overflows");
    }
    movie.totalVideoRegionBytes = videoTotal;

    try {
      movie.packets.push_back(std::move(packet));
    } catch (const std::exception&) {
      return Failure(XmvParseErrorCode::LimitExceeded, packetOffset,
                     "could not allocate packet metadata");
    }

    packetOffset = packetEnd;
    packetSize = movie.packets.back().nextPacketSize;
    if (packetSize == 0) {
      if (packetOffset != bytes.size) {
        return Failure(XmvParseErrorCode::TrailingData, packetOffset,
                       "bytes remain after the final packet");
      }
    } else if (packetOffset == bytes.size) {
      return Failure(XmvParseErrorCode::Truncated, packetOffset,
                     "final packet advertises a missing successor");
    }
  }

  result.success = true;
  return result;
}

XmvParseResult ParseXmvFile(const std::filesystem::path& path,
                            const XmvParseLimits& limits)
{
  std::ifstream input(path, std::ios::binary | std::ios::ate);
  if (!input) {
    return Failure(XmvParseErrorCode::IoError, 0,
                   "could not open XMV file");
  }

  const std::ifstream::pos_type end = input.tellg();
  if (end < std::ifstream::pos_type{0}) {
    return Failure(XmvParseErrorCode::IoError, 0,
                   "could not determine XMV file size");
  }

  const auto fileSize = static_cast<std::uintmax_t>(end);
  if (fileSize > limits.maxFileBytes ||
      fileSize > (std::numeric_limits<std::size_t>::max)() ||
      fileSize > static_cast<std::uintmax_t>(
                   (std::numeric_limits<std::streamsize>::max)())) {
    return Failure(XmvParseErrorCode::FileTooLarge, 0,
                   "XMV exceeds the addressable or configured file size");
  }

  std::vector<std::uint8_t> bytes;
  try {
    bytes.resize(static_cast<std::size_t>(fileSize));
  } catch (const std::exception&) {
    return Failure(XmvParseErrorCode::FileTooLarge, 0,
                   "could not allocate a buffer for the XMV file");
  }

  input.seekg(0, std::ios::beg);
  if (!bytes.empty()) {
    input.read(reinterpret_cast<char*>(bytes.data()),
               static_cast<std::streamsize>(bytes.size()));
    if (!input || input.gcount() != static_cast<std::streamsize>(bytes.size())) {
      return Failure(XmvParseErrorCode::IoError, 0,
                     "could not read the complete XMV file");
    }
  }

  return ParseXmv(bytes, limits);
}

} // namespace reburn::core::movies
