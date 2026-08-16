#include "patch.h"

#include <Windows.h>

#include <array>
#include <cstring>
#include <limits>
#include <vector>

namespace reburn::patch {

namespace {

bool IsReadableRange(uintptr_t address, size_t size)
{
  if (address == 0 || size == 0 || address > UINTPTR_MAX - size) {
    return false;
  }

  MEMORY_BASIC_INFORMATION region = {};
  if (VirtualQuery(reinterpret_cast<const void *>(address), &region,
                   sizeof(region)) != sizeof(region)) {
    return false;
  }

  const uintptr_t regionBegin = reinterpret_cast<uintptr_t>(region.BaseAddress);
  const uintptr_t regionEnd = regionBegin + region.RegionSize;
  const DWORD blockedProtection = PAGE_GUARD | PAGE_NOACCESS;
  return region.State == MEM_COMMIT &&
         (region.Protect & blockedProtection) == 0 &&
         address >= regionBegin && address + size <= regionEnd;
}

} // namespace

bool IsReadable(uintptr_t address, size_t size)
{
  return IsReadableRange(address, size);
}

bool Matches(uintptr_t address, const void *expected, size_t size)
{
  return expected != nullptr && IsReadableRange(address, size) &&
         std::memcmp(reinterpret_cast<const void *>(address), expected, size) == 0;
}

bool Write(uintptr_t address, const void *data, size_t size)
{
  if (address == 0 || data == nullptr || size == 0) {
    return false;
  }

  auto *destination = reinterpret_cast<void *>(address);
  DWORD oldProtect = 0;
  if (!VirtualProtect(destination, size, PAGE_EXECUTE_READWRITE, &oldProtect)) {
    return false;
  }

  std::memcpy(destination, data, size);
  FlushInstructionCache(GetCurrentProcess(), destination, size);

  DWORD ignored = 0;
  return VirtualProtect(destination, size, oldProtect, &ignored) != FALSE;
}

bool WriteChecked(
  uintptr_t address,
  const void *expected,
  const void *replacement,
  size_t size
)
{
  return Matches(address, expected, size) && Write(address, replacement, size);
}

bool WriteNops(uintptr_t address, size_t count)
{
  if (count == 0) {
    return false;
  }

  std::vector<unsigned char> bytes(count, 0x90);
  return Write(address, bytes.data(), bytes.size());
}

bool WriteNopsChecked(uintptr_t address, const void *expected, size_t count)
{
  if (!Matches(address, expected, count)) {
    return false;
  }

  return WriteNops(address, count);
}

bool RestoreNopsChecked(uintptr_t address, const void *original, size_t count)
{
  if (original == nullptr || count == 0) {
    return false;
  }

  std::vector<unsigned char> nops(count, 0x90);
  return WriteChecked(address, nops.data(), original, count);
}

bool WriteRelativeJump(uintptr_t from, uintptr_t to)
{
  const int64_t displacement =
    static_cast<int64_t>(to) - static_cast<int64_t>(from + 5);
  if (displacement < std::numeric_limits<int32_t>::min() ||
      displacement > std::numeric_limits<int32_t>::max()) {
    return false;
  }

  std::array<unsigned char, 5> instruction = {0xE9, 0, 0, 0, 0};
  const int32_t relative = static_cast<int32_t>(displacement);
  std::memcpy(instruction.data() + 1, &relative, sizeof(relative));
  return Write(from, instruction.data(), instruction.size());
}

bool WriteRelativeCall(uintptr_t from, uintptr_t to)
{
  const int64_t displacement =
    static_cast<int64_t>(to) - static_cast<int64_t>(from + 5);
  if (displacement < std::numeric_limits<int32_t>::min() ||
      displacement > std::numeric_limits<int32_t>::max()) {
    return false;
  }

  std::array<unsigned char, 5> instruction = {0xE8, 0, 0, 0, 0};
  const int32_t relative = static_cast<int32_t>(displacement);
  std::memcpy(instruction.data() + 1, &relative, sizeof(relative));
  return Write(from, instruction.data(), instruction.size());
}

} // namespace reburn::patch
