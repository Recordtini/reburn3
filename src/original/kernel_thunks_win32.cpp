#include "kernel_thunks_win32.h"
#include "guest_header_switch_win32.h"
#include "burnout3_kernel_manifest.h"
#include "critical_section.h"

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
uint32_t g_currentGuestThread = 0;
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

bool IsReadableRange(uint32_t address, size_t size)
{
  MEMORY_BASIC_INFORMATION region{};
  if (address < 0x10000 || size == 0 ||
      VirtualQuery(reinterpret_cast<const void*>(address), &region, sizeof(region)) != sizeof(region)) return false;
  const uint64_t end = uint64_t(reinterpret_cast<uintptr_t>(region.BaseAddress)) + region.RegionSize;
  return region.State == MEM_COMMIT && (region.Protect & (PAGE_GUARD|PAGE_NOACCESS)) == 0 &&
    (region.Protect & (PAGE_READONLY|PAGE_READWRITE|PAGE_WRITECOPY|PAGE_EXECUTE_READ|PAGE_EXECUTE_READWRITE|PAGE_EXECUTE_WRITECOPY)) != 0 &&
    uint64_t(address)+size <= end;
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

extern "C" void __stdcall NativeEnterCriticalSection(uint32_t address)
{
  RestoreHostHeaderRaw();
  if (!IsWritableRange(address,sizeof(GuestCriticalSection)) ||
      !EnterUncontended(*reinterpret_cast<GuestCriticalSection*>(address),g_currentGuestThread))
    UnsupportedKernelImport(277);
  ActivateGuestHeaderRaw();
}

extern "C" void __stdcall NativeLeaveCriticalSection(uint32_t address)
{
  RestoreHostHeaderRaw();
  if (!IsWritableRange(address,sizeof(GuestCriticalSection)) ||
      !LeaveUncontended(*reinterpret_cast<GuestCriticalSection*>(address),g_currentGuestThread))
    UnsupportedKernelImport(294);
  ActivateGuestHeaderRaw();
}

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
    } else if (slots[index].ordinal == 277) {
      handler = reinterpret_cast<uintptr_t>(&NativeEnterCriticalSection);
    } else if (slots[index].ordinal == 294) {
      handler = reinterpret_cast<uintptr_t>(&NativeLeaveCriticalSection);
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

static GuestStop ExecuteBoundary(uint32_t entryPoint,
  const ThreadBootstrapRequest *thread) noexcept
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
    if (thread == nullptr) {
      entry();
    } else {
      const auto system = reinterpret_cast<void (__stdcall *)(uint32_t, uint32_t)>(
        static_cast<uintptr_t>(entryPoint));
      system(thread->startRoutine, thread->startContext);
    }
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

GuestStop ExecuteToFirstThreadBootstrap(uint32_t entryPoint) noexcept
{
  return ExecuteBoundary(entryPoint, nullptr);
}

GuestStop ExecuteSystemRoutineToFirstKernelBoundary(
  const ThreadBootstrapRequest &request) noexcept
{
  GuestStop rejected{};
  rejected.reason = GuestStopReason::HostException;
  rejected.exceptionCode = ERROR_INVALID_DATA;
#if defined(_MSC_VER) && defined(_M_IX86)
  // This exact title's early routine copies zero template bytes and zero-fills
  // 144 TLS bytes. Only the three FS operations before RtlEnterCriticalSection
  // are redirected. Only uncontended critical sections may return to the guest.
  if (request.systemRoutine != 0x001D1818 || request.startRoutine != 0x001D2793 ||
      request.guestReturnAddress != 0x001D18EF || request.startContext != 0 ||
      g_activeArena == nullptr || g_guestBoundaryActive != 0) return rejected;
  if (!IsReadableRange(0x0036BF7C,20) || !IsReadableRange(0x001D1631,6) ||
      !IsReadableRange(0x0036B880,4)) return rejected;
  const auto* tls = reinterpret_cast<const uint32_t*>(0x0036BF7C);
  if (tls[0] != 0 || tls[1] != 0 || tls[4] != 144) return rejected;
  // Do not let this bounded probe fall through into the unprepared title thread
  // if somebody later implements its first kernel boundary.
  const auto* firstCall = reinterpret_cast<const uint8_t*>(0x001D1631);
  const uint8_t expectedCall[]{0xFF,0x15,0x80,0xB8,0x36,0x00};
  if (std::memcmp(firstCall, expectedCall, sizeof(expectedCall)) != 0) return rejected;
  if (*reinterpret_cast<const uint32_t*>(0x36B880) != reinterpret_cast<uintptr_t>(&NativeEnterCriticalSection)) return rejected;
  // No unverified TLS callback or further start-routine code may run. The first
  // XAPI initialization read must still hit an inaccessible kernel data export.
  if (!IsReadableRange(0x3C0194,8) || !IsReadableRange(0x36B8D0,4) || !IsReadableRange(0x1D3F2F,7)) return rejected;
  const auto* callbacks=reinterpret_cast<const uint32_t*>(0x3C0194);
  if (callbacks[0]!=0x3C0194 || callbacks[1]!=0x3C0194) return rejected;
  const uint8_t expectedRead[]{0xA1,0xD0,0xB8,0x36,0,0x8B,0};
  if (std::memcmp(reinterpret_cast<const void*>(0x1D3F2F),expectedRead,7)!=0) return rejected;
  const auto dataAddress=*reinterpret_cast<const uint32_t*>(0x36B8D0);
  if (dataAddress<g_dataTrapBase || dataAddress-g_dataTrapBase>=g_dataTrapSize ||
      IsReadableRange(dataAddress,4)) return rejected;

  alignas(16) uint32_t tlsStorage[40]{};
  for (auto& word : tlsStorage) word=0xA5A5A5A5;
  alignas(16) uint32_t threadStorage[12]{};
  threadStorage[10] = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(tlsStorage));
  uint32_t threadPointer = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(threadStorage));
  uint32_t exceptionHead = 0xFFFFFFFF;
  struct Patch { uint32_t address; uint8_t original[6]; uint32_t* cell; };
  Patch patches[]{
    {0x00244789,{0x64,0xA1,0,0,0,0},&exceptionHead},
    {0x002447B8,{0x64,0xA3,0,0,0,0},&exceptionHead},
    {0x001D1828,{0x64,0xA1,0x28,0,0,0},&threadPointer}
  };
  // Full signature validation before writing any site. Replace segment-based
  // MOV with equivalent absolute MOV + NOP; registers and flags are preserved.
  for (const auto& p : patches) {
    if (!IsReadableRange(p.address,6) || std::memcmp(reinterpret_cast<const void*>(p.address),p.original,6) != 0) return rejected;
  }
  size_t installed=0;
  for (const auto& p : patches) {
    auto* destination=reinterpret_cast<uint8_t*>(p.address);
    DWORD oldProtect=0;
    if (!VirtualProtect(destination,6,PAGE_EXECUTE_READWRITE,&oldProtect)) break;
    uint8_t replacement[6]{p.original[1],0,0,0,0,0x90};
    const auto address=static_cast<uint32_t>(reinterpret_cast<uintptr_t>(p.cell));
    std::memcpy(replacement+1,&address,4);
    std::memcpy(destination,replacement,6);
    DWORD ignored=0;
    if (!VirtualProtect(destination,6,oldProtect,&ignored)) TerminateProcess(GetCurrentProcess(),ERROR_INVALID_ACCESS);
    if (!FlushInstructionCache(GetCurrentProcess(),destination,6)) TerminateProcess(GetCurrentProcess(),ERROR_INVALID_ACCESS);
    ++installed;
  }
  g_currentGuestThread=threadPointer;
  GuestStop result = installed == 3 ? ExecuteBoundary(request.systemRoutine,&request) : rejected;
  g_currentGuestThread=0;
  for (size_t i=0;i<installed;++i) {
    const auto& p=patches[i]; auto* destination=reinterpret_cast<uint8_t*>(p.address);
    DWORD oldProtect=0,ignored=0;
    if (!VirtualProtect(destination,6,PAGE_EXECUTE_READWRITE,&oldProtect)) TerminateProcess(GetCurrentProcess(),ERROR_INVALID_ACCESS);
    std::memcpy(destination,p.original,6);
    if (!VirtualProtect(destination,6,oldProtect,&ignored)) TerminateProcess(GetCurrentProcess(),ERROR_INVALID_ACCESS);
    if (!FlushInstructionCache(GetCurrentProcess(),destination,6)) TerminateProcess(GetCurrentProcess(),ERROR_INVALID_ACCESS);
  }
  // Original startup must have installed its TLS self-pointer before the stop.
  if (result.reason == GuestStopReason::UnsupportedKernelImport &&
      tlsStorage[0] != static_cast<uint32_t>(reinterpret_cast<uintptr_t>(tlsStorage+1))) return rejected;
  if (result.reason == GuestStopReason::UnsupportedKernelImport) {
    for (size_t i=1;i<=36;++i) if (tlsStorage[i]!=0) return rejected;
    for (size_t i=37;i<40;++i) if (tlsStorage[i]!=0xA5A5A5A5) return rejected;
  }
  return result;
#else
  (void)request;
  return rejected;
#endif
}

} // namespace reburn::original
