#pragma once
#include <cstdint>
#include <cstddef>
#include <limits>
namespace reburn::original {
// Xbox ABI offsets 0x10,0x14,0x18. Event storage is owned by the guest.
struct GuestCriticalSection {
  uint32_t event[4];
  int32_t lockCount;
  int32_t recursionCount;
  uint32_t owningThread;
};
static_assert(sizeof(GuestCriticalSection)==28);
static_assert(offsetof(GuestCriticalSection,lockCount)==0x10);
static_assert(offsetof(GuestCriticalSection,recursionCount)==0x14);
static_assert(offsetof(GuestCriticalSection,owningThread)==0x18);
// Only for the bounded, single-executing-thread runtime. Contention requires
// dispatcher/wait support and is rejected without modifying guest state.
inline bool EnterUncontended(GuestCriticalSection& c, uint32_t thread) {
  if (!thread) return false;
  if (c.lockCount==-1 && c.recursionCount==0 && c.owningThread==0) {
    c.lockCount=0; c.recursionCount=1; c.owningThread=thread; return true;
  }
  if (c.owningThread!=thread || c.recursionCount<=0 ||
      c.recursionCount==std::numeric_limits<int32_t>::max() || c.lockCount!=c.recursionCount-1) return false;
  ++c.lockCount; ++c.recursionCount; return true;
}
inline bool LeaveUncontended(GuestCriticalSection& c, uint32_t thread) {
  if (!thread || c.owningThread!=thread || c.recursionCount<=0 || c.lockCount!=c.recursionCount-1) return false;
  --c.lockCount; --c.recursionCount;
  if (!c.recursionCount) c.owningThread=0;
  return true;
}
}
