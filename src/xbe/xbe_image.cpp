#include "xbe_image.h"

#include <algorithm>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <limits>
#include <sstream>
#include <utility>

namespace reburn::xbe {
namespace {

constexpr std::uint32_t kXbeMagic = 0x48454258U;
constexpr std::uint32_t kStandardBaseAddress = 0x00010000U;
constexpr std::size_t kFixedHeaderSize = 0x178;
constexpr std::size_t kSectionHeaderSize = 0x38;
constexpr std::size_t kMinimumCertificateSize = 0xB0;
constexpr std::size_t kTlsDirectorySize = 0x18;

constexpr std::uint32_t kRetailEntryPointKey = 0xA8FC57ABU;
constexpr std::uint32_t kDebugEntryPointKey = 0x94859D4BU;
constexpr std::uint32_t kRetailKernelThunkKey = 0x5B6D40B6U;
constexpr std::uint32_t kDebugKernelThunkKey = 0xEFB1F152U;
constexpr std::uint32_t kMaximumKernelOrdinal = 378U;
constexpr std::uint32_t kFirstNullKernelOrdinal = 367U;
constexpr std::uint32_t kLastNullKernelOrdinal = 373U;

bool RangeContains(
  std::uint64_t start,
  std::uint64_t size,
  std::uint64_t value,
  std::uint64_t length
) noexcept
{
  const std::uint64_t end = start + size;
  if (end < start || value < start || value > end) {
    return false;
  }
  if (length == 0) {
    return true;
  }
  const std::uint64_t valueEnd = value + length;
  return valueEnd >= value && valueEnd <= end;
}

bool RangesOverlap(
  std::uint64_t firstStart,
  std::uint64_t firstSize,
  std::uint64_t secondStart,
  std::uint64_t secondSize
) noexcept
{
  if (firstSize == 0 || secondSize == 0) {
    return false;
  }
  const std::uint64_t firstEnd = firstStart + firstSize;
  const std::uint64_t secondEnd = secondStart + secondSize;
  return firstStart < secondEnd && secondStart < firstEnd;
}

class Reader {
public:
  explicit Reader(ByteView bytes) noexcept : bytes_(bytes) {}

  bool CanRead(std::size_t offset, std::size_t length) const noexcept
  {
    return offset <= bytes_.size && length <= bytes_.size - offset;
  }

  bool ReadU16(std::size_t offset, std::uint16_t &value) const noexcept
  {
    if (!CanRead(offset, 2)) {
      return false;
    }
    value = static_cast<std::uint16_t>(bytes_.data[offset]) |
      static_cast<std::uint16_t>(
        static_cast<std::uint16_t>(bytes_.data[offset + 1]) << 8U);
    return true;
  }

  bool ReadU32(std::size_t offset, std::uint32_t &value) const noexcept
  {
    if (!CanRead(offset, 4)) {
      return false;
    }
    value = static_cast<std::uint32_t>(bytes_.data[offset]) |
      (static_cast<std::uint32_t>(bytes_.data[offset + 1]) << 8U) |
      (static_cast<std::uint32_t>(bytes_.data[offset + 2]) << 16U) |
      (static_cast<std::uint32_t>(bytes_.data[offset + 3]) << 24U);
    return true;
  }

  bool Copy(std::size_t offset, void *destination, std::size_t length) const noexcept
  {
    if (!CanRead(offset, length)) {
      return false;
    }
    if (length != 0) {
      std::memcpy(destination, bytes_.data + offset, length);
    }
    return true;
  }

