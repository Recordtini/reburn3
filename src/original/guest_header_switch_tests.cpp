#include "guest_header_switch_win32.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <iostream>

namespace {

bool Expect(bool condition, const char *message)
{
  if (!condition) {
    std::cerr << "FAIL: " << message << '\n';
  }
  return condition;
}

} // namespace

int main()
{
  using namespace reburn::original;

  std::array<std::uint8_t, 0x200> live = {};
  std::array<std::uint8_t, 0x200> host = {};
  std::array<std::uint8_t, 0x200> guest = {};
  for (std::size_t index = 0; index < live.size(); ++index) {
    host[index] = static_cast<std::uint8_t>((index * 3U) & 0xFFU);
    guest[index] = static_cast<std::uint8_t>((index * 5U + 1U) & 0xFFU);
    live[index] = host[index];
  }

  ClearGuestHeaderSwitch();
  bool passed = true;
  passed &= Expect(!GuestHeaderSwitchConfigured(),
                   "cleared switch must not be configured");
  passed &= Expect(!ConfigureGuestHeaderSwitch(
                     nullptr, host.data(), guest.data(), live.size()),
                   "null live header must be rejected");
  passed &= Expect(!ConfigureGuestHeaderSwitch(
                     live.data(), host.data(), guest.data(), 0x177),
                   "undersized header must be rejected");
  passed &= Expect(ConfigureGuestHeaderSwitch(
                     live.data(), host.data(), guest.data(), live.size()),
                   "valid header switch must configure");
  passed &= Expect(GuestHeaderSwitchConfigured(),
                   "valid switch must report configured");
  passed &= Expect(!ConfigureGuestHeaderSwitch(
                     live.data(), guest.data(), host.data(), live.size()),
                   "a second configuration cannot replace the current owner");

  ActivateGuestHeaderRaw();
  passed &= Expect(live == guest, "guest activation must copy every byte");
  RestoreHostHeaderRaw();
  passed &= Expect(live == host, "host restore must copy every byte");

  ActivateGuestHeaderRaw();
  ClearGuestHeaderSwitch();
  passed &= Expect(live == host, "clearing an active switch restores host bytes");
  ActivateGuestHeaderRaw();
  passed &= Expect(live == host, "cleared activation must be a no-op");

  if (passed) {
    std::cout << "guest header switch tests passed\n";
  }
  return passed ? 0 : 1;
}
