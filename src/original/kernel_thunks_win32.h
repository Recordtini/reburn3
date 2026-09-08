#ifndef REBURN_ORIGINAL_KERNEL_THUNKS_WIN32_H
#define REBURN_ORIGINAL_KERNEL_THUNKS_WIN32_H

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace reburn::original {

inline constexpr uint32_t kPsCreateSystemThreadExOrdinal = 255;

struct KernelThunkSlot {
  uint32_t address = 0;
  uint32_t ordinal = 0;
};

// This is the first deliberately supported Xbox-kernel boundary. The runtime
// captures the original game's request but does not create or run the thread
// yet. Keeping this POD makes it safe to fill from the x86 thunk itself.
struct ThreadBootstrapRequest {
  uint32_t guestReturnAddress = 0;
  uint32_t threadHandleAddress = 0;
  uint32_t threadExtensionSize = 0;
  uint32_t kernelStackSize = 0;
  uint32_t tlsDataSize = 0;
  uint32_t threadIdAddress = 0;
  uint32_t startRoutine = 0;
  uint32_t startContext = 0;
  uint32_t createSuspended = 0;
  uint32_t debuggerThread = 0;
  uint32_t systemRoutine = 0;
};

enum class GuestStopReason : uint32_t {
  None = 0,
  ThreadBootstrap,
  UnsupportedKernelImport,
  UnexpectedReturn,
  HostException,
  UnsupportedHostArchitecture,
};

struct GuestStop {
  GuestStopReason reason = GuestStopReason::None;
  uint32_t exceptionCode = 0;
  uint32_t unsupportedOrdinal = 0;
  uint32_t exceptionAddress = 0;
  uint32_t faultAddress = 0;
  ThreadBootstrapRequest thread = {};
};

class KernelThunkArena {
public:
  KernelThunkArena() = default;
  ~KernelThunkArena();

  KernelThunkArena(const KernelThunkArena &) = delete;
  KernelThunkArena &operator=(const KernelThunkArena &) = delete;

  KernelThunkArena(KernelThunkArena &&other) = delete;
  KernelThunkArena &operator=(KernelThunkArena &&other) = delete;

  // Replaces supplied markers with bootstrap capture, bounded uncontended
  // critical-section handlers, or an ordinal-specific fatal
  // trampoline. Data imports point at inaccessible, ordinal-specific pages.
  // Only one arena may own the process-wide diagnostic boundary at a time.
  bool Install(
    const std::vector<KernelThunkSlot> &slots,
    std::string &error
  );

  void Reset();
  bool installed() const noexcept { return allocation_ != nullptr; }

private:
  void *allocation_ = nullptr;
  size_t allocationSize_ = 0;
  void *dataAllocation_ = nullptr;
  size_t dataAllocationSize_ = 0;
  bool slotsWritten_ = false;
  std::vector<KernelThunkSlot> installedSlots_;
  std::vector<uint32_t> installedValues_;
};

// Runs original x86 bytes only until the first strict runtime boundary. This
// function is intentionally separate from loading/mapping so validation and
// image preparation never execute the title accidentally.
GuestStop ExecuteToFirstThreadBootstrap(uint32_t entryPoint) noexcept;

// Bounded next stage: preserve original system-routine control flow through TLS
// initialization and uncontended locking, stopping at unsupported kernel data.
// Requires the fully verified retail image mapped by the host. This is not a
// general thread implementation and does not enable game startup beyond it.
GuestStop ExecuteSystemRoutineToFirstKernelBoundary(
  const ThreadBootstrapRequest &request) noexcept;

} // namespace reburn::original

#endif // REBURN_ORIGINAL_KERNEL_THUNKS_WIN32_H