  std::uint8_t Byte(std::size_t offset) const noexcept
  {
    return bytes_.data[offset];
  }

private:
  ByteView bytes_;
};

ParseResult Failure(
  ErrorCode code,
  std::size_t fileOffset,
  std::string message
)
{
  ParseResult result;
  result.error.code = code;
  result.error.fileOffset = fileOffset;
  result.error.message = std::move(message);
  return result;
}

std::string Hex32(std::uint32_t value)
{
  std::ostringstream output;
  output << "0x" << std::hex << std::uppercase << std::setfill('0')
         << std::setw(8) << value;
  return output.str();
}

bool HeaderVirtualAddressToOffset(
  const Header &header,
  std::uint32_t address,
  std::uint64_t length,
  std::size_t fileSize,
  std::size_t &offset
) noexcept
{
  if (address < header.baseAddress) {
    return false;
  }
  const std::uint64_t delta =
    static_cast<std::uint64_t>(address) - header.baseAddress;
  if (!RangeContains(0, header.sizeOfHeaders, delta, length) ||
      !RangeContains(0, fileSize, delta, length) ||
      delta > std::numeric_limits<std::size_t>::max()) {
    return false;
  }
  offset = static_cast<std::size_t>(delta);
  return true;
}

bool ReadU32AtVirtualAddress(
  const Image &image,
  const Reader &reader,
  std::uint32_t address,
  std::uint32_t relativeOffset,
  std::uint32_t &value
) noexcept
{
  const std::uint64_t target =
    static_cast<std::uint64_t>(address) + relativeOffset;
  if (target > std::numeric_limits<std::uint32_t>::max()) {
    return false;
  }
  const auto fileOffset = image.FileOffsetForVirtualAddress(
    static_cast<std::uint32_t>(target), 4);
  return fileOffset.has_value() &&
    *fileOffset <= std::numeric_limits<std::size_t>::max() &&
    reader.ReadU32(static_cast<std::size_t>(*fileOffset), value);
}

bool ReadU16AtVirtualAddress(
  const Image &image,
  const Reader &reader,
  std::uint32_t address,
  std::uint32_t relativeOffset,
  std::uint16_t &value
) noexcept
{
  const std::uint64_t target =
    static_cast<std::uint64_t>(address) + relativeOffset;
  if (target > std::numeric_limits<std::uint32_t>::max()) {
    return false;
  }
  const auto fileOffset = image.FileOffsetForVirtualAddress(
    static_cast<std::uint32_t>(target), 2);
  return fileOffset.has_value() &&
    *fileOffset <= std::numeric_limits<std::size_t>::max() &&
    reader.ReadU16(static_cast<std::size_t>(*fileOffset), value);
}

std::uint32_t RotateRight(std::uint32_t value, unsigned int count) noexcept
{
  return (value >> count) | (value << (32U - count));
}

class Sha256Context {
public:
  Sha256Context() noexcept
    : state_{
        0x6A09E667U, 0xBB67AE85U, 0x3C6EF372U, 0xA54FF53AU,
        0x510E527FU, 0x9B05688CU, 0x1F83D9ABU, 0x5BE0CD19U}
  {
  }

  void Update(const std::uint8_t *data, std::size_t size) noexcept
  {
    for (std::size_t index = 0; index < size; ++index) {
      buffer_[bufferSize_++] = data[index];
      if (bufferSize_ == buffer_.size()) {
        Transform(buffer_.data());
        totalBytes_ += buffer_.size();
        bufferSize_ = 0;
      }
    }
  }

