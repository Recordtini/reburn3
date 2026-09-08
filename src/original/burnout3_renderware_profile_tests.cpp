#include "burnout3_renderware_profile.h"
#include <iostream>

int main() {
  using namespace reburn;
  using namespace reburn::original;
  int failures = 0;
  const auto check = [&failures](bool condition, const char *name) {
    if (!condition) { ++failures; std::cerr << "FAIL: " << name << '\n'; }
  };
  // Synthetic image metadata and data only; no original game bytes.
  std::vector<uint8_t> bytes(256, 0);
  bytes[8] = 0xC3;
  xbe::Image image;
  image.fileSize = bytes.size();
  image.sha256 = xbe::ComputeSha256({bytes.data(), bytes.size()});
  xbe::Section section;
  section.flags = xbe::Section::kWritableFlag | xbe::Section::kExecutableFlag;
  section.virtualRange = {0x10000, 512};
  section.rawRange = {0, 256};
  image.sections.push_back(section);
  RenderWareBoundaryProfile profile;
  profile.image.sha256 = image.sha256;
  profile.image.fileSize = bytes.size();
  profile.fileChecks.push_back({"synthetic code", 0x10008, {0xC3}, true});
  profile.runtimeRegions.push_back({"synthetic BSS", 0x10100, 256});
  profile.runtimeSlots.push_back({"synthetic callback", RenderWareBoundaryKind::DeviceCallback,
                                  0x10100, 0x10008});
  const auto validate = [&](const RenderWareBoundaryProfile &candidate) {
    return ValidateRenderWareProfile(image, {bytes.data(), bytes.size()}, candidate);
  };
  auto result = validate(profile);
  check(result.matches && result.verifiedFileChecks == 1 && result.preparedBoundaries.size() == 1,
        "valid synthetic profile including BSS slot accepted");
  auto bad = profile;
  bad.fileChecks[0].expectedBytes[0] = 0x90;
  result = validate(bad);
  check(!result.matches && result.preparedBoundaries.empty(), "byte mismatch publishes no boundaries");
  bad = profile; bad.fileChecks[0].address = 0x10100;
  check(!validate(bad).matches, "file signature cannot read zero-fill BSS");
  bad = profile; bad.runtimeSlots[0].address += 1;
  check(!validate(bad).matches, "unaligned pointer rejected");
  bad = profile; bad.runtimeSlots[0].originalTarget = 0x40000;
  check(!validate(bad).matches, "callback outside executable sections rejected");
  bad = profile; bad.runtimeRegions[0].size = 0xFFFFFFFF;
  check(!validate(bad).matches, "overflowing runtime range rejected");
  check(!ValidateRenderWareProfile(image, {bytes.data(), bytes.size()-1}, profile).matches,
        "truncated source rejected");
  check(!ValidateRenderWareProfile(image, {}, profile).matches, "null source rejected");
  bytes[12] ^= 1;
  check(!validate(profile).matches, "changed source hash rejected despite stale parsed metadata");
  std::cout << "RenderWare profile failures: " << failures << '\n';
  return failures == 0 ? 0 : 1;
}
