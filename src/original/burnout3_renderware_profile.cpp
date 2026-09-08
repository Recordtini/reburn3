#include "burnout3_renderware_profile.h"

#include <algorithm>
#include <iomanip>
#include <limits>
#include <sstream>

namespace reburn::original {
namespace {

std::string Address(std::uint32_t address)
{
  std::ostringstream text;
  text << "0x" << std::hex << std::uppercase << std::setfill('0')
       << std::setw(8) << address;
  return text.str();
}

RenderWareFileCheck Pointer(
  const char *name, std::uint32_t address, std::uint32_t value)
{
  return {name, address,
    {static_cast<std::uint8_t>(value),
     static_cast<std::uint8_t>(value >> 8U),
     static_cast<std::uint8_t>(value >> 16U),
     static_cast<std::uint8_t>(value >> 24U)}, false};
}

bool WritableRange(
  const xbe::Image &image, std::uint32_t address, std::uint32_t size)
{
  const auto *section = image.SectionContainingVirtualAddress(address, size);
  return size != 0 && section != nullptr && section->IsWritable();
}

RenderWareBoundaryProfile MakeBurnout3Profile()
{
  RenderWareBoundaryProfile profile;
  profile.image.name = "Burnout 3 USA original RenderWare boundary";
  profile.image.fileSize = 4308992;
  xbe::Sha256Digest digest{};
  xbe::ParseSha256Hex(
    "9f497acd82adb8edfb72cc31aeeb35010b45d32b13a3f1fc6540717ff24d13f9",
    digest);
  profile.image.sha256 = digest;
  profile.image.titleId = 0x4541005BU;
  profile.image.flavor = xbe::ImageFlavor::Retail;
  profile.image.entryPoint = 0x001D2807U;

  // The original RwDevice template starts at 0x003C0AD0. Pointer observations
  // anchor the callback identities without assuming a host struct's packing.
  profile.fileChecks = {
    Pointer("RwDeviceTemplate.fpSystem", 0x003C0AD4U, 0x001DE3C0U),
    Pointer("RwDeviceTemplate.renderStateSet", 0x003C0AE0U, 0x001DA760U),
    Pointer("RwDeviceTemplate.renderStateGet", 0x003C0AE4U, 0x001D9700U),
    Pointer("RwDeviceTemplate.im2DRenderLine", 0x003C0AE8U, 0x001E5F80U),
    Pointer("RwDeviceTemplate.im2DRenderTriangle", 0x003C0AECU, 0x001E60B0U),
    Pointer("RwDeviceTemplate.im2DRenderPrimitive", 0x003C0AF0U, 0x001E6250U),
    Pointer("RwDeviceTemplate.im2DRenderIndexedPrimitive", 0x003C0AF4U, 0x001E6490U),
    Pointer("WorldSectorNode.nodeBody", 0x003C0ECCU, 0x001F3BB0U),
    Pointer("WorldSectorNode.nodeInit", 0x003C0ED8U, 0x001F3D00U),
    Pointer("AtomicNode.nodeBody", 0x003C0FDCU, 0x001F4710U),
    Pointer("AtomicNode.nodeInit", 0x003C0FE8U, 0x001F4A10U),
    {"RwDevice.fpSystem entry", 0x001DE3C0U,
      {0x8B,0x44,0x24,0x04,0x83,0xEC,0x1C,0x83}, true},
    {"RwDevice.renderStateSet entry", 0x001DA760U,
      {0x8B,0x4C,0x24,0x04,0x49,0x83,0xF9,0x1D}, true},
    {"RwDevice.renderStateGet entry", 0x001D9700U,
      {0x8B,0x44,0x24,0x04,0x48,0x83,0xF8,0x1D}, true},
    {"RwDevice.im2DRenderLine entry", 0x001E5F80U,
      {0xA1,0x80,0x92,0x75,0x00,0x8B,0x40,0x60}, true},
    {"RwDevice.im2DRenderTriangle entry", 0x001E60B0U,
      {0xA1,0x80,0x92,0x75,0x00,0x8B,0x40,0x60}, true},
    {"RwDevice.im2DRenderPrimitive entry", 0x001E6250U,
      {0xA1,0x80,0x92,0x75,0x00,0x83,0xEC,0x0C}, true},
    {"RwDevice.im2DRenderIndexedPrimitive entry", 0x001E6490U,
      {0x55,0x8B,0xEC,0x51,0xA1,0x80,0x92,0x75}, true},
    {"WorldSectorNode.body entry", 0x001F3BB0U,
      {0x8B,0x44,0x24,0x08,0x8B,0x4C,0x24,0x04}, true},
    {"AtomicNode.body entry", 0x001F4710U,
      {0x83,0xEC,0x54,0x8B,0x44,0x24,0x5C,0x8B}, true},
    {"Frontend renderer entry", 0x001AE6F0U,
      {0x55,0x8B,0xEC,0x83,0xE4,0xF0,0x83,0xEC}, true},
    {"Frontend helper 001AD350 entry", 0x001AD350U,
      {0x83,0xEC,0x14,0x55,0xE8,0xB7,0xB9,0xE8}, true},
    {"Render state flush 001D7040 entry", 0x001D7040U,
      {0x51,0xA1,0x60,0xDB,0x75,0x00,0x53,0x55}, true},
    {"XdkEntry_00355390", 0x00355390U,
      {0x56,0x8B,0x74,0x24,0x08,0x83,0xFE,0x5C}, true},
    {"XdkEntry_00355610", 0x00355610U,
      {0x8B,0x44,0x24,0x08,0x83,0xF8,0x0C,0x7D}, true},
    {"XdkEntry_0034DCA0", 0x0034DCA0U,
      {0x83,0xEC,0x08,0x53,0x8B,0x5C,0x24,0x10}, true},
    {"XdkEntry_0034EDB0", 0x0034EDB0U,
      {0x8B,0x0D,0x48,0xFB,0x35,0x00,0x53,0x8B}, true},
    {"XdkEntry_00350000", 0x00350000U,
      {0x55,0x8B,0xEC,0x83,0xEC,0x08,0x53,0x56}, true},
  };

  profile.runtimeRegions = {
    {"RwGlobals through stdFunc[29]", 0x007592A0U, 0xBCU},
    {"RwDevice", 0x007592B0U, 0x38U},
    {"RwGlobals.stdFunc[29]", 0x007592E8U, 29U * 4U},
    {"WorldSectorNode definition prefix", 0x003C0EC8U, 0x14U},
    {"AtomicNode definition prefix", 0x003C0FD8U, 0x14U},
  };
  using Kind = RenderWareBoundaryKind;
  profile.runtimeSlots = {
    {"RwDevice.fpSystem", Kind::DeviceCallback, 0x007592B4U, 0x001DE3C0U},
    {"RwDevice.renderStateSet", Kind::DeviceCallback, 0x007592C0U, 0x001DA760U},
    {"RwDevice.renderStateGet", Kind::DeviceCallback, 0x007592C4U, 0x001D9700U},
    {"RwDevice.im2DRenderLine", Kind::DeviceCallback, 0x007592C8U, 0x001E5F80U},
    {"RwDevice.im2DRenderTriangle", Kind::DeviceCallback, 0x007592CCU, 0x001E60B0U},
    {"RwDevice.im2DRenderPrimitive", Kind::DeviceCallback, 0x007592D0U, 0x001E6250U},
    {"RwDevice.im2DRenderIndexedPrimitive", Kind::DeviceCallback, 0x007592D4U, 0x001E6490U},
    {"stdFunc[20] RasterShowRaster", Kind::StandardFunction, 0x00759338U, std::nullopt},
    {"stdFunc[21] CameraClear", Kind::StandardFunction, 0x0075933CU, std::nullopt},
    {"stdFunc[26] NativeTextureRead", Kind::StandardFunction, 0x00759350U, std::nullopt},
    {"WorldSectorNode.nodeBody", Kind::PipelineNodeBody, 0x003C0ECCU, 0x001F3BB0U},
    {"AtomicNode.nodeBody", Kind::PipelineNodeBody, 0x003C0FDCU, 0x001F4710U},
  };
  return profile;
}

} // namespace

const RenderWareBoundaryProfile &Burnout3RenderWareProfile()
{
  static const auto profile = MakeBurnout3Profile();
  return profile;
}

RenderWareBoundaryValidation ValidateRenderWareProfile(
  const xbe::Image &image, xbe::ByteView source,
  const RenderWareBoundaryProfile &profile)
{
  RenderWareBoundaryValidation result;
  if (source.data == nullptr || source.size == 0) {
    result.mismatches.emplace_back("RenderWare source bytes are empty or invalid");
    return result;
  }
  if (!profile.image.sha256 || !profile.image.fileSize) {
    result.mismatches.emplace_back("RenderWare profile must pin SHA-256 and file size");
    return result;
  }
  const auto identity = xbe::VerifyProfile(image, profile.image);
  result.mismatches = identity.mismatches;
  if (source.size != image.fileSize || source.size != *profile.image.fileSize) {
    result.mismatches.emplace_back("RenderWare source size differs from parsed/profile size");
  }
  if (xbe::ComputeSha256(source) != *profile.image.sha256) {
    result.mismatches.emplace_back("RenderWare source SHA-256 differs from the exact profile");
  }
  if (!result.mismatches.empty()) {
    return result;
  }
  if (profile.fileChecks.empty() || profile.runtimeSlots.empty()) {
    result.mismatches.emplace_back("RenderWare profile has no file checks or boundary slots");
    return result;
  }

  for (const auto &check : profile.fileChecks) {
    const auto prefix = check.name + " at " + Address(check.address) + ": ";
    if (check.expectedBytes.empty() ||
        check.expectedBytes.size() > std::numeric_limits<std::uint32_t>::max()) {
      result.mismatches.push_back(prefix + "invalid signature length");
      continue;
    }
    const auto length = static_cast<std::uint32_t>(check.expectedBytes.size());
    const auto *section = image.SectionContainingVirtualAddress(check.address, length);
    if (section == nullptr || (check.requireExecutable && !section->IsExecutable())) {
      result.mismatches.push_back(prefix + "missing or non-executable section");
      continue;
    }
    const auto offset = image.FileOffsetForVirtualAddress(check.address, length);
    if (!offset || *offset > source.size || length > source.size - *offset) {
      result.mismatches.push_back(prefix + "signature has no complete file-backed range");
      continue;
    }
    if (!std::equal(check.expectedBytes.begin(), check.expectedBytes.end(),
                    source.data + static_cast<std::size_t>(*offset))) {
      result.mismatches.push_back(prefix + "original bytes differ");
      continue;
    }
    ++result.verifiedFileChecks;
  }

  for (const auto &region : profile.runtimeRegions) {
    if (!WritableRange(image, region.address, region.size)) {
      result.mismatches.push_back(region.name + " at " + Address(region.address) +
        ": runtime region is not contained in a writable image section");
    }
  }
  for (const auto &slot : profile.runtimeSlots) {
    if ((slot.address & 3U) != 0 || !WritableRange(image, slot.address, 4U)) {
      result.mismatches.push_back(slot.name + " at " + Address(slot.address) +
        ": runtime pointer slot is unaligned or outside writable image memory");
    }
    if (slot.originalTarget) {
      const auto *target = image.SectionContainingVirtualAddress(*slot.originalTarget);
      if (target == nullptr || !target->IsExecutable()) {
        result.mismatches.push_back(slot.name + ": original callback target is not executable");
      }
    }
  }
  result.matches = result.mismatches.empty();
  if (result.matches) {
    result.preparedBoundaries = profile.runtimeSlots;
  }
  return result;
}

} // namespace reburn::original
