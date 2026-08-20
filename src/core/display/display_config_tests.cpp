#include "display_config.h"
#include "../time/frame_pacer.h"

#include <chrono>
#include <cstdint>
#include <iostream>
#include <stdexcept>

namespace {

namespace display = reburn::core::display;
namespace time = reburn::core::time;

void Require(bool condition, const char *message)
{
  if (!condition) {
    throw std::runtime_error(message);
  }
}

void TestProfiles()
{
  const auto defaults = display::ParseDisplayConfig({});
  Require(static_cast<bool>(defaults), "default display profile should parse");
  Require(defaults.config.width == 640 && defaults.config.height == 480,
          "compatibility profile should remain 640x480");
  Require(defaults.config.aspect == display::AspectMode::FourByThree,
          "compatibility profile should preserve 4:3");
  Require(defaults.config.vsync, "vsync should default on");

  const auto hd = display::ParseDisplayConfig({
    "1920", "1080", "false", "16:9", "true", "144"
  });
  Require(static_cast<bool>(hd), "1080p profile should parse");
  Require(hd.config.width == 1920 && hd.config.height == 1080,
          "1080p dimensions should be retained");
  Require(hd.config.aspect == display::AspectMode::SixteenByNine,
          "widescreen aspect should be retained");
  Require(hd.config.fpsCap == 144, "high refresh cap should be retained");

  const auto stretched = display::ParseDisplayConfig({
    "1920", "1080", "1", "stretch", "0", "0"
  });
  Require(static_cast<bool>(stretched), "stretch profile should parse");
  Require(stretched.config.fullscreen && !stretched.config.vsync,
          "boolean display settings should parse");
  Require(stretched.config.fpsCap == 0,
          "zero should select backend-defined cadence when explicit");

  Require(!display::ParseDisplayConfig({"1920", "", {}, {}, {}, {}}),
          "one-sided dimensions should be rejected");
  Require(!display::ParseDisplayConfig({"320", "240", {}, {}, {}, {}}),
          "too-small dimensions should be rejected");
  Require(!display::ParseDisplayConfig({"1920", "1080", {}, "21:9", {}, {}}),
          "unsupported aspect should be rejected");
  Require(!display::ParseDisplayConfig({"1920", "1080", {}, {}, {}, "241"}),
          "unbounded frame cap should be rejected");

  const auto ini = display::ParseDisplayConfigIni(
    "\xEF\xBB\xBF; Reburn launcher profile\r\n"
    "[display]\n"
    "width = 1920\n"
    "height=1080\n"
    "aspect=16:9\n"
    "fullscreen=false\n"
    "vsync=true\n"
    "fps_cap=144\n"
    "unknown_future_setting=kept\n"
    "[future]\n"
    "anything=ignored\n"
  );
  Require(static_cast<bool>(ini), "INI display profile should parse");
  Require(ini.config.width == 1920 && ini.config.height == 1080 &&
            ini.config.aspect == display::AspectMode::SixteenByNine &&
            ini.config.fpsCap == 144,
          "INI values should populate the display profile");
  Require(!display::ParseDisplayConfigIni("[display\nwidth=1920\n"),
          "unterminated INI section should be rejected");
  Require(!display::ParseDisplayConfigIni("[display]\nwidth\n"),
          "malformed INI key should be rejected");
}

void TestAspectMath()
{
  const auto pillarbox = display::ComputeAspectFitRect(
    1920, 1080, display::AspectMode::FourByThree);
  Require(pillarbox.left == 240 && pillarbox.top == 0 &&
            pillarbox.width() == 1440 && pillarbox.height() == 1080,
          "1920x1080 4:3 fit should pillarbox to 1440x1080");

  const auto widescreen = display::ComputeAspectFitRect(
    1920, 1080, display::AspectMode::SixteenByNine);
  Require(widescreen.left == 0 && widescreen.top == 0 &&
            widescreen.width() == 1920 && widescreen.height() == 1080,
          "1920x1080 16:9 fit should fill the client");

  const auto stretch = display::ComputeAspectFitRect(
    1000, 700, display::AspectMode::Stretch);
  Require(stretch.left == 0 && stretch.top == 0 &&
            stretch.width() == 1000 && stretch.height() == 700,
          "stretch should fill the client");
}

void TestFrameMath()
{
  using namespace std::chrono_literals;
  Require(time::FramePacer::PresentationTime(0, 60) == 0ns,
          "frame zero should start at zero");
  Require(time::FramePacer::PresentationTime(60, 60) == 1s,
          "60 frames should equal one second");
  Require(time::FramePacer::PresentationTime(30, 30) == 1s,
          "30 frames should equal one second");
  Require(time::FramePacer::PresentationTime(1, 120) == 8'333'333ns,
          "120Hz frame duration should use rational nanoseconds");
  Require(
    time::FramePacer::PresentationTime(1, 60000, 1001) == 16'683'333ns,
    "59.94Hz frame duration should retain its rational rate");
  Require(
    time::FramePacer::PresentationTime(60000, 60000, 1001) == 1001s,
    "rational frame rate should not drift over a long interval");
  Require(time::FramePacer::PresentationTime(0, 0) == 0ns,
          "zero-rate input should be safe");

  const auto epoch = std::chrono::steady_clock::time_point{};
  time::FramePacer pacer(144);
  pacer.Reset(epoch);
  Require(pacer.DeadlineForFrame(144) - epoch == 1s,
          "pacer deadlines should not drift over one second");
  Require(pacer.SetFrameRate(60000, 1001),
          "pacer should accept an NTSC rational frame rate");
  Require(pacer.FrameRate().numerator == 60000 &&
            pacer.FrameRate().denominator == 1001,
          "pacer should retain the exact rational frame rate");
}

} // namespace

int main()
{
  try {
    TestProfiles();
    TestAspectMath();
    TestFrameMath();
  } catch (const std::exception &exception) {
    std::cerr << exception.what() << '\n';
    return 1;
  }
  std::cout << "display and timing core tests passed\n";
  return 0;
}
