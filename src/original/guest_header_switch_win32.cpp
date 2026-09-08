#include "guest_header_switch_win32.h"

namespace reburn::original {
namespace {

volatile std::uint8_t *g_liveHeader = nullptr;
const volatile std::uint8_t *g_hostHeader = nullptr;
const volatile std::uint8_t *g_guestHeader = nullptr;
std::size_t g_headerSize = 0;

__declspec(noinline) void CopyHeader(
  volatile std::uint8_t *destination,
  const volatile std::uint8_t *source,
  std::size_t size
) noexcept
{
  // Volatile byte accesses prevent the optimizer from replacing this with a
  // CRT call while the process's main PE header temporarily contains XBE data.
  for (std::size_t index = 0; index < size; ++index) {
    destination[index] = source[index];
  }
}

} // namespace

bool ConfigureGuestHeaderSwitch(
  std::uint8_t *liveHeader,
  const std::uint8_t *hostHeader,
  const std::uint8_t *guestHeader,
  std::size_t size
) noexcept
{
  if (GuestHeaderSwitchConfigured() || liveHeader == nullptr || hostHeader == nullptr ||
      guestHeader == nullptr || size < 0x178 || size > 0x10000) {
    return false;
  }
  g_liveHeader = liveHeader;
  g_hostHeader = hostHeader;
  g_guestHeader = guestHeader;
  g_headerSize = size;
  return true;
}

void ClearGuestHeaderSwitch() noexcept
{
  RestoreHostHeaderRaw();
  g_liveHeader = nullptr;
  g_hostHeader = nullptr;
  g_guestHeader = nullptr;
  g_headerSize = 0;
}

bool GuestHeaderSwitchConfigured() noexcept
{
  return g_liveHeader != nullptr && g_hostHeader != nullptr &&
         g_guestHeader != nullptr && g_headerSize != 0;
}

void ActivateGuestHeaderRaw() noexcept
{
  if (GuestHeaderSwitchConfigured()) {
    CopyHeader(g_liveHeader, g_guestHeader, g_headerSize);
  }
}

void RestoreHostHeaderRaw() noexcept
{
  if (GuestHeaderSwitchConfigured()) {
    CopyHeader(g_liveHeader, g_hostHeader, g_headerSize);
  }
}

} // namespace reburn::original
