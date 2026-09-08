#include "kernel_thunks_win32.h"
#include "guest_header_switch_win32.h"
#include "burnout3_kernel_manifest.h"

#include <Windows.h>

#include <array>
#include <cstring>
#include <limits>

#if defined(_MSC_VER) && defined(_M_IX86)
#include <intrin.h>
#pragma intrinsic(_ReturnAddress)
#endif

namespace reburn::original {
namespace {

constexpr DWORD kThreadBootstrapException = 0xE042B300UL;
constexpr DWORD kUnsupportedKernelImportException = 0xE042B301UL;
constexpr size_t kTrapBytes = 11;

static_assert(sizeof(uint32_t) == 4, "Xbox words must remain 32-bit");

volatile LONG g_guestBoundaryActive = 0;
ThreadBootstrapRequest g_threadBootstrap = {};
uint32_t g_unsupportedOrdinal = 0;
uint32_t g_exceptionAddress = 0;
uint32_t g_faultAddress = 0;
KernelThunkArena *g_activeArena = nullptr;
uintptr_t g_dataTrapBase = 0;
size_t g_dataTrapSize = 0;
size_t g_dataTrapPageSize = 0;
std::array<uint32_t, kBurnout3KernelImportCount> g_dataTrapOrdinals = {};

bool IsWritableRange(uint32_t address, size_t size)
{
  if (address < 0x10000U || size == 0 ||
      static_cast<uint64_t>(address) + size >
        static_cast<uint64_t>(std::numeric_limits<uint32_t>::max()) + 1ULL) {
    return false;
  }

  MEMORY_BASIC_INFORMATION region = {};
  const auto *pointer = reinterpret_cast<const void *>(
    static_cast<uintptr_t>(address));
  if (VirtualQuery(pointer, &region, sizeof(region)) != sizeof(region)) {
    return false;
  }

  const DWORD blocked = PAGE_GUARD | PAGE_NOACCESS;
  const DWORD writable = PAGE_READWRITE | PAGE_WRITECOPY |
                         PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;
  const uintptr_t begin = reinterpret_cast<uintptr_t>(region.BaseAddress);
  const uint64_t end = static_cast<uint64_t>(begin) + region.RegionSize;
  return region.State == MEM_COMMIT && (region.Protect & blocked) == 0 &&
         (region.Protect & writable) != 0 &&
         address >= begin && static_cast<uint64_t>(address) + size <= end;
}

[[noreturn]] void RaiseBoundary(DWORD code, ULONG_PTR value)
{
  const ULONG_PTR arguments[] = {value};
  RaiseException(code, EXCEPTION_NONCONTINUABLE, 1, arguments);
  TerminateProcess(GetCurrentProcess(), code);
  __assume(false);
}

extern "C" [[noreturn]] void __cdecl UnsupportedKernelImport(
  uint32_t ordinal
)
{
  RestoreHostHeaderRaw();
  g_unsupportedOrdinal = ordinal;
  RaiseBoundary(kUnsupportedKernelImportException, ordinal);
}

#if defined(_MSC_VER) && defined(_M_IX86)

extern "C" [[noreturn]] uint32_t __stdcall CapturePsCreateSystemThreadEx(
  uint32_t threadHandleAddress,
  uint32_t threadExtensionSize,
  uint32_t kernelStackSize,
  uint32_t tlsDataSize,
  uint32_t threadIdAddress,
  uint32_t startRoutine,
  uint32_t startContext,
  uint32_t createSuspended,
  uint32_t debuggerThread,
  uint32_t systemRoutine
)
{
  RestoreHostHeaderRaw();
  ThreadBootstrapRequest request = {};
  request.guestReturnAddress = static_cast<uint32_t>(
    reinterpret_cast<uintptr_t>(_ReturnAddress()));
  request.threadHandleAddress = threadHandleAddress;
  request.threadExtensionSize = threadExtensionSize;
  request.kernelStackSize = kernelStackSize;
  request.tlsDataSize = tlsDataSize;
  request.threadIdAddress = threadIdAddress;
  request.startRoutine = startRoutine;
  request.startContext = startContext;
  request.createSuspended = createSuspended;
  request.debuggerThread = debuggerThread;
  request.systemRoutine = systemRoutine;
  g_threadBootstrap = request;
  RaiseBoundary(kThreadBootstrapException, startRoutine);
}

int GuestBoundaryFilter(EXCEPTION_POINTERS *information)
{
  // The OS entered exception dispatch while the original XBE header was live.
  // Restore the loader PE header before inspecting or propagating any fault.
  RestoreHostHeaderRaw();
  if (information == nullptr || information->ExceptionRecord == nullptr) {
    return EXCEPTION_CONTINUE_SEARCH;
  }
  const DWORD code = information->ExceptionRecord->ExceptionCode;
  g_exceptionAddress = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(
    information->ExceptionRecord->ExceptionAddress));
  if (code == EXCEPTION_ACCESS_VIOLATION &&
      information->ExceptionRecord->NumberParameters >= 2) {
    const uintptr_t address = information->ExceptionRecord->ExceptionInformation[1];
    g_faultAddress = static_cast<uint32_t>(address);
    if (g_dataTrapPageSize != 0 && address >= g_dataTrapBase &&
        address - g_dataTrapBase < g_dataTrapSize) {
      const size_t index = (address - g_dataTrapBase) / g_dataTrapPageSize;
      g_unsupportedOrdinal = g_dataTrapOrdinals[index];
    }
  }
  // CPU faults terminate this bounded attempt with diagnostics. No exception
  // handler is allowed to resume a guest with invented kernel results.
  return code == kThreadBootstrapException ||
         code == kUnsupportedKernelImportException ||
         code == EXCEPTION_ACCESS_VIOLATION ||
         code == EXCEPTION_ILLEGAL_INSTRUCTION ||
         code == EXCEPTION_PRIV_INSTRUCTION
           ? EXCEPTION_EXECUTE_HANDLER
           : EXCEPTION_CONTINUE_SEARCH;
}

#endif

bool WriteFatalTrap(
  uint8_t *destination,
  uintptr_t destinationAddress,
  uint32_t ordinal,
  std::string &error
)
{
  // push ordinal; call UnsupportedKernelImport; int3. The handler raises a
  // noncontinuable exception, so it never observes or alters the guest's
  // unknown calling convention and argument count.
  destination[0] = 0x68;
  std::memcpy(destination + 1, &ordinal, sizeof(ordinal));
  destination[5] = 0xE8;

  const uintptr_t nextInstruction = destinationAddress + 10;
  const uintptr_t target = reinterpret_cast<uintptr_t>(
    &UnsupportedKernelImport);
  if (target > std::numeric_limits<uint32_t>::max() ||
      nextInstruction > std::numeric_limits<uint32_t>::max()) {
    error = "kernel trap target is outside the x86 address space";
    return false;
  }
  // An x86 near call adds the signed rel32 modulo 2^32. Every pair of x86
  // addresses is representable, including allocations over the 2 GiB boundary.
  const uint32_t relative = static_cast<uint32_t>(target) -
                            static_cast<uint32_t>(nextInstruction);
  std::memcpy(destination + 6, &relative, sizeof(relative));
  destination[10] = 0xCC;
  return true;
}

} // namespace

