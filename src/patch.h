#ifndef REBURN_PATCH_H
#define REBURN_PATCH_H

#include <cstddef>
#include <cstdint>

namespace reburn::patch {

bool IsReadable(uintptr_t address, size_t size);
bool Matches(uintptr_t address, const void *expected, size_t size);
bool Write(uintptr_t address, const void *data, size_t size);
bool WriteChecked(
  uintptr_t address,
  const void *expected,
  const void *replacement,
  size_t size
);
bool WriteNops(uintptr_t address, size_t count);
bool WriteNopsChecked(uintptr_t address, const void *expected, size_t count);
bool RestoreNopsChecked(uintptr_t address, const void *original, size_t count);
bool WriteRelativeJump(uintptr_t from, uintptr_t to);
bool WriteRelativeCall(uintptr_t from, uintptr_t to);

} // namespace reburn::patch

#endif // REBURN_PATCH_H
