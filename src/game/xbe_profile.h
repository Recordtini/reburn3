#ifndef REBURN_XBE_PROFILE_H
#define REBURN_XBE_PROFILE_H

#include <filesystem>
#include <string>

namespace reburn::b3::profile {

inline constexpr char kEnvironmentVariable[] = "REBURN_XBE_PROFILE";
inline constexpr char kNtscU10Name[] = "burnout3-ntscu-1.0";

// Verifies the selected on-disc XBE before the launcher allows any absolute
// address patching in the injected process.
bool VerifyNtscU10Xbe(
  const std::filesystem::path &xbePath,
  std::string &error
);

} // namespace reburn::b3::profile

#endif // REBURN_XBE_PROFILE_H