  Sha256Digest Finish() noexcept
  {
    const std::uint64_t bitLength =
      (totalBytes_ + static_cast<std::uint64_t>(bufferSize_)) * 8ULL;

    buffer_[bufferSize_++] = 0x80U;
    if (bufferSize_ > 56) {
      while (bufferSize_ < buffer_.size()) {
        buffer_[bufferSize_++] = 0;
      }
      Transform(buffer_.data());
      bufferSize_ = 0;
    }
    while (bufferSize_ < 56) {
      buffer_[bufferSize_++] = 0;
    }
    for (unsigned int index = 0; index < 8; ++index) {
      buffer_[63U - index] = static_cast<std::uint8_t>(
        bitLength >> (index * 8U));
    }
    Transform(buffer_.data());

    Sha256Digest digest = {};
    for (std::size_t index = 0; index < state_.size(); ++index) {
      digest[index * 4] = static_cast<std::uint8_t>(state_[index] >> 24U);
      digest[index * 4 + 1] = static_cast<std::uint8_t>(state_[index] >> 16U);
      digest[index * 4 + 2] = static_cast<std::uint8_t>(state_[index] >> 8U);
      digest[index * 4 + 3] = static_cast<std::uint8_t>(state_[index]);
    }
    return digest;
  }

private:
  void Transform(const std::uint8_t *block) noexcept
  {
    static constexpr std::array<std::uint32_t, 64> constants = {
      0x428A2F98U, 0x71374491U, 0xB5C0FBCFU, 0xE9B5DBA5U,
      0x3956C25BU, 0x59F111F1U, 0x923F82A4U, 0xAB1C5ED5U,
      0xD807AA98U, 0x12835B01U, 0x243185BEU, 0x550C7DC3U,
      0x72BE5D74U, 0x80DEB1FEU, 0x9BDC06A7U, 0xC19BF174U,
      0xE49B69C1U, 0xEFBE4786U, 0x0FC19DC6U, 0x240CA1CCU,
      0x2DE92C6FU, 0x4A7484AAU, 0x5CB0A9DCU, 0x76F988DAU,
      0x983E5152U, 0xA831C66DU, 0xB00327C8U, 0xBF597FC7U,
      0xC6E00BF3U, 0xD5A79147U, 0x06CA6351U, 0x14292967U,
      0x27B70A85U, 0x2E1B2138U, 0x4D2C6DFCU, 0x53380D13U,
      0x650A7354U, 0x766A0ABBU, 0x81C2C92EU, 0x92722C85U,
      0xA2BFE8A1U, 0xA81A664BU, 0xC24B8B70U, 0xC76C51A3U,
      0xD192E819U, 0xD6990624U, 0xF40E3585U, 0x106AA070U,
      0x19A4C116U, 0x1E376C08U, 0x2748774CU, 0x34B0BCB5U,
      0x391C0CB3U, 0x4ED8AA4AU, 0x5B9CCA4FU, 0x682E6FF3U,
      0x748F82EEU, 0x78A5636FU, 0x84C87814U, 0x8CC70208U,
      0x90BEFFFAU, 0xA4506CEBU, 0xBEF9A3F7U, 0xC67178F2U,
    };

    std::array<std::uint32_t, 64> words = {};
    for (std::size_t index = 0; index < 16; ++index) {
      const std::size_t offset = index * 4;
      words[index] = (static_cast<std::uint32_t>(block[offset]) << 24U) |
        (static_cast<std::uint32_t>(block[offset + 1]) << 16U) |
        (static_cast<std::uint32_t>(block[offset + 2]) << 8U) |
        static_cast<std::uint32_t>(block[offset + 3]);
    }
    for (std::size_t index = 16; index < words.size(); ++index) {
      const std::uint32_t s0 = RotateRight(words[index - 15], 7) ^
        RotateRight(words[index - 15], 18) ^ (words[index - 15] >> 3U);
      const std::uint32_t s1 = RotateRight(words[index - 2], 17) ^
        RotateRight(words[index - 2], 19) ^ (words[index - 2] >> 10U);
      words[index] = words[index - 16] + s0 + words[index - 7] + s1;
    }

    std::uint32_t a = state_[0];
    std::uint32_t b = state_[1];
    std::uint32_t c = state_[2];
    std::uint32_t d = state_[3];
    std::uint32_t e = state_[4];
    std::uint32_t f = state_[5];
    std::uint32_t g = state_[6];
    std::uint32_t h = state_[7];

    for (std::size_t index = 0; index < words.size(); ++index) {
      const std::uint32_t sum1 = RotateRight(e, 6) ^ RotateRight(e, 11) ^
        RotateRight(e, 25);
      const std::uint32_t choose = (e & f) ^ ((~e) & g);
      const std::uint32_t temporary1 =
        h + sum1 + choose + constants[index] + words[index];
      const std::uint32_t sum0 = RotateRight(a, 2) ^ RotateRight(a, 13) ^
        RotateRight(a, 22);
      const std::uint32_t majority = (a & b) ^ (a & c) ^ (b & c);
      const std::uint32_t temporary2 = sum0 + majority;

      h = g;
      g = f;
      f = e;
      e = d + temporary1;
      d = c;
      c = b;
      b = a;
      a = temporary1 + temporary2;
    }

    state_[0] += a;
    state_[1] += b;
    state_[2] += c;
    state_[3] += d;
    state_[4] += e;
    state_[5] += f;
    state_[6] += g;
    state_[7] += h;
  }

