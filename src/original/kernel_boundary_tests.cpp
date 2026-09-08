#include <Windows.h>
#include <array>
#include <iostream>
#include "kernel_thunks_win32.h"
#include "guest_header_switch_win32.h"
#include "critical_section.h"

namespace {
using namespace reburn::original;
std::array<uint32_t, 3> slots{};
int failures = 0;
void Check(bool value, const char *name) {
  if (!value) { std::cerr << "FAIL: " << name << '\n'; ++failures; }
}
__declspec(noinline) void Bootstrap() {
  using Call = uint32_t (__stdcall *)(uint32_t,uint32_t,uint32_t,uint32_t,uint32_t,
                                      uint32_t,uint32_t,uint32_t,uint32_t,uint32_t);
  reinterpret_cast<Call>(slots[0])(1,2,3,4,5,6,7,8,9,10);
}
__declspec(noinline) void Unsupported() {
  reinterpret_cast<void (__cdecl *)()>(slots[1])();
}
__declspec(noinline) void DataRead() {
  const volatile auto value = *reinterpret_cast<volatile uint32_t *>(slots[2]);
  (void)value;
}
__declspec(noinline) void DataWrite() {
  *reinterpret_cast<volatile uint32_t *>(slots[2]) = 123;
}
__declspec(noinline) void ReturnNormally() {}
GuestStop Execute(void (*entry)()) {
  return ExecuteToFirstThreadBootstrap(static_cast<uint32_t>(reinterpret_cast<uintptr_t>(entry)));
}
}

int main() {
  // This is a normal Windows test executable. The header buffers and entry
  // routines are synthetic; no XBE is opened, mapped, or executed.
  std::array<uint8_t, 512> live{}, host{}, guest{};
  host.fill(0x4D); guest.fill(0x58); live = host;
  Check(ConfigureGuestHeaderSwitch(live.data(), host.data(), guest.data(), live.size()),
        "synthetic header configured");
  slots = {0x800000FFU, 0x8000000FU, 0x80000010U};
  const auto originals = slots;
  std::vector<KernelThunkSlot> imports;
  for (size_t index = 0; index < slots.size(); ++index) {
    imports.push_back({static_cast<uint32_t>(reinterpret_cast<uintptr_t>(&slots[index])),
                       slots[index] & 0x7FFFFFFFU});
  }
  KernelThunkArena arena;
  std::string error;
  auto bad = imports;
  bad.push_back(imports[0]);
  Check(!arena.Install(bad, error) && slots == originals, "duplicate rejected without writes");
  Check(arena.Install(imports, error), "synthetic imports installed");
  if (!arena.installed()) { std::cerr << error << '\n'; return 1; }
  const auto installed = slots;
  { KernelThunkArena competitor;
    Check(!competitor.Install(imports, error), "competing arena rejected"); }
  Check(slots == installed, "competitor leaves owner intact");

  auto stop = Execute(Bootstrap);
  GuestCriticalSection critical{{},-1,0,0};
  Check(EnterUncontended(critical,42) && EnterUncontended(critical,42) && critical.recursionCount==2,
        "critical section acquisition and recursion");
  Check(!EnterUncontended(critical,43) && critical.recursionCount==2 && critical.owningThread==42,
        "contention rejected without modification");
  Check(!LeaveUncontended(critical,43) && critical.recursionCount==2,
        "nonowner release rejected");
  Check(LeaveUncontended(critical,42) && LeaveUncontended(critical,42) &&
        critical.lockCount==-1 && critical.recursionCount==0 && critical.owningThread==0,
        "recursive release restores unlocked state");
  Check(!LeaveUncontended(critical,42),"double release rejected");
  Check(ExecuteSystemRoutineToFirstKernelBoundary({}).reason == GuestStopReason::HostException,
        "system routine rejects unverified request without touching guest memory");
  Check(stop.reason == GuestStopReason::ThreadBootstrap, "bootstrap captured");
  Check(stop.thread.threadHandleAddress == 1 && stop.thread.threadExtensionSize == 2 &&
        stop.thread.kernelStackSize == 3 && stop.thread.tlsDataSize == 4 &&
        stop.thread.threadIdAddress == 5 && stop.thread.startRoutine == 6 &&
        stop.thread.startContext == 7 && stop.thread.createSuspended == 8 &&
        stop.thread.debuggerThread == 9 && stop.thread.systemRoutine == 10 &&
        stop.thread.guestReturnAddress != 0, "all ten x86 stack arguments captured");
  Check(live == host, "bootstrap restores header");

  stop = Execute(Unsupported);
  Check(stop.reason == GuestStopReason::UnsupportedKernelImport && stop.unsupportedOrdinal == 15,
        "function trap reports canonical ordinal");
  Check(live == host, "function trap restores header");
  stop = Execute(DataRead);
  Check(stop.reason == GuestStopReason::UnsupportedKernelImport && stop.unsupportedOrdinal == 16 &&
        stop.exceptionCode == EXCEPTION_ACCESS_VIOLATION && stop.faultAddress == slots[2],
        "data read faults with ordinal and address");
  stop = Execute(DataWrite);
  Check(stop.reason == GuestStopReason::UnsupportedKernelImport && stop.unsupportedOrdinal == 16,
        "data write faults instead of corrupting storage");
  Check(live == host, "data fault restores header");
  Check(Execute(ReturnNormally).reason == GuestStopReason::UnexpectedReturn,
        "unexpected return cannot count as bootstrap");
  arena.Reset();
  Check(slots == originals, "reset restores all function and data markers");
  Check(arena.Install(imports, error), "arena reusable after reset");
  arena.Reset();
  ClearGuestHeaderSwitch();
  Check(Execute(ReturnNormally).reason == GuestStopReason::HostException,
        "execution without header boundary rejected");
  std::cout << "Synthetic kernel boundary failures: " << failures << '\n';
  return failures == 0 ? 0 : 1;
}
