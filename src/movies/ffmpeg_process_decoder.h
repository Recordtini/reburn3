#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace reburn::movies {

enum class FfmpegDecoderState {
  Idle,
  Starting,
  Running,
  Completed,
  Cancelled,
  Failed,
};

struct FfmpegDecodeRequest {
  // This is deliberately supplied by the caller. CreateProcessW can launch a
  // 64-bit ffmpeg.exe from the 32-bit Reburn launcher without an intermediate
  // shell or matching-process-bitness requirement.
  std::filesystem::path ffmpegExecutable;
  std::filesystem::path inputFile;
  std::uint32_t width = 0;
  std::uint32_t height = 0;
  bool loop = false;

  // Kept intentionally tiny: the renderer consumes the newest complete frame
  // and stale frames are discarded. Only capacities 2 and 3 are accepted.
  std::size_t queueCapacity = 3;
};

struct DecodedMovieFrame {
  std::uint64_t sequence = 0;
  std::chrono::nanoseconds presentationTime{};
  std::uint32_t width = 0;
  std::uint32_t height = 0;
  std::uint32_t stride = 0;
  std::vector<std::uint8_t> bgra;
};

struct FfmpegDecoderSnapshot {
  FfmpegDecoderState state = FfmpegDecoderState::Idle;
  std::uint64_t publishedFrames = 0;
  std::uint64_t droppedFrames = 0;
  std::size_t queuedFrames = 0;
  std::uint32_t nativeError = 0;
  std::uint32_t childExitCode = 0;
  std::string error;
  std::string stderrTail;
};

// An asynchronous, one-movie decoder. Frames are normalized by FFmpeg to
// 30-fps CFR BGRA and paced against a steady clock before publication. The
// consumer never blocks: TryTakeLatestFrame returns the newest complete frame
// and discards older queued frames.
class FfmpegProcessDecoder final {
public:
  FfmpegProcessDecoder();
  ~FfmpegProcessDecoder();

  FfmpegProcessDecoder(const FfmpegProcessDecoder&) = delete;
  FfmpegProcessDecoder& operator=(const FfmpegProcessDecoder&) = delete;
  FfmpegProcessDecoder(FfmpegProcessDecoder&&) = delete;
  FfmpegProcessDecoder& operator=(FfmpegProcessDecoder&&) = delete;

  // Returns after accepting the request and starting the worker thread. File
  // and CreateProcess failures are reported asynchronously in Snapshot(). A
  // false result means the request itself was invalid or a worker is active.
  bool Start(const FfmpegDecodeRequest& request, std::string* error = nullptr);

  // Safe from any thread. Cancellation signals the worker and terminates the
  // child Job Object, which also prevents descendant/orphan processes.
  void Cancel() noexcept;

  bool TryTakeLatestFrame(DecodedMovieFrame& frame);
  FfmpegDecoderSnapshot Snapshot() const;

  // Optional synchronization for shutdown/tests. Frame consumption remains
  // nonblocking. A negative timeout waits indefinitely.
  bool WaitForStop(std::chrono::milliseconds timeout);

private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

} // namespace reburn::movies