  std::array<std::uint32_t, 8> state_;
  std::array<std::uint8_t, 64> buffer_ = {};
  std::size_t bufferSize_ = 0;
  std::uint64_t totalBytes_ = 0;
};

} // namespace

bool AddressRange::Contains(
  std::uint32_t value,
  std::uint32_t length
) const noexcept
{
  return RangeContains(address, size, value, length);
}

bool FileRange::Contains(
  std::uint32_t value,
  std::uint32_t length
) const noexcept
{
  return RangeContains(offset, size, value, length);
}

bool Section::IsWritable() const noexcept
{
  return (flags & kWritableFlag) != 0;
}

bool Section::IsPreloaded() const noexcept
{
  return (flags & kPreloadFlag) != 0;
}

bool Section::IsExecutable() const noexcept
{
  return (flags & kExecutableFlag) != 0;
}

const Section *Image::FindSection(std::string_view wantedName) const noexcept
{
  const auto found = std::find_if(
    sections.begin(), sections.end(),
    [wantedName](const Section &section) { return section.name == wantedName; });
  return found == sections.end() ? nullptr : &*found;
}

const Section *Image::SectionContainingVirtualAddress(
  std::uint32_t address,
  std::uint32_t length
) const noexcept
{
  const auto found = std::find_if(
    sections.begin(), sections.end(),
    [address, length](const Section &section) {
      return section.virtualRange.Contains(address, length);
    });
  return found == sections.end() ? nullptr : &*found;
}

std::optional<std::uint64_t> Image::FileOffsetForVirtualAddress(
  std::uint32_t address,
  std::uint32_t length
) const noexcept
{
  if (address >= header.baseAddress) {
    const std::uint64_t delta =
      static_cast<std::uint64_t>(address) - header.baseAddress;
    if (RangeContains(0, header.sizeOfHeaders, delta, length) &&
        RangeContains(0, fileSize, delta, length)) {
      return delta;
    }
  }

  for (const Section &section : sections) {
    if (!section.virtualRange.Contains(address, length)) {
      continue;
    }
    const std::uint64_t delta =
      static_cast<std::uint64_t>(address) - section.virtualRange.address;
    if (!RangeContains(0, section.rawRange.size, delta, length)) {
      return std::nullopt;
    }
    const std::uint64_t fileOffset = section.rawRange.offset + delta;
    if (!RangeContains(0, fileSize, fileOffset, length)) {
      return std::nullopt;
    }
    return fileOffset;
  }
  return std::nullopt;
}

ParseResult ParseXbe(ByteView bytes, const ParseOptions &options)
{
  if (bytes.data == nullptr && bytes.size != 0) {
    return Failure(
      ErrorCode::InvalidInput, 0, "XBE input has a null data pointer.");
  }
  if (bytes.size > options.maxFileSize) {
    return Failure(
      ErrorCode::FileTooLarge, 0, "XBE exceeds the configured file-size limit.");
  }
  if (bytes.size < kFixedHeaderSize) {
    return Failure(
      ErrorCode::Truncated, bytes.size, "XBE is shorter than its fixed header.");
  }
  if (options.maxSections == 0 || options.maxKernelImports == 0 ||
      options.maxSectionNameLength == 0 ||
      options.maxCertificateSize < kMinimumCertificateSize) {
    return Failure(
      ErrorCode::InvalidInput, 0, "XBE parse limits are internally invalid.");
  }

  const Reader reader(bytes);
  Image image;
  image.fileSize = bytes.size;
  image.sha256 = ComputeSha256(bytes);

  Header &header = image.header;
  if (!reader.ReadU32(0x000, header.magic) ||
      !reader.Copy(
        0x004, header.digitalSignature.data(), header.digitalSignature.size()) ||
      !reader.ReadU32(0x104, header.baseAddress) ||
      !reader.ReadU32(0x108, header.sizeOfHeaders) ||
      !reader.ReadU32(0x10C, header.sizeOfImage) ||
      !reader.ReadU32(0x110, header.sizeOfImageHeader) ||
      !reader.ReadU32(0x114, header.timeDateStamp) ||
      !reader.ReadU32(0x118, header.certificateAddress) ||
      !reader.ReadU32(0x11C, header.numberOfSections) ||
      !reader.ReadU32(0x120, header.sectionHeadersAddress) ||
      !reader.ReadU32(0x124, header.initFlags) ||
      !reader.ReadU32(0x128, header.encodedEntryPoint) ||
      !reader.ReadU32(0x12C, header.tlsAddress) ||
      !reader.ReadU32(0x130, header.peStackCommit) ||
      !reader.ReadU32(0x134, header.peHeapReserve) ||
      !reader.ReadU32(0x138, header.peHeapCommit) ||
      !reader.ReadU32(0x13C, header.peBaseAddress) ||
      !reader.ReadU32(0x140, header.peSizeOfImage) ||
      !reader.ReadU32(0x144, header.peChecksum) ||
      !reader.ReadU32(0x148, header.peTimeDateStamp) ||
      !reader.ReadU32(0x14C, header.debugPathnameAddress) ||
      !reader.ReadU32(0x150, header.debugFilenameAddress) ||
      !reader.ReadU32(0x154, header.debugUnicodeFilenameAddress) ||
      !reader.ReadU32(0x158, header.encodedKernelThunkAddress) ||
      !reader.ReadU32(0x15C, header.nonKernelImportDirectoryAddress) ||
      !reader.ReadU32(0x160, header.numberOfLibraryVersions) ||
      !reader.ReadU32(0x164, header.libraryVersionsAddress) ||
      !reader.ReadU32(0x168, header.kernelLibraryVersionAddress) ||
      !reader.ReadU32(0x16C, header.xapiLibraryVersionAddress) ||
      !reader.ReadU32(0x170, header.logoBitmapAddress) ||
      !reader.ReadU32(0x174, header.logoBitmapSize)) {
    return Failure(
      ErrorCode::Truncated, bytes.size, "XBE fixed header could not be read.");
  }

  if (header.magic != kXbeMagic) {
    return Failure(ErrorCode::BadMagic, 0, "File does not begin with XBEH.");
  }
  if (options.requireStandardBaseAddress &&
      header.baseAddress != kStandardBaseAddress) {
    return Failure(
      ErrorCode::InvalidHeader,
      0x104,
      "XBE base address is not the standard 0x00010000.");
  }
  if (header.sizeOfHeaders < kFixedHeaderSize ||
      header.sizeOfHeaders > bytes.size) {
    return Failure(
      ErrorCode::InvalidHeader,
      0x108,
      "XBE header size is outside the file bounds.");
  }
  if (header.sizeOfImageHeader < kFixedHeaderSize ||
      header.sizeOfImageHeader > header.sizeOfHeaders) {
    return Failure(
      ErrorCode::InvalidHeader,
      0x110,
      "XBE image-header size is inconsistent with the header size.");
  }
  const std::uint64_t imageEnd =
    static_cast<std::uint64_t>(header.baseAddress) + header.sizeOfImage;
  if (header.sizeOfImage < header.sizeOfHeaders ||
      imageEnd > (1ULL << 32U)) {
    return Failure(
      ErrorCode::InvalidHeader, 0x10C, "XBE virtual image range overflows.");
  }
  if (header.numberOfSections == 0 ||
      header.numberOfSections > options.maxSections) {
    return Failure(
      ErrorCode::InvalidHeader,
      0x11C,
      "XBE section count is zero or exceeds the configured limit.");
  }

  const std::uint64_t sectionTableSize =
    static_cast<std::uint64_t>(header.numberOfSections) * kSectionHeaderSize;
  std::size_t sectionTableOffset = 0;
  if (!HeaderVirtualAddressToOffset(
        header,
        header.sectionHeadersAddress,
        sectionTableSize,
        bytes.size,
        sectionTableOffset)) {
    return Failure(
      ErrorCode::InvalidAddress,
      0x120,
      "XBE section-header table is not fully inside the image headers.");
  }

  image.sections.reserve(header.numberOfSections);
  for (std::uint32_t index = 0; index < header.numberOfSections; ++index) {
    const std::size_t offset = sectionTableOffset +
      static_cast<std::size_t>(index) * kSectionHeaderSize;
    Section section;
    if (!reader.ReadU32(offset + 0x00, section.flags) ||
        !reader.ReadU32(offset + 0x04, section.virtualRange.address) ||
        !reader.ReadU32(offset + 0x08, section.virtualRange.size) ||
        !reader.ReadU32(offset + 0x0C, section.rawRange.offset) ||
        !reader.ReadU32(offset + 0x10, section.rawRange.size) ||
        !reader.ReadU32(offset + 0x14, section.nameAddress) ||
        !reader.ReadU32(offset + 0x18, section.referenceCount) ||
        !reader.ReadU32(
          offset + 0x1C, section.headSharedReferenceCountAddress) ||
        !reader.ReadU32(
          offset + 0x20, section.tailSharedReferenceCountAddress) ||
        !reader.Copy(offset + 0x24, section.digest.data(), section.digest.size())) {
      return Failure(
        ErrorCode::Truncated, offset, "XBE section header is truncated.");
    }

    if (section.virtualRange.size == 0) {
      return Failure(
        ErrorCode::InvalidSection,
        offset + 0x08,
        "XBE section has an empty virtual range.");
    }
    const std::uint64_t sectionVirtualEnd =
      static_cast<std::uint64_t>(section.virtualRange.address) +
      section.virtualRange.size;
    if (section.virtualRange.address < header.baseAddress ||
        sectionVirtualEnd > imageEnd || sectionVirtualEnd > (1ULL << 32U) ||
        RangesOverlap(
          section.virtualRange.address,
          section.virtualRange.size,
          header.baseAddress,
          header.sizeOfHeaders)) {
      return Failure(
        ErrorCode::InvalidSection,
        offset + 0x04,
        "XBE section virtual range is outside the image or overlaps headers.");
    }
    if (section.rawRange.size > section.virtualRange.size ||
        !RangeContains(
          0, bytes.size, section.rawRange.offset, section.rawRange.size) ||
        (section.rawRange.size != 0 &&
         section.rawRange.offset < header.sizeOfHeaders)) {
      return Failure(
        ErrorCode::InvalidSection,
        offset + 0x0C,
        "XBE section raw range is inconsistent or outside the file.");
    }

    for (const Section &prior : image.sections) {
      if (RangesOverlap(
            prior.virtualRange.address,
            prior.virtualRange.size,
            section.virtualRange.address,
            section.virtualRange.size) ||
          RangesOverlap(
            prior.rawRange.offset,
            prior.rawRange.size,
            section.rawRange.offset,
            section.rawRange.size)) {
        return Failure(
          ErrorCode::InvalidSection,
          offset,
          "XBE sections have overlapping virtual or raw ranges.");
      }
    }
    image.sections.push_back(std::move(section));
  }

  for (Section &section : image.sections) {
    section.name.clear();
    bool terminated = false;
    std::optional<std::uint64_t> previousOffset;
    for (std::uint32_t index = 0; index <= options.maxSectionNameLength; ++index) {
      const std::uint64_t address =
        static_cast<std::uint64_t>(section.nameAddress) + index;
      if (address > std::numeric_limits<std::uint32_t>::max()) {
        break;
      }
      const auto fileOffset = image.FileOffsetForVirtualAddress(
        static_cast<std::uint32_t>(address), 1);
      if (!fileOffset.has_value() ||
          *fileOffset > std::numeric_limits<std::size_t>::max() ||
          (previousOffset.has_value() && *fileOffset != *previousOffset + 1)) {
        break;
      }
      previousOffset = fileOffset;
      const std::uint8_t byte = reader.Byte(static_cast<std::size_t>(*fileOffset));
      if (byte == 0) {
        terminated = true;
        break;
      }
      if (index == options.maxSectionNameLength || byte < 0x20U ||
          byte > 0x7EU) {
        break;
      }
      section.name.push_back(static_cast<char>(byte));
    }
    if (!terminated || section.name.empty()) {
      return Failure(
        ErrorCode::InvalidSection,
        sectionTableOffset,
        "XBE section name is empty, non-ASCII, unterminated, or unmapped.");
    }
  }

  if ((header.encodedKernelThunkAddress & 0x80000000U) != 0) {
    image.flavor = ImageFlavor::Debug;
    image.entryPoint = header.encodedEntryPoint ^ kDebugEntryPointKey;
    image.kernelThunkAddress =
      header.encodedKernelThunkAddress ^ kDebugKernelThunkKey;
  } else {
    image.flavor = ImageFlavor::Retail;
    image.entryPoint = header.encodedEntryPoint ^ kRetailEntryPointKey;
    image.kernelThunkAddress =
      header.encodedKernelThunkAddress ^ kRetailKernelThunkKey;
  }

  const Section *entrySection =
    image.SectionContainingVirtualAddress(image.entryPoint, 1);
  if (entrySection == nullptr || !entrySection->IsExecutable() ||
      !image.FileOffsetForVirtualAddress(image.entryPoint, 1).has_value()) {
    return Failure(
      ErrorCode::InvalidEncoding,
      0x128,
      "Decoded XBE entry point is not backed by an executable section.");
  }
  const auto kernelThunkFileOffset =
    image.FileOffsetForVirtualAddress(image.kernelThunkAddress, 4);
  if (!kernelThunkFileOffset.has_value()) {
    return Failure(
      ErrorCode::InvalidEncoding,
      0x158,
      "Decoded XBE kernel thunk address is not backed by file data.");
  }

  bool foundKernelImportSentinel = false;
  image.kernelImports.reserve(std::min<std::uint32_t>(
    options.maxKernelImports, 256U));
  for (std::uint32_t index = 0; index <= options.maxKernelImports; ++index) {
    const std::uint64_t thunkAddress =
      static_cast<std::uint64_t>(image.kernelThunkAddress) +
      static_cast<std::uint64_t>(index) * 4ULL;
    if (thunkAddress > std::numeric_limits<std::uint32_t>::max()) {
      return Failure(
        ErrorCode::InvalidEncoding,
        0x158,
        "XBE kernel import table address overflows the 32-bit image.");
    }
    const auto fileOffset = image.FileOffsetForVirtualAddress(
      static_cast<std::uint32_t>(thunkAddress), 4);
    const std::uint64_t expectedFileOffset =
      *kernelThunkFileOffset + static_cast<std::uint64_t>(index) * 4ULL;
    if (!fileOffset.has_value() || *fileOffset != expectedFileOffset ||
        *fileOffset > std::numeric_limits<std::size_t>::max()) {
      return Failure(
        ErrorCode::InvalidEncoding,
        0x158,
        "XBE kernel import table is unterminated before its mapped range ends.");
    }
    std::uint32_t encodedOrdinal = 0;
    if (!reader.ReadU32(static_cast<std::size_t>(*fileOffset), encodedOrdinal)) {
      return Failure(
        ErrorCode::InvalidEncoding,
        static_cast<std::size_t>(*fileOffset),
        "XBE kernel import entry is truncated.");
    }
    if (encodedOrdinal == 0) {
      foundKernelImportSentinel = true;
      break;
    }
    if (index == options.maxKernelImports) {
      return Failure(
        ErrorCode::InvalidEncoding,
        static_cast<std::size_t>(*fileOffset),
        "XBE kernel import count exceeds the configured limit.");
    }
    if ((encodedOrdinal & 0x80000000U) == 0) {
      return Failure(
        ErrorCode::InvalidEncoding,
        static_cast<std::size_t>(*fileOffset),
        "XBE kernel import entry does not contain an ordinal marker.");
    }
    const std::uint32_t ordinal = encodedOrdinal & 0x7FFFFFFFU;
    if (ordinal == 0 || ordinal > kMaximumKernelOrdinal ||
        (ordinal >= kFirstNullKernelOrdinal &&
         ordinal <= kLastNullKernelOrdinal)) {
      return Failure(
        ErrorCode::InvalidEncoding,
        static_cast<std::size_t>(*fileOffset),
        "XBE kernel import ordinal is not an exported Xbox kernel slot.");
    }
    image.kernelImports.push_back(KernelImport{
      static_cast<std::uint32_t>(thunkAddress), ordinal});
  }
  if (!foundKernelImportSentinel) {
    return Failure(
      ErrorCode::InvalidEncoding,
      0x158,
      "XBE kernel import table has no zero sentinel.");
  }

  std::uint32_t certificateSize = 0;
  if (!ReadU32AtVirtualAddress(
        image, reader, header.certificateAddress, 0, certificateSize)) {
    return Failure(
      ErrorCode::InvalidCertificate,
      0x118,
      "XBE certificate address is not mapped.");
  }
  if (certificateSize < kMinimumCertificateSize ||
      certificateSize > options.maxCertificateSize ||
      !image.FileOffsetForVirtualAddress(
        header.certificateAddress, certificateSize).has_value()) {
    return Failure(
      ErrorCode::InvalidCertificate,
      0x118,
      "XBE certificate size is invalid or not fully file-backed.");
  }

  Certificate &certificate = image.certificate;
  certificate.size = certificateSize;
  if (!ReadU32AtVirtualAddress(
        image, reader, header.certificateAddress, 0x04,
        certificate.timeDateStamp) ||
      !ReadU32AtVirtualAddress(
        image, reader, header.certificateAddress, 0x08,
        certificate.titleId) ||
      !ReadU32AtVirtualAddress(
        image, reader, header.certificateAddress, 0x9C,
        certificate.allowedMedia) ||
      !ReadU32AtVirtualAddress(
        image, reader, header.certificateAddress, 0xA0,
        certificate.gameRegion) ||
      !ReadU32AtVirtualAddress(
        image, reader, header.certificateAddress, 0xA4,
        certificate.gameRatings) ||
      !ReadU32AtVirtualAddress(
        image, reader, header.certificateAddress, 0xA8,
        certificate.discNumber) ||
      !ReadU32AtVirtualAddress(
        image, reader, header.certificateAddress, 0xAC,
        certificate.version)) {
    return Failure(
      ErrorCode::InvalidCertificate,
      0x118,
      "XBE certificate fields are truncated.");
  }
  certificate.titleName.clear();
  for (std::uint32_t index = 0; index < 40; ++index) {
    std::uint16_t character = 0;
    if (!ReadU16AtVirtualAddress(
          image,
          reader,
          header.certificateAddress,
          0x0C + index * 2,
          character)) {
      return Failure(
        ErrorCode::InvalidCertificate,
        0x118,
        "XBE certificate title is truncated.");
    }
    if (character == 0) {
      break;
    }
    certificate.titleName.push_back(static_cast<char16_t>(character));
  }
  for (std::uint32_t index = 0; index < 16; ++index) {
    if (!ReadU32AtVirtualAddress(
          image,
          reader,
          header.certificateAddress,
          0x5C + index * 4,
          certificate.alternateTitleIds[index])) {
      return Failure(
        ErrorCode::InvalidCertificate,
        0x118,
        "XBE certificate alternate title IDs are truncated.");
    }
  }

  if (header.tlsAddress != 0) {
    if (!image.FileOffsetForVirtualAddress(
          header.tlsAddress,
          static_cast<std::uint32_t>(kTlsDirectorySize)).has_value()) {
      return Failure(
        ErrorCode::InvalidTls, 0x12C, "XBE TLS directory is not mapped.");
    }
    std::uint32_t rawStart = 0;
    std::uint32_t rawEnd = 0;
    TlsDirectory tls;
    if (!ReadU32AtVirtualAddress(
          image, reader, header.tlsAddress, 0x00, rawStart) ||
        !ReadU32AtVirtualAddress(
          image, reader, header.tlsAddress, 0x04, rawEnd) ||
        !ReadU32AtVirtualAddress(
          image, reader, header.tlsAddress, 0x08, tls.indexAddress) ||
        !ReadU32AtVirtualAddress(
          image, reader, header.tlsAddress, 0x0C,
          tls.callbackArrayAddress) ||
        !ReadU32AtVirtualAddress(
          image, reader, header.tlsAddress, 0x10, tls.zeroFillSize) ||
        !ReadU32AtVirtualAddress(
          image, reader, header.tlsAddress, 0x14, tls.characteristics)) {
      return Failure(
        ErrorCode::InvalidTls, 0x12C, "XBE TLS directory is truncated.");
    }
    if (rawEnd < rawStart) {
      return Failure(
        ErrorCode::InvalidTls, 0x12C, "XBE TLS raw-data range is reversed.");
    }
    tls.rawData.address = rawStart;
    tls.rawData.size = rawEnd - rawStart;
    if (tls.rawData.size != 0 &&
        !image.FileOffsetForVirtualAddress(
          tls.rawData.address, tls.rawData.size).has_value()) {
      return Failure(
        ErrorCode::InvalidTls,
        0x12C,
        "XBE TLS template is not fully backed by file data.");
    }
    if (tls.indexAddress != 0) {
      const Section *indexSection =
        image.SectionContainingVirtualAddress(tls.indexAddress, 4);
      if (indexSection == nullptr || !indexSection->IsWritable()) {
        return Failure(
          ErrorCode::InvalidTls,
          0x12C,
          "XBE TLS index is not inside a writable virtual section.");
      }
    }
    image.tls = tls;
  }

  ParseResult result;
  result.image = std::move(image);
  return result;
}

ParseResult ParseXbeFile(
  const std::filesystem::path &path,
  const ParseOptions &options
)
{
  std::ifstream input(path, std::ios::binary | std::ios::ate);
  if (!input) {
    return Failure(
      ErrorCode::FileOpenFailed, 0, "Could not open the XBE file.");
  }
  const std::streamoff end = input.tellg();
  if (end < 0) {
    return Failure(
      ErrorCode::FileReadFailed, 0, "Could not determine the XBE file size.");
  }
  const std::uint64_t fileSize = static_cast<std::uint64_t>(end);
  if (fileSize > options.maxFileSize ||
      fileSize > std::numeric_limits<std::size_t>::max() ||
      fileSize > static_cast<std::uint64_t>(
        std::numeric_limits<std::streamsize>::max())) {
    return Failure(
      ErrorCode::FileTooLarge, 0, "XBE exceeds the configured file-size limit.");
  }

  std::vector<std::uint8_t> bytes(static_cast<std::size_t>(fileSize));
  input.seekg(0, std::ios::beg);
  if (!bytes.empty()) {
    input.read(
      reinterpret_cast<char *>(bytes.data()),
      static_cast<std::streamsize>(bytes.size()));
    if (!input || input.gcount() != static_cast<std::streamsize>(bytes.size())) {
      return Failure(
        ErrorCode::FileReadFailed, 0, "Could not read the complete XBE file.");
    }
  }
  return ParseXbe(ByteView(bytes.data(), bytes.size()), options);
}

Sha256Digest ComputeSha256(ByteView bytes) noexcept
{
  Sha256Context context;
  if (bytes.data != nullptr) {
    context.Update(bytes.data, bytes.size);
  } else if (bytes.size != 0) {
    return {};
  }
  return context.Finish();
}

std::string Sha256ToHex(const Sha256Digest &digest)
{
  std::ostringstream output;
  output << std::hex << std::nouppercase << std::setfill('0');
  for (const std::uint8_t byte : digest) {
    output << std::setw(2) << static_cast<unsigned int>(byte);
  }
  return output.str();
}

bool ParseSha256Hex(std::string_view text, Sha256Digest &digest) noexcept
{
  if (text.size() != digest.size() * 2) {
    return false;
  }
  auto nibble = [](char character, std::uint8_t &value) noexcept {
    if (character >= '0' && character <= '9') {
      value = static_cast<std::uint8_t>(character - '0');
      return true;
    }
    if (character >= 'a' && character <= 'f') {
      value = static_cast<std::uint8_t>(character - 'a' + 10);
      return true;
    }
    if (character >= 'A' && character <= 'F') {
      value = static_cast<std::uint8_t>(character - 'A' + 10);
      return true;
    }
    return false;
  };

  Sha256Digest parsed = {};
  for (std::size_t index = 0; index < parsed.size(); ++index) {
    std::uint8_t high = 0;
    std::uint8_t low = 0;
    if (!nibble(text[index * 2], high) ||
        !nibble(text[index * 2 + 1], low)) {
      return false;
    }
    parsed[index] = static_cast<std::uint8_t>((high << 4U) | low);
  }
  digest = parsed;
  return true;
}

ProfileVerification VerifyProfile(
  const Image &image,
  const ImageProfile &profile
)
{
  ProfileVerification result;
  if (profile.fileSize.has_value() && image.fileSize != *profile.fileSize) {
    result.mismatches.push_back("file size differs");
  }
  if (profile.sha256.has_value() && image.sha256 != *profile.sha256) {
    result.mismatches.push_back(
      "SHA-256 differs (actual " + Sha256ToHex(image.sha256) + ")");
  }
  if (profile.titleId.has_value() &&
      image.certificate.titleId != *profile.titleId) {
    result.mismatches.push_back(
      "title ID differs (actual " + Hex32(image.certificate.titleId) + ")");
  }
  if (profile.flavor.has_value() && image.flavor != *profile.flavor) {
    result.mismatches.push_back("retail/debug flavor differs");
  }
  if (profile.entryPoint.has_value() &&
      image.entryPoint != *profile.entryPoint) {
    result.mismatches.push_back(
      "entry point differs (actual " + Hex32(image.entryPoint) + ")");
  }
  result.matches = result.mismatches.empty();
  return result;
}

} // namespace reburn::xbe