KernelThunkArena::~KernelThunkArena()
{
  Reset();
}

bool KernelThunkArena::Install(
  const std::vector<KernelThunkSlot> &slots,
  std::string &error
)
{
  error.clear();
  if (g_activeArena != nullptr || installed()) {
    error = "a kernel import arena already owns this process";
    return false;
  }

#if !defined(_MSC_VER) || !defined(_M_IX86)
  (void)slots;
  error = "direct original-code execution requires a 32-bit MSVC build";
  return false;
#else
  if (slots.empty()) {
    error = "XBE has no kernel import slots";
    return false;
  }
  if (slots.size() > kBurnout3KernelImportCount) {
    error = "XBE kernel import count exceeds the supported title manifest";
    return false;
  }

  bool foundThreadBootstrap = false;
  size_t dataCount = 0;
  for (size_t index = 0; index < slots.size(); ++index) {
    const KernelThunkSlot &slot = slots[index];
    const auto *definition = LookupBurnout3KernelImport(slot.ordinal);
    if (definition == nullptr) {
      error = "kernel ordinal is absent from the canonical title manifest";
      return false;
    }
    dataCount += definition->kind == KernelExportKind::Data ? 1U : 0U;
    for (size_t previous = 0; previous < index; ++previous) {
      if (slots[previous].ordinal == slot.ordinal ||
          slots[previous].address == slot.address) {
        error = "kernel import slots and ordinals must be unique";
        return false;
      }
    }
    if ((slot.address & 3U) != 0) {
      error = "kernel import slot is not word aligned";
      return false;
    }
    if (!IsWritableRange(slot.address, sizeof(uint32_t))) {
      error = "kernel thunk slot is not inside writable mapped guest memory";
      return false;
    }
    const auto *live = reinterpret_cast<const uint32_t *>(
      static_cast<uintptr_t>(slot.address));
    if (*live != (0x80000000U | slot.ordinal)) {
      error = "kernel thunk slot does not contain its original ordinal marker";
      return false;
    }
    foundThreadBootstrap |= slot.ordinal == kPsCreateSystemThreadExOrdinal;
  }
  if (!foundThreadBootstrap) {
    error = "verified bootstrap import PsCreateSystemThreadEx is absent";
    return false;
  }

  if (slots.size() > std::numeric_limits<size_t>::max() / kTrapBytes) {
    error = "kernel trap arena size overflow";
    return false;
  }
  allocationSize_ = slots.size() * kTrapBytes;
  allocation_ = VirtualAlloc(
    nullptr,
    allocationSize_,
    MEM_RESERVE | MEM_COMMIT,
    PAGE_READWRITE);
  if (allocation_ == nullptr) {
    allocationSize_ = 0;
    error = "could not allocate the strict kernel trap arena";
    return false;
  }

  SYSTEM_INFO system = {};
  GetSystemInfo(&system);
  const size_t pageSize = system.dwPageSize;
  if (pageSize == 0 || dataCount >
      std::numeric_limits<size_t>::max() / pageSize) {
    error = "invalid data import page geometry";
    Reset();
    return false;
  }
  if (dataCount != 0) {
    dataAllocationSize_ = dataCount * pageSize;
    dataAllocation_ = VirtualAlloc(
      nullptr, dataAllocationSize_, MEM_RESERVE | MEM_COMMIT, PAGE_NOACCESS);
    if (dataAllocation_ == nullptr) {
      error = "could not reserve inaccessible kernel data pages";
      Reset();
      return false;
    }
  }

  const uintptr_t captureAddress = reinterpret_cast<uintptr_t>(
    &CapturePsCreateSystemThreadEx);
  if (captureAddress > std::numeric_limits<uint32_t>::max()) {
    error = "host bootstrap handler is outside the 32-bit guest range";
    Reset();
    return false;
  }

  auto *traps = static_cast<uint8_t *>(allocation_);
  for (size_t index = 0; index < slots.size(); ++index) {
    if (!WriteFatalTrap(
          traps + index * kTrapBytes,
          reinterpret_cast<uintptr_t>(traps) + index * kTrapBytes,
          slots[index].ordinal,
          error)) {
      Reset();
      return false;
    }
  }

  installedSlots_ = slots;
  installedValues_.resize(slots.size());
  size_t dataIndex = 0;
  for (size_t index = 0; index < slots.size(); ++index) {
    const auto &definition = *LookupBurnout3KernelImport(slots[index].ordinal);
    uintptr_t handler = reinterpret_cast<uintptr_t>(traps) + index * kTrapBytes;
    if (definition.kind == KernelExportKind::Data) {
      handler = reinterpret_cast<uintptr_t>(dataAllocation_) + dataIndex * pageSize;
      ++dataIndex;
    } else if (slots[index].ordinal == kPsCreateSystemThreadExOrdinal) {
      handler = captureAddress;
    }
    installedValues_[index] = static_cast<uint32_t>(handler);
  }

  DWORD oldProtection = 0;
  if (!VirtualProtect(
        allocation_, allocationSize_, PAGE_EXECUTE_READ, &oldProtection)) {
    error = "could not make the strict kernel trap arena executable";
    Reset();
    return false;
  }
  if (!FlushInstructionCache(GetCurrentProcess(), allocation_, allocationSize_)) {
    error = "could not publish executable kernel traps";
    Reset();
    return false;
  }

  g_activeArena = this;
  g_dataTrapBase = reinterpret_cast<uintptr_t>(dataAllocation_);
  g_dataTrapSize = dataAllocationSize_;
  g_dataTrapPageSize = pageSize;
  dataIndex = 0;
  for (size_t index = 0; index < slots.size(); ++index) {
    if (LookupBurnout3KernelImport(slots[index].ordinal)->kind == KernelExportKind::Data) {
      g_dataTrapOrdinals[dataIndex++] = slots[index].ordinal;
    }
    *reinterpret_cast<uint32_t *>(
      static_cast<uintptr_t>(slots[index].address)) = installedValues_[index];
  }
  slotsWritten_ = true;
  return true;
#endif
}

