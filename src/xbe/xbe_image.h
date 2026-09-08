#ifndef REBURN_XBE_IMAGE_H
#define REBURN_XBE_IMAGE_H

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace reburn::xbe {

// A non-owning input view. ParseXbe copies all metadata it retains, so the
// source bytes may be released as soon as parsing returns.
struct ByteView {
  const std::uint8_t *data = nullptr;
  std::size_t size = 0;

  constexpr ByteView() noexcept = default;
  constexpr ByteView(const std::uint8_t *bytes, std::size_t byteCount) noexcept
    : data(bytes), size(byteCount)
  {
  }
};

using Sha256Digest = std::array<std::uint8_t, 32>;

enum class ImageFlavor {
  Retail,
  Debug,
};

enum class ErrorCode {
  None,
  InvalidInput,
  FileOpenFailed,
  FileReadFailed,
  FileTooLarge,
  Truncated,
  BadMagic,
  InvalidHeader,
  InvalidAddress,
  InvalidSection,
  InvalidCertificate,
  InvalidTls,
  InvalidEncoding,
};

struct ParseError {
  ErrorCode code = ErrorCode::None;
  std::size_t fileOffset = 0;
  std::string message;
};

struct AddressRange {
  std::uint32_t address = 0;
  std::uint32_t size = 0;

  bool Contains(std::uint32_t value, std::uint32_t length = 1) const noexcept;
};

struct FileRange {
  std::uint32_t offset = 0;
  std::uint32_t size = 0;

  bool Contains(std::uint32_t value, std::uint32_t length = 1) const noexcept;
};

struct Header {
  std::uint32_t magic = 0;
  std::array<std::uint8_t, 256> digitalSignature = {};
  std::uint32_t baseAddress = 0;
  std::uint32_t sizeOfHeaders = 0;
  std::uint32_t sizeOfImage = 0;
  std::uint32_t sizeOfImageHeader = 0;
  std::uint32_t timeDateStamp = 0;
  std::uint32_t certificateAddress = 0;
  std::uint32_t numberOfSections = 0;
  std::uint32_t sectionHeadersAddress = 0;
  std::uint32_t initFlags = 0;
  std::uint32_t encodedEntryPoint = 0;
  std::uint32_t tlsAddress = 0;
  std::uint32_t peStackCommit = 0;
  std::uint32_t peHeapReserve = 0;
  std::uint32_t peHeapCommit = 0;
  std::uint32_t peBaseAddress = 0;
  std::uint32_t peSizeOfImage = 0;
  std::uint32_t peChecksum = 0;
  std::uint32_t peTimeDateStamp = 0;
  std::uint32_t debugPathnameAddress = 0;
  std::uint32_t debugFilenameAddress = 0;
  std::uint32_t debugUnicodeFilenameAddress = 0;
  std::uint32_t encodedKernelThunkAddress = 0;
  std::uint32_t nonKernelImportDirectoryAddress = 0;
  std::uint32_t numberOfLibraryVersions = 0;
  std::uint32_t libraryVersionsAddress = 0;
  std::uint32_t kernelLibraryVersionAddress = 0;
  std::uint32_t xapiLibraryVersionAddress = 0;
  std::uint32_t logoBitmapAddress = 0;
  std::uint32_t logoBitmapSize = 0;
};

struct Section {
  static constexpr std::uint32_t kWritableFlag = 0x00000001U;
  static constexpr std::uint32_t kPreloadFlag = 0x00000002U;
  static constexpr std::uint32_t kExecutableFlag = 0x00000004U;
  static constexpr std::uint32_t kInsertedFileFlag = 0x00000008U;
  static constexpr std::uint32_t kHeadPageReadOnlyFlag = 0x00000010U;
  static constexpr std::uint32_t kTailPageReadOnlyFlag = 0x00000020U;

  std::uint32_t flags = 0;
  AddressRange virtualRange;
  FileRange rawRange;
  std::uint32_t nameAddress = 0;
  std::uint32_t referenceCount = 0;
  std::uint32_t headSharedReferenceCountAddress = 0;
  std::uint32_t tailSharedReferenceCountAddress = 0;
  std::array<std::uint8_t, 20> digest = {};
  std::string name;

  bool IsWritable() const noexcept;
  bool IsPreloaded() const noexcept;
  bool IsExecutable() const noexcept;
};

struct Certificate {
  std::uint32_t size = 0;
  std::uint32_t timeDateStamp = 0;
  std::uint32_t titleId = 0;
  std::u16string titleName;
  std::array<std::uint32_t, 16> alternateTitleIds = {};
  std::uint32_t allowedMedia = 0;
  std::uint32_t gameRegion = 0;
  std::uint32_t gameRatings = 0;
  std::uint32_t discNumber = 0;
  std::uint32_t version = 0;
};

struct TlsDirectory {
  AddressRange rawData;
  std::uint32_t indexAddress = 0;
  std::uint32_t callbackArrayAddress = 0;
  std::uint32_t zeroFillSize = 0;
  std::uint32_t characteristics = 0;
};

struct KernelImport {
  std::uint32_t thunkAddress = 0;
  std::uint32_t ordinal = 0;
};

struct Image {
  Header header;
  ImageFlavor flavor = ImageFlavor::Retail;
  std::uint32_t entryPoint = 0;
  std::uint32_t kernelThunkAddress = 0;
  Certificate certificate;
  std::optional<TlsDirectory> tls;
  std::vector<Section> sections;
  std::vector<KernelImport> kernelImports;
  std::uint64_t fileSize = 0;
  Sha256Digest sha256 = {};

  const Section *FindSection(std::string_view name) const noexcept;
  const Section *SectionContainingVirtualAddress(
    std::uint32_t address,
    std::uint32_t length = 1
  ) const noexcept;

  // Resolves bytes that physically exist in the XBE. A virtual zero-fill tail
  // therefore has no file offset even though it is inside a virtual section.
  std::optional<std::uint64_t> FileOffsetForVirtualAddress(
    std::uint32_t address,
    std::uint32_t length = 1
  ) const noexcept;
};

struct ParseOptions {
  std::uint32_t maxSections = 256;
  std::uint32_t maxKernelImports = 512;
  std::uint32_t maxSectionNameLength = 64;
  std::uint32_t maxCertificateSize = 4096;
  std::uint64_t maxFileSize = 512ULL * 1024ULL * 1024ULL;
  bool requireStandardBaseAddress = true;
};

struct ParseResult {
  std::optional<Image> image;
  ParseError error;

  explicit operator bool() const noexcept { return image.has_value(); }
};

ParseResult ParseXbe(
  ByteView bytes,
  const ParseOptions &options = ParseOptions{}
);

ParseResult ParseXbeFile(
  const std::filesystem::path &path,
  const ParseOptions &options = ParseOptions{}
);

Sha256Digest ComputeSha256(ByteView bytes) noexcept;
std::string Sha256ToHex(const Sha256Digest &digest);
bool ParseSha256Hex(std::string_view text, Sha256Digest &digest) noexcept;

// Profiles are deliberately data-only. The loader has no baked-in title hash;
// a caller must explicitly supply the identity it trusts before execution.
struct ImageProfile {
  std::string name;
  std::optional<std::uint64_t> fileSize;
  std::optional<Sha256Digest> sha256;
  std::optional<std::uint32_t> titleId;
  std::optional<ImageFlavor> flavor;
  std::optional<std::uint32_t> entryPoint;
};

struct ProfileVerification {
  bool matches = false;
  std::vector<std::string> mismatches;
};

ProfileVerification VerifyProfile(
  const Image &image,
  const ImageProfile &profile
);

} // namespace reburn::xbe

#endif // REBURN_XBE_IMAGE_H
