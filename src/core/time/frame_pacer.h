#ifndef REBURN_CORE_FRAME_PACER_H
#define REBURN_CORE_FRAME_PACER_H

#include <chrono>
#include <cstdint>

namespace reburn::core::time {

struct RationalFrameRate {
  std::uint32_t numerator = 60;
  std::uint32_t denominator = 1;
};

// Timing helpers for native Reburn loops. They use steady_clock (QPC on
// Windows implementations) and integer rational arithmetic so 59.94 (60000 /
// 1001), 60, and high-refresh rates do not accumulate floating-point drift.
// The Cxbx compatibility path does not use this class yet; it remains the
// boundary for game timing.
class FramePacer final {
public:
  explicit FramePacer(std::uint32_t framesPerSecond = 60) noexcept;

  bool SetFramesPerSecond(std::uint32_t framesPerSecond) noexcept;
  bool SetFrameRate(
    std::uint32_t numerator,
    std::uint32_t denominator
  ) noexcept;
  std::uint32_t FramesPerSecond() const noexcept;
  RationalFrameRate FrameRate() const noexcept;

  void Reset(
    std::chrono::steady_clock::time_point epoch =
      std::chrono::steady_clock::now()
  ) noexcept;

  std::chrono::steady_clock::time_point DeadlineForFrame(
    std::uint64_t frameIndex
  ) const noexcept;

  // Exact presentation time relative to frame zero. This is also useful for
  // media streams whose source rate is fixed and must not be duplicated just
  // because the host display runs at a higher refresh rate.
  static std::chrono::nanoseconds PresentationTime(
    std::uint64_t frameIndex,
    std::uint32_t framesPerSecond
  ) noexcept;

  static std::chrono::nanoseconds PresentationTime(
    std::uint64_t frameIndex,
    std::uint32_t numerator,
    std::uint32_t denominator
  ) noexcept;

private:
  RationalFrameRate frameRate_{};
  std::chrono::steady_clock::time_point epoch_{};
};

} // namespace reburn::core::time

#endif // REBURN_CORE_FRAME_PACER_H
