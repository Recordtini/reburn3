#include "guest_image_win32.h"
#include "guest_header_switch_win32.h"

#include <Windows.h>

#include <algorithm>
#include <cstring>
#include <limits>
#include <vector>

namespace reburn::original {
namespace {

// Mapping destroys the disposable loader code. This is a one-image process,
// even after a GuestImage releases its header buffers during shutdown.
bool g_imageWasMapped = false;

enum PageAccess : std::uint8_t {
  kPageNone = 0,
  kPageRead = 1U << 0,
  kPageWrite = 1U << 1,
  kPageExecute = 1U << 2,
};

DWORD NativeProtection(std::uint8_t access)
{
  if ((access & kPageExecute) != 0) {
    return (access & kPageWrite) != 0
      ? PAGE_EXECUTE_READWRITE
      : PAGE_EXECUTE_READ;
  }
  if ((access & kPageWrite) != 0) {
    return PAGE_READWRITE;
  }
  return (access & kPageRead) != 0 ? PAGE_READONLY : PAGE_NOACCESS;
}

bool AddRangeAccess(
  std::vector<std::uint8_t> &pages,
  std::uint32_t imageBase,
  std::uint32_t pageSize,
  std::uint32_t address,
  std::uint32_t size,
  std::uint8_t access
)
{
  if (size == 0 || address < imageBase) {
    return false;
  }
  const std::uint64_t offset =
    static_cast<std::uint64_t>(address) - imageBase;
  const std::uint64_t end = offset + size;
  const std::uint64_t mappedSize =
    static_cast<std::uint64_t>(pages.size()) * pageSize;
  if (end < offset || end > mappedSize) {
    return false;
  }

  const std::size_t first = static_cast<std::size_t>(offset / pageSize);
  const std::size_t last = static_cast<std::size_t>((end - 1) / pageSize);
  for (std::size_t page = first; page <= last; ++page) {
    pages[page] = static_cast<std::uint8_t>(pages[page] | access);
  }
  return true;
}

} // namespace

GuestImage::~GuestImage()
{
  Reset();
}

bool GuestImage::Map(
  const xbe::Image &image,
  xbe::ByteView source,
  std::string &error
)
{
  error.clear();
  if (g_imageWasMapped || GuestHeaderSwitchConfigured() || mapped()) {
    error = "this process already owns an image/header boundary; start a fresh loader";
    return false;
  }

  if (source.data == nullptr || source.size == 0) {
    error = "XBE source is empty";
    return false;
  }
  if (image.header.baseAddress < 0x10000U ||
      image.header.sizeOfImage == 0 ||
      image.header.sizeOfHeaders < 0x178U ||
      image.header.sizeOfHeaders > 0x10000U ||
      image.header.sizeOfHeaders > image.header.sizeOfImage ||
      image.header.sizeOfHeaders > source.size) {
    error = "XBE image/header range is invalid";
    return false;
  }
  const std::uint64_t imageEnd =
    static_cast<std::uint64_t>(image.header.baseAddress) +
    image.header.sizeOfImage;
  if (imageEnd >
      static_cast<std::uint64_t>(std::numeric_limits<std::uint32_t>::max()) +
        1ULL) {
    error = "XBE image exceeds the 32-bit guest address space";
    return false;
  }

  HMODULE module = GetModuleHandleW(nullptr);
  if (module == nullptr ||
      reinterpret_cast<std::uintptr_t>(module) != image.header.baseAddress) {
    error = "the low-address Reburn loader is not based at the XBE image base";
    return false;
  }

  auto *const loaderBase = reinterpret_cast<std::uint8_t *>(module);
  const auto *const dos = reinterpret_cast<const IMAGE_DOS_HEADER *>(loaderBase);
  if (dos->e_magic != IMAGE_DOS_SIGNATURE || dos->e_lfanew < 0 ||
      static_cast<std::uint32_t>(dos->e_lfanew) >
        0x10000U - sizeof(IMAGE_NT_HEADERS32)) {
    error = "the low-address loader has an invalid PE header";
    return false;
  }
  const auto *const nt = reinterpret_cast<const IMAGE_NT_HEADERS32 *>(
    loaderBase + dos->e_lfanew);
  if (nt->Signature != IMAGE_NT_SIGNATURE ||
      nt->FileHeader.Machine != IMAGE_FILE_MACHINE_I386 ||
      nt->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR32_MAGIC ||
      nt->OptionalHeader.ImageBase != image.header.baseAddress ||
      nt->OptionalHeader.SizeOfImage < image.header.sizeOfImage ||
      nt->FileHeader.SizeOfOptionalHeader != sizeof(IMAGE_OPTIONAL_HEADER32) ||
      nt->OptionalHeader.SizeOfHeaders > image.header.sizeOfHeaders ||
      nt->OptionalHeader.NumberOfRvaAndSizes > IMAGE_NUMBEROF_DIRECTORY_ENTRIES) {
    error = "the low-address loader does not reserve the complete XBE range";
    return false;
  }

  // Preserve all PE metadata reached by the Windows loader. Code is disposable;
  // imports/resources/load-config and their initialized storage are not.
  for (DWORD index = 0; index < nt->OptionalHeader.NumberOfRvaAndSizes; ++index) {
    const auto &directory = nt->OptionalHeader.DataDirectory[index];
    if (directory.Size == 0) {
      continue;
    }
    const uint64_t end = static_cast<uint64_t>(directory.VirtualAddress) + directory.Size;
    if (index == IMAGE_DIRECTORY_ENTRY_SECURITY ||
        directory.VirtualAddress < image.header.sizeOfImage ||
        end > nt->OptionalHeader.SizeOfImage) {
      error = "loader PE metadata overlaps the XBE; rebuild with the isolated loader layout";
      return false;
    }
  }

  // Complete every range/allocation check before replacing low loader bytes.
  for (const auto &section : image.sections) {
    const uint64_t virtualEnd = static_cast<uint64_t>(section.virtualRange.address) + section.virtualRange.size;
    const uint64_t rawEnd = static_cast<uint64_t>(section.rawRange.offset) + section.rawRange.size;
    if (section.virtualRange.address < static_cast<uint64_t>(image.header.baseAddress) + image.header.sizeOfHeaders ||
        virtualEnd > imageEnd || section.rawRange.size > section.virtualRange.size ||
        rawEnd > source.size) {
      error = "XBE section escaped its validated file or guest range";
      return false;
    }
  }
  hostHeaderBackup_.assign(loaderBase, loaderBase + image.header.sizeOfHeaders);
  guestHeader_.assign(source.data, source.data + image.header.sizeOfHeaders);

  DWORD oldProtection = 0;
  if (!VirtualProtect(
        loaderBase,
        image.header.sizeOfImage,
        PAGE_EXECUTE_READWRITE,
        &oldProtection)) {
    error = "could not make the low-address loader placeholder writable";
    return false;
  }

  baseAddress_ = image.header.baseAddress;
  size_ = image.header.sizeOfImage;
  allocation_ = loaderBase;
  usesLoaderImage_ = true;
  if (!ConfigureGuestHeaderSwitch(loaderBase, hostHeaderBackup_.data(),
                                  guestHeader_.data(), guestHeader_.size())) {
    error = "could not claim the PE/XBE header boundary";
    Reset();
    return false;
  }
  g_imageWasMapped = true;

  // Keep the loader's PE header live while host code calls Win32. Everything
  // after it belongs to the disposable low-address placeholder and can become
  // the verified XBE image while all executing code lives in reburn3host.dll.
  std::memset(
    loaderBase + image.header.sizeOfHeaders,
    0,
    image.header.sizeOfImage - image.header.sizeOfHeaders);

  for (const xbe::Section &section : image.sections) {
    if (section.rawRange.size != 0) {
      std::memcpy(
        reinterpret_cast<void *>(
          static_cast<std::uintptr_t>(section.virtualRange.address)),
        source.data + section.rawRange.offset,
        section.rawRange.size);
    }
    // The placeholder was cleared before the raw copy, so the remainder keeps
    // the XBE's zero-filled virtual section data without inventing game data.
  }

  if (!FlushInstructionCache(GetCurrentProcess(), allocation_, size_)) {
    error = "could not publish mapped image instructions";
    return false;
  }
  return true;
}

bool GuestImage::FinalizeProtections(
  const xbe::Image &image,
  std::string &error
)
{
  error.clear();
  if (!mapped() || image.header.baseAddress != baseAddress_ ||
      image.header.sizeOfImage != size_) {
    error = "mapped XBE identity does not match the parsed image";
    return false;
  }

  SYSTEM_INFO system = {};
  GetSystemInfo(&system);
  const std::uint32_t pageSize = system.dwPageSize;
  if (pageSize == 0 || (pageSize & (pageSize - 1U)) != 0 ||
      (baseAddress_ & (pageSize - 1U)) != 0) {
    error = "host page geometry cannot represent the XBE image";
    return false;
  }

  const std::uint64_t roundedSize =
    (static_cast<std::uint64_t>(size_) + pageSize - 1U) &
    ~static_cast<std::uint64_t>(pageSize - 1U);
  const std::size_t pageCount = static_cast<std::size_t>(
    roundedSize / pageSize);
  std::vector<std::uint8_t> pages(pageCount, kPageNone);

  if (!AddRangeAccess(
        pages,
        baseAddress_,
        pageSize,
        baseAddress_,
        image.header.sizeOfHeaders,
        static_cast<std::uint8_t>(kPageRead | kPageWrite))) {
    error = "XBE header protection range is invalid";
    return false;
  }

  for (const xbe::Section &section : image.sections) {
    std::uint8_t access = kPageRead;
    if (section.IsWritable()) {
      access = static_cast<std::uint8_t>(access | kPageWrite);
    }
    if (section.IsExecutable()) {
      access = static_cast<std::uint8_t>(access | kPageExecute);
    }
    if (!AddRangeAccess(
          pages,
          baseAddress_,
          pageSize,
          section.virtualRange.address,
          section.virtualRange.size,
          access)) {
      error = "XBE section protection range is invalid";
      return false;
    }
  }

  std::size_t runStart = 0;
  while (runStart < pages.size()) {
    std::size_t runEnd = runStart + 1;
    while (runEnd < pages.size() && pages[runEnd] == pages[runStart]) {
      ++runEnd;
    }
    DWORD oldProtection = 0;
    if (!VirtualProtect(
          reinterpret_cast<void *>(
            static_cast<std::uintptr_t>(baseAddress_) + runStart * pageSize),
          (runEnd - runStart) * pageSize,
          NativeProtection(pages[runStart]),
          &oldProtection)) {
      error = "could not apply the XBE section protection map";
      return false;
    }
    runStart = runEnd;
  }

  if (!FlushInstructionCache(GetCurrentProcess(), allocation_, size_)) {
    error = "could not publish protected image instructions";
    return false;
  }
  finalized_ = true;
  return true;
}

void GuestImage::Reset() noexcept
{
  if (usesLoaderImage_ && allocation_ != nullptr) {
    RestoreHostHeaderRaw();
    ClearGuestHeaderSwitch();
  }
  // allocation_ is the process's main PE image, reserved by the tiny loader.
  // It must never be released or decommitted from the host DLL.
  allocation_ = nullptr;
  baseAddress_ = 0;
  size_ = 0;
  finalized_ = false;
  usesLoaderImage_ = false;
  hostHeaderBackup_.clear();
  guestHeader_.clear();
}

} // namespace reburn::original