void KernelThunkArena::Reset()
{
#if defined(_MSC_VER) && defined(_M_IX86)
  for (size_t index = 0; slotsWritten_ && index < installedSlots_.size(); ++index) {
    const KernelThunkSlot &slot = installedSlots_[index];
    auto *live = reinterpret_cast<uint32_t *>(
      static_cast<uintptr_t>(slot.address));
    DWORD oldProtection = 0;
    if (!VirtualProtect(
          live, sizeof(*live), PAGE_READWRITE, &oldProtection)) {
      continue;
    }
    if (*live == installedValues_[index]) {
      *live = 0x80000000U | slot.ordinal;
    }
    DWORD ignored = 0;
    VirtualProtect(live, sizeof(*live), oldProtection, &ignored);
  }
#endif
  if (g_activeArena == this) {
    g_activeArena = nullptr;
    g_dataTrapBase = 0;
    g_dataTrapSize = 0;
    g_dataTrapPageSize = 0;
    g_dataTrapOrdinals = {};
  }
  slotsWritten_ = false;
  installedSlots_.clear();
  installedValues_.clear();
  if (allocation_ != nullptr) {
    VirtualFree(allocation_, 0, MEM_RELEASE);
  }
  allocation_ = nullptr;
  allocationSize_ = 0;
  if (dataAllocation_ != nullptr) {
    VirtualFree(dataAllocation_, 0, MEM_RELEASE);
  }
  dataAllocation_ = nullptr;
  dataAllocationSize_ = 0;
}

