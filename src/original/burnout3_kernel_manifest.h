#ifndef REBURN_ORIGINAL_BURNOUT3_KERNEL_MANIFEST_H
#define REBURN_ORIGINAL_BURNOUT3_KERNEL_MANIFEST_H

#include "xbe/xbe_image.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>

namespace reburn::original {

enum class KernelExportKind {
  Function,
  Data,
};

// Identity metadata only: a named export is not necessarily implemented. Data
// exports denote addresses of kernel objects/storage, never callable stubs.
// This manifest does not assert argument layouts or complete kernel ABI support.
struct Burnout3KernelImport {
  std::uint32_t thunkAddress;
  std::uint32_t ordinal;
  const char *name;
  KernelExportKind kind;
};

inline constexpr std::size_t kBurnout3KernelImportCount = 147;
inline constexpr std::uint32_t kBurnout3KernelThunkAddress = 0x0036B7C0U;

const std::array<Burnout3KernelImport, kBurnout3KernelImportCount> &
Burnout3KernelImports() noexcept;

// Returns nullptr for exports absent from this exact title's import table.
const Burnout3KernelImport *LookupBurnout3KernelImport(
  std::uint32_t ordinal
) noexcept;

// Require the complete original slot/ordinal sequence. Callers must separately
// verify the trusted image profile (especially SHA-256) before mapping/execution.
// On failure, error describes the first mismatch; on success, it is cleared.
bool ValidateBurnout3KernelImports(const xbe::Image &image, std::string &error);

} // namespace reburn::original

#endif // REBURN_ORIGINAL_BURNOUT3_KERNEL_MANIFEST_H
