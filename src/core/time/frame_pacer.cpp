#include "frame_pacer.h"

#include <limits>

namespace reburn::core::time {

FramePacer::FramePacer(std::uint32_t framesPerSecond) noexcept
{
  if (!SetFramesPerSecond(framesPerSecond)) {
    frameRate_ = {};
  }
  Reset();
}

bool FramePacer::SetFramesPerSecond(std::uint32_t framesPerSecond) noexcept
{
  return SetFrameRate(framesPerSecond, 1);
}

bool FramePacer::SetFrameRate(
  std::uint32_t numerator,
  std::uint32_t denominator
) noexcept
{
  if (numerator == 0 || denominator == 0 || numerator > 1'000'000 ||
      denominator > 1'000'000) {
    return false;
  }
  frameRate_ = {numerator, denominator};
  return true;
}

std::uint32_t FramePacer::FramesPerSecond() const noexcept
{
  return frameRate_.denominator == 0
    ? 0
    : frameRate_.numerator / frameRate_.denominator;
}

RationalFrameRate FramePacer::FrameRate() const noexcept
{
  return frameRate_;
}

void FramePacer::Reset(std::chrono::steady_clock::time_point epoch) noexcept
{
  epoch_ = epoch;
}

std::chrono::nanoseconds FramePacer::PresentationTime(
  std::uint64_t frameIndex,
  std::uint32_t framesPerSecond
) noexcept
{
  return PresentationTime(frameIndex, framesPerSecond, 1);
}

std::chrono::nanoseconds FramePacer::PresentationTime(
  std::uint64_t frameIndex,
  std::uint32_t numerator,
  std::uint32_t denominator
) noexcept
{
  if (numerator == 0 || denominator == 0) {
    return std::chrono::nanoseconds::zero();
  }

  constexpr std::uint64_t kNanosecondsPerSecond = 1'000'000'000ull;
  const std::uint64_t wholeUnits = frameIndex / numerator;
  const std::uint64_t remainder = frameIndex % numerator;
  const std::uint64_t maxCount =
    static_cast<std::uint64_t>(
      (std::numeric_limits<std::chrono::nanoseconds::rep>::max)());

  if (wholeUnits > maxCount / denominator ||
      wholeUnits * denominator > maxCount / kNanosecondsPerSecond) {
    return std::chrono::nanoseconds::max();
  }

  const std::uint64_t secondsPart =
    wholeUnits * denominator * kNanosecondsPerSecond;
  if (remainder > maxCount / denominator ||
      remainder * denominator >
        maxCount / kNanosecondsPerSecond) {
    return std::chrono::nanoseconds::max();
  }
  const std::uint64_t fractionalPart =
    (remainder * denominator * kNanosecondsPerSecond) / numerator;
  if (secondsPart > maxCount - fractionalPart) {
    return std::chrono::nanoseconds::max();
  }
  return std::chrono::nanoseconds(
    static_cast<std::chrono::nanoseconds::rep>(
      secondsPart + fractionalPart));
}

std::chrono::steady_clock::time_point FramePacer::DeadlineForFrame(
  std::uint64_t frameIndex
) const noexcept
{
  return epoch_ + PresentationTime(
    frameIndex, frameRate_.numerator, frameRate_.denominator);
}

} // namespace reburn::core::time