GuestStop ExecuteToFirstThreadBootstrap(uint32_t entryPoint) noexcept
{
  GuestStop result = {};

#if !defined(_MSC_VER) || !defined(_M_IX86)
  (void)entryPoint;
  result.reason = GuestStopReason::UnsupportedHostArchitecture;
  return result;
#else
  if (entryPoint < 0x10000U ||
      InterlockedCompareExchange(&g_guestBoundaryActive, 1, 0) != 0) {
    result.reason = GuestStopReason::HostException;
    result.exceptionCode = ERROR_INVALID_PARAMETER;
    return result;
  }

  g_threadBootstrap = {};
  g_unsupportedOrdinal = 0;
  g_exceptionAddress = 0;
  g_faultAddress = 0;
  DWORD boundaryCode = 0;

  if (!GuestHeaderSwitchConfigured()) {
    result.reason = GuestStopReason::HostException;
    result.exceptionCode = ERROR_INVALID_STATE;
    InterlockedExchange(&g_guestBoundaryActive, 0);
    return result;
  }

  __try {
    const auto entry = reinterpret_cast<void (__cdecl *)(void)>(
      static_cast<uintptr_t>(entryPoint));
    ActivateGuestHeaderRaw();
    entry();
    RestoreHostHeaderRaw();
    result.reason = GuestStopReason::UnexpectedReturn;
  }
  __except (GuestBoundaryFilter(GetExceptionInformation())) {
    boundaryCode = GetExceptionCode();
    result.exceptionCode = boundaryCode;
    result.exceptionAddress = g_exceptionAddress;
    result.faultAddress = g_faultAddress;
    if (boundaryCode == kThreadBootstrapException) {
      result.reason = GuestStopReason::ThreadBootstrap;
      result.thread = g_threadBootstrap;
    } else if (boundaryCode == kUnsupportedKernelImportException ||
               (boundaryCode == EXCEPTION_ACCESS_VIOLATION &&
                g_unsupportedOrdinal != 0)) {
      result.reason = GuestStopReason::UnsupportedKernelImport;
      result.unsupportedOrdinal = g_unsupportedOrdinal;
    } else {
      result.reason = GuestStopReason::HostException;
    }
  }

  RestoreHostHeaderRaw();
  InterlockedExchange(&g_guestBoundaryActive, 0);
  return result;
#endif
}

} // namespace reburn::original
