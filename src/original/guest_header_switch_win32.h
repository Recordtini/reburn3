#ifndef REBURN_ORIGINAL_GUEST_HEADER_SWITCH_WIN32_H
#define REBURN_ORIGINAL_GUEST_HEADER_SWITCH_WIN32_H

#include <cstddef>
#include <cstdint>

namespace reburn::original {

bool ConfigureGuestHeaderSwitch(
  std::uint8_t *liveHeader,
  const std::uint8_t *hostHeader,
  const std::uint8_t *guestHeader,
  std::size_t size
) noexcept;

void ClearGuestHeaderSwitch() noexcept;
bool GuestHeaderSwitchConfigured() noexcept;

// These copies intentionally call no Win32 API. Guest code must see its XBE
// header at 0x10000; host API calls must see the loader's valid PE header.
void ActivateGuestHeaderRaw() noexcept;
void RestoreHostHeaderRaw() noexcept;

} // namespace reburn::original

#endif // REBURN_ORIGINAL_GUEST_HEADER_SWITCH_WIN32_H
