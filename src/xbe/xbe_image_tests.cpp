#include "xbe_image.h"

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

namespace {

constexpr std::uint32_t kBaseAddress = 0x00010000U;
constexpr std::uint32_t kHeaderSize = 0x00000400U;
constexpr std::uint32_t kTextAddress = 0x00011000U;
constexpr std::uint32_t kDataAddress = 0x00012000U;
constexpr std::uint32_t kEntryPoint = kTextAddress + 0x10U;
constexpr std::uint32_t kThunkAddress = kDataAddress;
constexpr std::uint32_t kRetailEntryKey = 0xA8FC57ABU;
constexpr std::uint32_t kRetailThunkKey = 0x5B6D40B6U;
constexpr std::uint32_t kDebugEntryKey = 0x94859D4BU;
constexpr std::uint32_t kDebugThunkKey = 0xEFB1F152U;
constexpr std::uint32_t kSyntheticTitleId = 0x12345678U;

int failures = 0;

void Check(bool condition, const char *message)
{
  if (!condition) {
    std::cerr << "FAIL: " << message << '\n';
    ++failures;
  }
}

void PutU16(
  std::vector<std::uint8_t> &bytes,
  std::size_t offset,
  std::uint16_t value
)
{
  bytes.at(offset) = static_cast<std::uint8_t>(value);
  bytes.at(offset + 1) = static_cast<std::uint8_t>(value >> 8U);
}

void PutU32(
  std::vector<std::uint8_t> &bytes,
  std::size_t offset,
  std::uint32_t value
)
{
  bytes.at(offset) = static_cast<std::uint8_t>(value);
  bytes.at(offset + 1) = static_cast<std::uint8_t>(value >> 8U);
  bytes.at(offset + 2) = static_cast<std::uint8_t>(value >> 16U);
  bytes.at(offset + 3) = static_cast<std::uint8_t>(value >> 24U);
}

void PutAscii(
  std::vector<std::uint8_t> &bytes,
  std::size_t offset,
  const std::string &text
)
{
  for (std::size_t index = 0; index < text.size(); ++index) {
    bytes.at(offset + index) = static_cast<std::uint8_t>(text[index]);
  }
  bytes.at(offset + text.size()) = 0;
}

void PutSection(
  std::vector<std::uint8_t> &bytes,
  std::size_t offset,
  std::uint32_t flags,
  std::uint32_t virtualAddress,
  std::uint32_t rawOffset,
  std::uint32_t nameAddress
)
{
  PutU32(bytes, offset + 0x00, flags);
  PutU32(bytes, offset + 0x04, virtualAddress);
  PutU32(bytes, offset + 0x08, 0x1000U);
  PutU32(bytes, offset + 0x0C, rawOffset);
  PutU32(bytes, offset + 0x10, 0x100U);
  PutU32(bytes, offset + 0x14, nameAddress);
  PutU32(bytes, offset + 0x18, 1U);
}

std::vector<std::uint8_t> MakeSyntheticXbe(bool debug = false)
{
  std::vector<std::uint8_t> bytes(0x600, 0);
  PutAscii(bytes, 0, "XBEH");
  PutU32(bytes, 0x104, kBaseAddress);
  PutU32(bytes, 0x108, kHeaderSize);
  PutU32(bytes, 0x10C, 0x4000U);
  PutU32(bytes, 0x110, 0x178U);
  PutU32(bytes, 0x114, 0x01020304U);
  PutU32(bytes, 0x118, kBaseAddress + 0x200U);
  PutU32(bytes, 0x11C, 2U);
  PutU32(bytes, 0x120, kBaseAddress + 0x180U);
  PutU32(
    bytes,
    0x128,
    kEntryPoint ^ (debug ? kDebugEntryKey : kRetailEntryKey));
  PutU32(bytes, 0x12C, kBaseAddress + 0x2B0U);
  PutU32(bytes, 0x130, 0x10000U);
  PutU32(bytes, 0x134, 0x100000U);
  PutU32(bytes, 0x138, 0x1000U);
  PutU32(bytes, 0x13C, kBaseAddress);
  PutU32(bytes, 0x140, 0x4000U);
  PutU32(
    bytes,
    0x158,
    kThunkAddress ^ (debug ? kDebugThunkKey : kRetailThunkKey));

  PutSection(
    bytes,
    0x180,
    reburn::xbe::Section::kPreloadFlag |
      reburn::xbe::Section::kExecutableFlag,
    kTextAddress,
    0x400U,
    kBaseAddress + 0x2D0U);
  PutSection(
    bytes,
    0x1B8,
    reburn::xbe::Section::kWritableFlag |
      reburn::xbe::Section::kPreloadFlag,
    kDataAddress,
    0x500U,
    kBaseAddress + 0x2D8U);

  PutU32(bytes, 0x200, 0xB0U);
  PutU32(bytes, 0x204, 0x11223344U);
  PutU32(bytes, 0x208, kSyntheticTitleId);
  const std::u16string title = u"Synthetic XBE";
  for (std::size_t index = 0; index < title.size(); ++index) {
    PutU16(bytes, 0x20C + index * 2, static_cast<std::uint16_t>(title[index]));
  }
  PutU32(bytes, 0x29C, 0x2U);
  PutU32(bytes, 0x2A0, 0x1U);
  PutU32(bytes, 0x2A8, 1U);
  PutU32(bytes, 0x2AC, 0x00000001U);

  PutU32(bytes, 0x2B0, kDataAddress + 0x20U);
  PutU32(bytes, 0x2B4, kDataAddress + 0x28U);
  // The TLS index is intentionally in the zero-fill tail. The retail game
  // uses the same legal layout: the kernel writes this slot during loading.
  PutU32(bytes, 0x2B8, kDataAddress + 0x500U);
  PutU32(bytes, 0x2BC, 0U);
  PutU32(bytes, 0x2C0, 0x10U);
  PutU32(bytes, 0x2C4, 0U);

  PutAscii(bytes, 0x2D0, ".text");
  PutAscii(bytes, 0x2D8, ".data");

  bytes[0x410] = 0xC3U;
  PutU32(bytes, 0x500, 0x80000001U);
  PutU32(bytes, 0x504, 0x8000000EU);
  PutU32(bytes, 0x508, 0x8000016EU);
  PutU32(bytes, 0x50C, 0U);
  PutU32(bytes, 0x520, 0xAABBCCDDU);
  PutU32(bytes, 0x524, 0x01020304U);
  return bytes;
}

reburn::xbe::ParseResult Parse(const std::vector<std::uint8_t> &bytes)
{
  return reburn::xbe::ParseXbe(
    reburn::xbe::ByteView(bytes.data(), bytes.size()));
}

void TestSha256()
{
  const std::string abc = "abc";
  const auto digest = reburn::xbe::ComputeSha256(reburn::xbe::ByteView(
    reinterpret_cast<const std::uint8_t *>(abc.data()), abc.size()));
  Check(
    reburn::xbe::Sha256ToHex(digest) ==
      "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad",
    "portable SHA-256 must match the standard abc vector");

  reburn::xbe::Sha256Digest parsed = {};
  Check(
    reburn::xbe::ParseSha256Hex(reburn::xbe::Sha256ToHex(digest), parsed) &&
      parsed == digest,
    "SHA-256 hex parsing must round trip");
  Check(
    !reburn::xbe::ParseSha256Hex("not-a-digest", parsed),
    "invalid SHA-256 text must be rejected");
}

void TestValidRetailImage()
{
  const std::vector<std::uint8_t> bytes = MakeSyntheticXbe();
  const auto result = Parse(bytes);
  Check(static_cast<bool>(result), "valid synthetic retail XBE must parse");
  if (!result) {
    return;
  }
  const reburn::xbe::Image &image = *result.image;
  Check(
    image.flavor == reburn::xbe::ImageFlavor::Retail,
    "retail flavor must be decoded");
  Check(image.entryPoint == kEntryPoint, "retail entry point must be decoded");
  Check(
    image.kernelThunkAddress == kThunkAddress,
    "retail kernel thunk address must be decoded");
  Check(
    image.certificate.titleId == kSyntheticTitleId,
    "certificate title ID must be parsed");
  Check(
    image.certificate.titleName == u"Synthetic XBE",
    "certificate UTF-16 title must be parsed");
  Check(image.sections.size() == 2, "all section headers must be parsed");
  Check(
    image.FindSection(".text") != nullptr &&
      image.FindSection(".text")->IsExecutable(),
    "executable section flag and name must be available");
  Check(
    image.FindSection(".data") != nullptr &&
      image.FindSection(".data")->IsWritable(),
    "writable section flag and name must be available");
  Check(
    image.FileOffsetForVirtualAddress(kEntryPoint, 1) == 0x410U,
    "file-backed virtual address must resolve");
  Check(
    !image.FileOffsetForVirtualAddress(kDataAddress + 0x500U, 1).has_value(),
    "virtual zero-fill section tail must not resolve to file data");
  Check(
    image.tls.has_value() && image.tls->rawData.size == 8U &&
      image.tls->zeroFillSize == 0x10U,
    "TLS directory and template bounds must be parsed");
  Check(
    image.kernelImports.size() == 3 &&
      image.kernelImports[0].ordinal == 1U &&
      image.kernelImports[0].thunkAddress == kThunkAddress &&
      image.kernelImports[2].ordinal == 366U &&
      image.kernelImports[2].thunkAddress == kThunkAddress + 8U,
    "kernel thunk ordinals and absolute slot addresses must be parsed");
}

void TestValidDebugDecoding()
{
  const auto result = Parse(MakeSyntheticXbe(true));
  Check(static_cast<bool>(result), "valid synthetic debug XBE must parse");
  if (result) {
    Check(
      result.image->flavor == reburn::xbe::ImageFlavor::Debug &&
        result.image->entryPoint == kEntryPoint &&
        result.image->kernelThunkAddress == kThunkAddress,
      "debug keys must decode entry point and kernel thunk address");
  }
}

void TestProfileSeam()
{
  const auto result = Parse(MakeSyntheticXbe());
  Check(static_cast<bool>(result), "profile fixture must parse");
  if (!result) {
    return;
  }
  reburn::xbe::ImageProfile profile;
  profile.name = "synthetic-retail";
  profile.fileSize = result.image->fileSize;
  profile.sha256 = result.image->sha256;
  profile.titleId = kSyntheticTitleId;
  profile.flavor = reburn::xbe::ImageFlavor::Retail;
  profile.entryPoint = kEntryPoint;
  Check(
    reburn::xbe::VerifyProfile(*result.image, profile).matches,
    "matching caller-supplied profile must verify");

  profile.titleId = kSyntheticTitleId + 1U;
  const auto mismatch = reburn::xbe::VerifyProfile(*result.image, profile);
  Check(
    !mismatch.matches && mismatch.mismatches.size() == 1,
    "profile mismatch must fail with a field-specific reason");
}

void TestFileApi()
{
  const std::vector<std::uint8_t> bytes = MakeSyntheticXbe();
  const auto nonce = std::chrono::high_resolution_clock::now()
    .time_since_epoch().count();
  const std::filesystem::path path = std::filesystem::temp_directory_path() /
    ("reburn-synthetic-" + std::to_string(nonce) + ".xbe");
  {
    std::ofstream output(path, std::ios::binary);
    output.write(
      reinterpret_cast<const char *>(bytes.data()),
      static_cast<std::streamsize>(bytes.size()));
  }
  const auto result = reburn::xbe::ParseXbeFile(path);
  std::error_code removeError;
  std::filesystem::remove(path, removeError);
  Check(static_cast<bool>(result), "file API must parse a synthetic XBE");
  Check(!removeError, "synthetic XBE test file must be removable");
}

void TestMalformedImages()
{
  {
    std::vector<std::uint8_t> bytes(0x100, 0);
    const auto result = Parse(bytes);
    Check(
      !result && result.error.code == reburn::xbe::ErrorCode::Truncated,
      "truncated fixed header must be rejected");
  }
  {
    auto bytes = MakeSyntheticXbe();
    bytes[0] = 0;
    const auto result = Parse(bytes);
    Check(
      !result && result.error.code == reburn::xbe::ErrorCode::BadMagic,
      "bad XBE magic must be rejected");
  }
  {
    auto bytes = MakeSyntheticXbe();
    PutU32(bytes, 0x18C, 0xFFFFFFF0U);
    const auto result = Parse(bytes);
    Check(
      !result && result.error.code == reburn::xbe::ErrorCode::InvalidSection,
      "out-of-file section raw range must be rejected");
  }
  {
    auto bytes = MakeSyntheticXbe();
    for (std::size_t offset = 0x2D0; offset < 0x311; ++offset) {
      bytes[offset] = 'A';
    }
    const auto result = Parse(bytes);
    Check(
      !result && result.error.code == reburn::xbe::ErrorCode::InvalidSection,
      "unterminated section name must be rejected at its configured bound");
  }
  {
    auto bytes = MakeSyntheticXbe();
    PutU32(bytes, 0x128, 0U);
    const auto result = Parse(bytes);
    Check(
      !result && result.error.code == reburn::xbe::ErrorCode::InvalidEncoding,
      "entry point outside executable data must be rejected");
  }
  {
    auto bytes = MakeSyntheticXbe();
    PutU32(bytes, 0x500, 1U);
    const auto result = Parse(bytes);
    Check(
      !result && result.error.code == reburn::xbe::ErrorCode::InvalidEncoding,
      "kernel import without ordinal marker must be rejected");
  }
  {
    auto bytes = MakeSyntheticXbe();
    PutU32(bytes, 0x500, 0x8000016FU);
    const auto result = Parse(bytes);
    Check(
      !result && result.error.code == reburn::xbe::ErrorCode::InvalidEncoding,
      "known null Xbox kernel ordinal must be rejected");
  }
  {
    auto bytes = MakeSyntheticXbe();
    reburn::xbe::ParseOptions options;
    options.maxKernelImports = 2;
    const auto result = reburn::xbe::ParseXbe(
      reburn::xbe::ByteView(bytes.data(), bytes.size()), options);
    Check(
      !result && result.error.code == reburn::xbe::ErrorCode::InvalidEncoding,
      "kernel import table over configured count must be rejected");
  }
  {
    auto bytes = MakeSyntheticXbe();
    for (std::size_t offset = 0x500; offset < 0x600; offset += 4) {
      PutU32(bytes, offset, 0x80000001U);
    }
    const auto result = Parse(bytes);
    Check(
      !result && result.error.code == reburn::xbe::ErrorCode::InvalidEncoding,
      "kernel import table without a mapped sentinel must be rejected");
  }
  {
    auto bytes = MakeSyntheticXbe();
    PutU32(bytes, 0x2B0, kDataAddress + 0x30U);
    PutU32(bytes, 0x2B4, kDataAddress + 0x20U);
    const auto result = Parse(bytes);
    Check(
      !result && result.error.code == reburn::xbe::ErrorCode::InvalidTls,
      "reversed TLS template range must be rejected");
  }
}

} // namespace

int main()
{
  TestSha256();
  TestValidRetailImage();
  TestValidDebugDecoding();
  TestProfileSeam();
  TestFileApi();
  TestMalformedImages();

  if (failures != 0) {
    std::cerr << failures << " XBE parser test(s) failed.\n";
    return 1;
  }
  std::cout << "All synthetic XBE parser tests passed.\n";
  return 0;
}
