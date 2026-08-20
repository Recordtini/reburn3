#include "core/movies/xmv.h"
#include "movies/ffmpeg_process_decoder.h"

#include <Windows.h>

#include <chrono>
#include <filesystem>
#include <iostream>
#include <string>
#include <string_view>

namespace {

namespace movies = reburn::core::movies;
namespace native = reburn::movies;

void PrintUsage()
{
  std::cerr
    << "Usage: reburn3-movie-probe --ffmpeg <ffmpeg.exe> --input <movie.xmv>\n";
}

const char* StateName(native::FfmpegDecoderState state)
{
  switch (state) {
  case native::FfmpegDecoderState::Idle: return "idle";
  case native::FfmpegDecoderState::Starting: return "starting";
  case native::FfmpegDecoderState::Running: return "running";
  case native::FfmpegDecoderState::Completed: return "completed";
  case native::FfmpegDecoderState::Cancelled: return "cancelled";
  case native::FfmpegDecoderState::Failed: return "failed";
  }
  return "unknown";
}

} // namespace

int main(int argc, char** argv)
{
  std::filesystem::path ffmpeg;
  std::filesystem::path input;
  for (int index = 1; index < argc; ++index) {
    const std::string_view argument(argv[index]);
    if (argument == "--ffmpeg" && index + 1 < argc) {
      ffmpeg = std::filesystem::u8path(argv[++index]);
    } else if (argument == "--input" && index + 1 < argc) {
      input = std::filesystem::u8path(argv[++index]);
    } else {
      PrintUsage();
      return 2;
    }
  }
  if (ffmpeg.empty() || input.empty()) {
    PrintUsage();
    return 2;
  }

  movies::XmvParseLimits limits;
  limits.maxFileBytes = 512u * 1024u * 1024u;
  const movies::XmvParseResult metadata = movies::ParseXmvFile(input, limits);
  if (!metadata) {
    std::cerr << "XMV parse failed ["
              << movies::XmvParseErrorCodeName(metadata.error.code)
              << "]: " << metadata.error.message << '\n';
    return 1;
  }

  native::FfmpegDecodeRequest request;
  request.ffmpegExecutable = ffmpeg;
  request.inputFile = input;
  request.width = metadata.metadata.width;
  request.height = metadata.metadata.height;

  native::FfmpegProcessDecoder decoder;
  std::string startError;
  if (!decoder.Start(request, &startError)) {
    std::cerr << "Decoder start failed: " << startError << '\n';
    return 1;
  }

  const std::uint64_t timeoutMs =
    static_cast<std::uint64_t>(metadata.metadata.durationMs) + 15000u;
  const std::uint64_t deadline = GetTickCount64() + timeoutMs;
  std::uint64_t consumedFrames = 0;
  std::uint64_t lastSequence = 0;
  for (;;) {
    native::DecodedMovieFrame frame;
    if (decoder.TryTakeLatestFrame(frame)) {
      ++consumedFrames;
      lastSequence = frame.sequence;
      const std::size_t expectedBytes =
        static_cast<std::size_t>(frame.width) * frame.height * 4u;
      if (frame.width != request.width || frame.height != request.height ||
          frame.stride != frame.width * 4u ||
          frame.bgra.size() != expectedBytes) {
        decoder.Cancel();
        decoder.WaitForStop(std::chrono::seconds(10));
        std::cerr << "Decoder returned a malformed BGRA frame\n";
        return 1;
      }
    }

    const native::FfmpegDecoderSnapshot snapshot = decoder.Snapshot();
    if (snapshot.state == native::FfmpegDecoderState::Completed ||
        snapshot.state == native::FfmpegDecoderState::Cancelled ||
        snapshot.state == native::FfmpegDecoderState::Failed) {
      decoder.WaitForStop(std::chrono::seconds(10));
      std::cout << "state=" << StateName(snapshot.state)
                << " published=" << snapshot.publishedFrames
                << " consumed=" << consumedFrames
                << " last_sequence=" << lastSequence
                << " dropped=" << snapshot.droppedFrames << '\n';
      if (!snapshot.error.empty()) {
        std::cerr << snapshot.error << '\n';
      }
      return snapshot.state == native::FfmpegDecoderState::Completed &&
             snapshot.publishedFrames != 0 && consumedFrames != 0
        ? 0
        : 1;
    }

    if (GetTickCount64() >= deadline) {
      decoder.Cancel();
      decoder.WaitForStop(std::chrono::seconds(10));
      std::cerr << "Decoder probe timed out after " << timeoutMs << " ms\n";
      return 1;
    }
    Sleep(2);
  }
}
