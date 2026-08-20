#include "movie_hooks_x86.h"

#include <Windows.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>

#include "burnout3_addresses.h"
#include "../movies/movie_protocol.h"
#include "../patch.h"

namespace {

using reburn::movies::ipc::MovieControlBlock;
using reburn::movies::ipc::MovieStatus;

constexpr char kNativeMovieIdVariable[] = "REBURN_NATIVE_MOVIE_ID";
constexpr wchar_t kMovieIpcBaseVariable[] = L"REBURN_MOVIE_IPC_BASE";
constexpr std::size_t kMaximumMoviePathLength = 64;
constexpr std::uintptr_t kFirstMoviePathString = 0x003A8480;
constexpr std::uintptr_t kMoviePathStringEnd = 0x003A9040;

static_assert(sizeof(LONG) == sizeof(std::uint32_t),
              "movie IPC interlocked fields require 32-bit LONG");

MovieControlBlock *g_control = nullptr;
HANDLE g_controlMapping = nullptr;
HANDLE g_requestEvent = nullptr;
HANDLE g_cancelEvent = nullptr;
HANDLE g_statusEvent = nullptr;

std::uint32_t g_nativeMovieId = reburn::movies::ipc::kInvalidMovieId;
void *volatile g_ownedObject = nullptr;
volatile LONG g_ownedGeneration = 0;

std::uintptr_t g_startTrampoline = 0;
std::uintptr_t g_stopTrampoline = 0;

bool IsFiniteMovieId(std::uint32_t movieId)
{
  return movieId <= 25 || (movieId >= 27 && movieId <= 33) ||
         (movieId >= 35 && movieId <= 81);
}

bool IsLoopingMovieId(std::size_t movieId)
{
  return movieId == reburn::b3::ntscu10::kFrontendBackgroundMovie ||
         movieId == reburn::b3::ntscu10::kCreditsMovie ||
         movieId >= reburn::b3::ntscu10::kFirstTrackMovie;
}

bool ReadNativeMovieId(std::uint32_t &movieId)
{
  char text[16] = {};
  const DWORD length = GetEnvironmentVariableA(
    kNativeMovieIdVariable,
    text,
    static_cast<DWORD>(std::size(text))
  );
  if (length == 0 || length >= std::size(text)) {
    return false;
  }

  std::uint32_t parsed = 0;
  for (DWORD index = 0; index < length; ++index) {
    const unsigned char character = static_cast<unsigned char>(text[index]);
    if (character < '0' || character > '9') {
      return false;
    }
    const std::uint32_t digit = character - '0';
    if (parsed > ((std::numeric_limits<std::uint32_t>::max)() - digit) / 10) {
      return false;
    }
    parsed = parsed * 10 + digit;
  }

  if (!IsFiniteMovieId(parsed) ||
      parsed >= reburn::b3::ntscu10::kMoviePathCount) {
    return false;
  }
  movieId = parsed;
  return true;
}

template <std::size_t Capacity>
bool MakeIpcObjectName(
  const wchar_t (&base)[Capacity],
  std::size_t baseLength,
  const wchar_t *suffix,
  wchar_t (&destination)[Capacity]
)
{
  if (suffix == nullptr || baseLength == 0 || baseLength >= Capacity) {
    return false;
  }

  std::size_t suffixLength = 0;
  while (suffix[suffixLength] != L'\0') {
    if (suffixLength >= Capacity) {
      return false;
    }
    ++suffixLength;
  }
  if (baseLength + suffixLength >= Capacity) {
    return false;
  }

  for (std::size_t index = 0; index < baseLength; ++index) {
    destination[index] = base[index];
  }
  for (std::size_t index = 0; index <= suffixLength; ++index) {
    destination[baseLength + index] = suffix[index];
  }
  return true;
}

void CloseIpcObjects()
{
  if (g_control != nullptr) {
    UnmapViewOfFile(g_control);
    g_control = nullptr;
  }
  if (g_statusEvent != nullptr) {
    CloseHandle(g_statusEvent);
    g_statusEvent = nullptr;
  }
  if (g_cancelEvent != nullptr) {
    CloseHandle(g_cancelEvent);
    g_cancelEvent = nullptr;
  }
  if (g_requestEvent != nullptr) {
    CloseHandle(g_requestEvent);
    g_requestEvent = nullptr;
  }
  if (g_controlMapping != nullptr) {
    CloseHandle(g_controlMapping);
    g_controlMapping = nullptr;
  }
}

bool OpenIpcObjects()
{
  using namespace reburn::movies::ipc;

  wchar_t base[kObjectNameCapacity] = {};
  const DWORD baseLength = GetEnvironmentVariableW(
    kMovieIpcBaseVariable,
    base,
    static_cast<DWORD>(std::size(base))
  );
  if (baseLength == 0 || baseLength >= std::size(base)) {
    return false;
  }

  wchar_t mappingName[kObjectNameCapacity] = {};
  wchar_t requestName[kObjectNameCapacity] = {};
  wchar_t cancelName[kObjectNameCapacity] = {};
  wchar_t statusName[kObjectNameCapacity] = {};
  if (!MakeIpcObjectName(
        base, baseLength, kControlMappingSuffix, mappingName) ||
      !MakeIpcObjectName(
        base, baseLength, kRequestEventSuffix, requestName) ||
      !MakeIpcObjectName(
        base, baseLength, kCancelEventSuffix, cancelName) ||
      !MakeIpcObjectName(
        base, baseLength, kStatusEventSuffix, statusName)) {
    return false;
  }

  g_controlMapping = OpenFileMappingW(
    FILE_MAP_READ | FILE_MAP_WRITE,
    FALSE,
    mappingName
  );
  if (g_controlMapping == nullptr) {
    return false;
  }

  g_control = static_cast<MovieControlBlock *>(MapViewOfFile(
    g_controlMapping,
    FILE_MAP_READ | FILE_MAP_WRITE,
    0,
    0,
    sizeof(MovieControlBlock)
  ));
  if (g_control == nullptr ||
      g_control->magic != kMovieProtocolMagic ||
      g_control->protocolVersion != kMovieProtocolVersion ||
      g_control->structSize < sizeof(MovieControlBlock)) {
    CloseIpcObjects();
    return false;
  }

  g_requestEvent = OpenEventW(EVENT_MODIFY_STATE, FALSE, requestName);
  g_cancelEvent = OpenEventW(EVENT_MODIFY_STATE, FALSE, cancelName);
  g_statusEvent = OpenEventW(
    EVENT_MODIFY_STATE | SYNCHRONIZE, FALSE, statusName);
  if (g_requestEvent == nullptr || g_cancelEvent == nullptr ||
      g_statusEvent == nullptr) {
    CloseIpcObjects();
    return false;
  }
  return true;
}

bool IsExpectedMoviePath(std::uint32_t address, const char *prefix)
{
  if (address < kFirstMoviePathString || address >= kMoviePathStringEnd ||
      prefix == nullptr) {
    return false;
  }

  const std::size_t prefixLength = std::strlen(prefix);
  if (!reburn::patch::IsReadable(address, kMaximumMoviePathLength) ||
      !reburn::patch::Matches(address, prefix, prefixLength)) {
    return false;
  }

  const char *path = reinterpret_cast<const char *>(address);
  const std::size_t length = strnlen_s(path, kMaximumMoviePathLength);
  return length >= 4 && length < kMaximumMoviePathLength &&
         _stricmp(path + length - 4, ".xmv") == 0;
}

bool HasExpectedMovieTables(std::uint32_t nativeMovieId)
{
  using namespace reburn::b3::ntscu10;

  if (!reburn::patch::Matches(
        kMoviePathLookupInstruction,
        kMoviePathLookupExpected.data(),
        kMoviePathLookupExpected.size()) ||
      !reburn::patch::Matches(
        kMovieAudioCueLookupInstruction,
        kMovieAudioCueLookupExpected.data(),
        kMovieAudioCueLookupExpected.size()) ||
      !reburn::patch::Matches(
        kMovieAudioCueSentinelCompare,
        kMovieAudioCueSentinelExpected.data(),
        kMovieAudioCueSentinelExpected.size()) ||
      !reburn::patch::Matches(
        kMovieAudioCueNoAudioReturn,
        kMovieAudioCueNoAudioReturnExpected.data(),
        kMovieAudioCueNoAudioReturnExpected.size()) ||
      !reburn::patch::Matches(
        kMovieAudioCueTable,
        kMovieAudioCueTableExpected.data(),
        sizeof(kMovieAudioCueTableExpected)) ||
      !reburn::patch::IsReadable(
        kMoviePathTable,
        (kMoviePathCount + 1) * sizeof(std::uint32_t)) ||
      !reburn::patch::IsReadable(
        kMovieLoopFlags,
        (kMoviePathCount + 1) * sizeof(std::uint32_t)) ||
      !reburn::patch::IsReadable(
        kMovieAudioCueTable,
        (kMoviePathCount + 1) * sizeof(std::uint32_t))) {
    return false;
  }

  const auto *paths = reinterpret_cast<const std::uint32_t *>(
    kMoviePathTable);
  const auto *audioCues = reinterpret_cast<const std::uint32_t *>(
    kMovieAudioCueTable);
  const auto *loopFlags = reinterpret_cast<const std::uint32_t *>(
    kMovieLoopFlags);
  for (std::size_t index = 0; index < kMoviePathCount; ++index) {
    if (loopFlags[index] != static_cast<std::uint32_t>(
          IsLoopingMovieId(index)) ||
        audioCues[index] > kNoMovieAudioCue) {
      return false;
    }

    const char *prefix = index == kFrontendBackgroundMovie ||
                         index >= kFirstTrackMovie
      ? "D:\\tracks\\"
      : "D:\\ovid\\";
    if (!IsExpectedMoviePath(paths[index], prefix)) {
      return false;
    }
  }

  return *reinterpret_cast<const std::uint32_t *>(
           kMoviePathNullSentinel) == 0 &&
         *reinterpret_cast<const std::uint32_t *>(
           kMovieAudioCueNullSentinel) == 0 &&
         loopFlags[kMoviePathCount] == 0 &&
         nativeMovieId < kMoviePathCount &&
         IsFiniteMovieId(nativeMovieId) &&
         loopFlags[nativeMovieId] == 0;
}

bool HasExpectedHookBytes()
{
  using namespace reburn::b3::ntscu10;
  return reburn::patch::Matches(
           kMovieStart,
           kMovieStartExpected.data(),
           kMovieStartExpected.size()) &&
         reburn::patch::Matches(
           kMovieUpdateCall,
           kMovieUpdateCallExpected.data(),
           kMovieUpdateCallExpected.size()) &&
         reburn::patch::Matches(
           kMovieStop,
           kMovieStopExpected.data(),
           kMovieStopExpected.size());
}

LONG AtomicRead(const volatile std::uint32_t *value)
{
  return InterlockedCompareExchange(
    reinterpret_cast<volatile LONG *>(
      const_cast<volatile std::uint32_t *>(value)),
    0,
    0
  );
}

void AtomicWrite(volatile std::uint32_t *value, std::uint32_t replacement)
{
  InterlockedExchange(
    reinterpret_cast<volatile LONG *>(value),
    static_cast<LONG>(replacement)
  );
}

std::uint32_t NextGeneration()
{
  if (g_control == nullptr) {
    return 0;
  }

  LONG next = InterlockedIncrement(reinterpret_cast<volatile LONG *>(
    &g_control->generation));
  if (next == 0) {
    // Generation zero is the initial idle value. Avoid reusing it after the
    // (practically unreachable) 32-bit wrap so stale host replies cannot be
    // mistaken for a new request.
    InterlockedExchange(reinterpret_cast<volatile LONG *>(
      &g_control->generation), 1);
    next = 1;
  }
  return static_cast<std::uint32_t>(next);
}

void PublishRequestedStatus(std::uint32_t generation)
{
  if (g_control == nullptr) {
    return;
  }

  InterlockedIncrement(reinterpret_cast<volatile LONG *>(
    &g_control->statusSequence)); // odd: response write in progress
  AtomicWrite(&g_control->statusGeneration, generation);
  AtomicWrite(&g_control->lastNativeError, ERROR_SUCCESS);
  g_control->errorText[0] = '\0';
  MemoryBarrier();
  AtomicWrite(
    &g_control->status,
    static_cast<std::uint32_t>(MovieStatus::Requested));
  InterlockedIncrement(reinterpret_cast<volatile LONG *>(
    &g_control->statusSequence)); // even: response is stable
  if (g_statusEvent != nullptr) {
    SetEvent(g_statusEvent);
  }
}

bool ReadStableStatus(MovieStatus &status, std::uint32_t &generation)
{
  if (g_control == nullptr) {
    return false;
  }

  for (int attempt = 0; attempt < 4; ++attempt) {
    const std::uint32_t before = static_cast<std::uint32_t>(AtomicRead(
      &g_control->statusSequence));
    if (before == 0 || (before & 1u) != 0) {
      continue;
    }
    MemoryBarrier();
    generation = static_cast<std::uint32_t>(AtomicRead(
      &g_control->statusGeneration));
    status = static_cast<MovieStatus>(static_cast<std::uint32_t>(AtomicRead(
      &g_control->status)));
    MemoryBarrier();
    const std::uint32_t after = static_cast<std::uint32_t>(AtomicRead(
      &g_control->statusSequence));
    if (before == after && (after & 1u) == 0) {
      return true;
    }
  }
  return false;
}

void *AtomicReadOwnedObject()
{
  return InterlockedCompareExchangePointer(
    reinterpret_cast<PVOID volatile *>(&g_ownedObject),
    nullptr,
    nullptr
  );
}

std::uint32_t ReadOwnerMovieId(const void *owner)
{
  const auto *bytes = static_cast<const std::uint8_t *>(owner);
  return *reinterpret_cast<const std::uint32_t *>(bytes + 0x240);
}

void SetOwnerMovieFlags(
  void *owner,
  std::uint8_t active,
  std::uint8_t complete,
  std::uint32_t state
)
{
  auto *bytes = static_cast<volatile std::uint8_t *>(owner);
  bytes[0x230] = active;
  bytes[0x231] = complete;
  *reinterpret_cast<volatile std::uint32_t *>(bytes + 0x23C) = state;
}

bool CopyLogicalMoviePath(std::uint32_t movieId)
{
  using namespace reburn::b3::ntscu10;
  if (movieId >= kMoviePathCount || g_control == nullptr) {
    return false;
  }

  const auto *paths = reinterpret_cast<const std::uint32_t *>(
    kMoviePathTable);
  const char *source = reinterpret_cast<const char *>(paths[movieId]);
  std::size_t length = 0;
  while (length < reburn::movies::ipc::kLogicalXboxPathCapacity - 1 &&
         source[length] != '\0') {
    g_control->logicalXboxPath[length] = source[length];
    ++length;
  }
  if (source[length] != '\0') {
    return false;
  }
  g_control->logicalXboxPath[length] = '\0';
  for (++length;
       length < reburn::movies::ipc::kLogicalXboxPathCapacity;
       ++length) {
    g_control->logicalXboxPath[length] = '\0';
  }
  return true;
}

int __cdecl HandleMovieStart(void *owner)
{
  using namespace reburn::b3::ntscu10;
  if (owner == nullptr || g_control == nullptr || g_requestEvent == nullptr ||
      ReadOwnerMovieId(owner) != g_nativeMovieId) {
    return 0;
  }

  const auto *loopFlags = reinterpret_cast<const std::uint32_t *>(
    kMovieLoopFlags);
  const std::uint32_t generation = NextGeneration();
  if (generation == 0) {
    SetOwnerMovieFlags(owner, 0, 1, 0x17);
    return 1;
  }

  InterlockedExchangePointer(
    reinterpret_cast<PVOID volatile *>(&g_ownedObject), owner);
  InterlockedExchange(
    &g_ownedGeneration, static_cast<LONG>(generation));

  // Reused movie owners can retain the decoder-subobject completion byte
  // from an earlier playback. Native update bypasses the original decoder,
  // so explicitly re-arm the same state that the original constructor uses.
  static_cast<volatile std::uint8_t *>(owner)[0x1D0 + 0x60] = 0;
  SetOwnerMovieFlags(owner, 0, 0, 0x17);

  // Publish the request with the protocol's odd/even seqlock. The host may
  // wake immediately after SetEvent, so the final increment must happen only
  // after every request field has been written.
  InterlockedIncrement(reinterpret_cast<volatile LONG *>(
    &g_control->requestSequence)); // odd: fields are being written
  AtomicWrite(&g_control->movieId, g_nativeMovieId);
  AtomicWrite(&g_control->loop, loopFlags[g_nativeMovieId]);
  if (!CopyLogicalMoviePath(g_nativeMovieId)) {
    AtomicWrite(&g_control->movieId, reburn::movies::ipc::kInvalidMovieId);
    g_control->logicalXboxPath[0] = '\0';
    MemoryBarrier();
    InterlockedIncrement(reinterpret_cast<volatile LONG *>(
      &g_control->requestSequence)); // even: failed request is stable
    SetOwnerMovieFlags(owner, 0, 1, 0x17);
    return 1;
  }
  MemoryBarrier();
  InterlockedIncrement(reinterpret_cast<volatile LONG *>(
    &g_control->requestSequence)); // even: request is stable
  PublishRequestedStatus(generation);
  if (!SetEvent(g_requestEvent)) {
    SetOwnerMovieFlags(owner, 0, 1, 0x17);
  }
  return 1;
}

int __cdecl HandleMoviePump(void *owner)
{
  if (owner == nullptr || owner != AtomicReadOwnedObject() ||
      ReadOwnerMovieId(owner) != g_nativeMovieId) {
    return 0;
  }

  bool complete = g_control == nullptr ||
                  AtomicRead(&g_control->hostReady) == 0 ||
                  AtomicRead(&g_control->generation) != g_ownedGeneration;
  if (!complete) {
    MovieStatus status = MovieStatus::Offline;
    std::uint32_t statusGeneration = 0;
    if (ReadStableStatus(status, statusGeneration) &&
        statusGeneration == static_cast<std::uint32_t>(g_ownedGeneration)) {
      complete = status == MovieStatus::Offline ||
                 status == MovieStatus::Completed ||
                 status == MovieStatus::Cancelled ||
                 status == MovieStatus::Failed;
    }
  }
  if (complete) {
    auto *movieBytes = static_cast<volatile std::uint8_t *>(owner) + 0x1D0;
    // The original stop path marks the movie subobject at +0x60. The update
    // routine tests this byte before doing any more decode work, so mirror it
    // when the native decoder reaches a terminal state.
    movieBytes[0x60] = 1;
    static_cast<volatile std::uint8_t *>(owner)[0x231] = 1;
  }
  return 1;
}

int __cdecl HandleMovieStop(void *owner)
{
  if (owner == nullptr || owner != AtomicReadOwnedObject() ||
      ReadOwnerMovieId(owner) != g_nativeMovieId) {
    return 0;
  }

  if (g_control != nullptr) {
    InterlockedIncrement(reinterpret_cast<volatile LONG *>(
      &g_control->cancelSequence));
  }
  if (g_cancelEvent != nullptr) {
    SetEvent(g_cancelEvent);
  }
  // The original stop path marks the decoder subobject before it waits for
  // the decoder update routine. The native path has replaced that update call,
  // so mirror the byte explicitly while retaining the outer owner state.
  static_cast<volatile std::uint8_t *>(owner)[0x1D0 + 0x60] = 1;
  SetOwnerMovieFlags(owner, 1, 1, 0x18);
  return 1;
}

#if defined(_MSC_VER) && defined(_M_IX86)

__declspec(naked) void MovieStartHookShim()
{
  __asm {
    pushfd
    pushad
    push esi
    call HandleMovieStart
    add esp, 4
    test eax, eax
    jz original_start
    popad
    popfd
    mov al, 1
    ret

  original_start:
    popad
    popfd
    jmp dword ptr [g_startTrampoline]
  }
}

__declspec(naked) void MoviePumpHookShim()
{
  __asm {
    pushfd
    pushad
    // EDI is the outer movie object at the update call site; ESI is only the
    // decoder subobject used by the original callee.
    push edi
    call HandleMoviePump
    add esp, 4
    test eax, eax
    jz original_pump
    popad
    popfd
    // This shim replaces a direct E8 call. It has no caller arguments to
    // discard; the only temporary argument was removed above with add esp,4.
    ret

  original_pump:
    popad
    popfd
    mov eax, reburn::b3::ntscu10::kMovieUpdateOriginal
    jmp eax
  }
}

__declspec(naked) void MovieStopHookShim()
{
  __asm {
    pushfd
    pushad
    push edi
    call HandleMovieStop
    add esp, 4
    test eax, eax
    jz original_stop
    popad
    popfd
    ret

  original_stop:
    popad
    popfd
    jmp dword ptr [g_stopTrampoline]
  }
}

#else

void MovieStartHookShim() {}
void MoviePumpHookShim() {}
void MovieStopHookShim() {}

#endif

template <std::size_t Size>
bool MakeRelativePatch(
  std::uint8_t opcode,
  std::uintptr_t from,
  std::uintptr_t to,
  std::array<std::uint8_t, Size> &patch
)
{
  static_assert(Size >= 5, "a relative x86 branch requires five bytes");
  const std::int64_t displacement = static_cast<std::int64_t>(to) -
    static_cast<std::int64_t>(from + 5);
  if (displacement < (std::numeric_limits<std::int32_t>::min)() ||
      displacement > (std::numeric_limits<std::int32_t>::max)()) {
    return false;
  }

  patch.fill(0x90);
  patch[0] = opcode;
  const std::int32_t relative = static_cast<std::int32_t>(displacement);
  std::memcpy(patch.data() + 1, &relative, sizeof(relative));
  return true;
}

bool ExchangeMovieCue(
  std::uint32_t expected,
  std::uint32_t replacement
)
{
  using namespace reburn::b3::ntscu10;
  auto *cue = reinterpret_cast<volatile LONG *>(
    kMovieAudioCueTable + g_nativeMovieId * sizeof(std::uint32_t));

  DWORD oldProtection = 0;
  if (!VirtualProtect(
        const_cast<LONG *>(cue),
        sizeof(LONG),
        PAGE_READWRITE,
        &oldProtection)) {
    return false;
  }

  const LONG observed = InterlockedCompareExchange(
    cue,
    static_cast<LONG>(replacement),
    static_cast<LONG>(expected)
  );
  DWORD ignored = 0;
  const bool protectionRestored = VirtualProtect(
    const_cast<LONG *>(cue),
    sizeof(LONG),
    oldProtection,
    &ignored
  ) != FALSE;
  return observed == static_cast<LONG>(expected) && protectionRestored;
}

bool RestoreInstalledPatches(
  bool updateInstalled,
  bool stopInstalled,
  bool startInstalled
)
{
  using namespace reburn::b3::ntscu10;
  bool restored = true;

  if (updateInstalled) {
    std::array<std::uint8_t, kMovieUpdateCallExpected.size()> patched = {};
    restored &= MakeRelativePatch(
      0xE8,
      kMovieUpdateCall,
      reinterpret_cast<std::uintptr_t>(&MoviePumpHookShim),
      patched
    ) && reburn::patch::WriteChecked(
      kMovieUpdateCall,
      patched.data(),
      kMovieUpdateCallExpected.data(),
      patched.size()
    );
  }
  if (stopInstalled) {
    std::array<std::uint8_t, kMovieStopExpected.size()> patched = {};
    restored &= MakeRelativePatch(
      0xE9,
      kMovieStop,
      reinterpret_cast<std::uintptr_t>(&MovieStopHookShim),
      patched
    ) && reburn::patch::WriteChecked(
      kMovieStop,
      patched.data(),
      kMovieStopExpected.data(),
      patched.size()
    );
  }
  if (startInstalled) {
    std::array<std::uint8_t, kMovieStartExpected.size()> patched = {};
    restored &= MakeRelativePatch(
      0xE9,
      kMovieStart,
      reinterpret_cast<std::uintptr_t>(&MovieStartHookShim),
      patched
    ) && reburn::patch::WriteChecked(
      kMovieStart,
      patched.data(),
      kMovieStartExpected.data(),
      patched.size()
    );
  }
  return restored;
}

} // namespace

namespace reburn::b3::movies {

bool InstallNativeMovieHooks()
{
#if !defined(_MSC_VER) || !defined(_M_IX86)
  return false;
#else
  using namespace reburn::b3::ntscu10;

  if (g_control != nullptr || g_startTrampoline != 0 ||
      g_stopTrampoline != 0) {
    return false;
  }

  std::uint32_t nativeMovieId = reburn::movies::ipc::kInvalidMovieId;
  if (!ReadNativeMovieId(nativeMovieId) ||
      !HasExpectedHookBytes() ||
      !HasExpectedMovieTables(nativeMovieId)) {
    return false;
  }

  g_nativeMovieId = nativeMovieId;
  if (!OpenIpcObjects()) {
    g_nativeMovieId = reburn::movies::ipc::kInvalidMovieId;
    return false;
  }

  bool startInstalled = patch::InstallJumpTrampolineChecked(
    kMovieStart,
    kMovieStartExpected.data(),
    kMovieStartExpected.size(),
    reinterpret_cast<std::uintptr_t>(&MovieStartHookShim),
    g_startTrampoline
  );
  bool stopInstalled = false;
  bool updateInstalled = false;
  if (startInstalled) {
    stopInstalled = patch::InstallJumpTrampolineChecked(
      kMovieStop,
      kMovieStopExpected.data(),
      kMovieStopExpected.size(),
      reinterpret_cast<std::uintptr_t>(&MovieStopHookShim),
      g_stopTrampoline
    );
  }
  if (startInstalled && stopInstalled) {
    updateInstalled = patch::WriteRelativeCallChecked(
      kMovieUpdateCall,
      kMovieUpdateCallExpected.data(),
      reinterpret_cast<std::uintptr_t>(&MoviePumpHookShim)
    );
  }

  const std::uint32_t originalCue =
    kMovieAudioCueTableExpected[g_nativeMovieId];
  const bool cueMuted = startInstalled && stopInstalled && updateInstalled &&
    ExchangeMovieCue(originalCue, kNoMovieAudioCue);
  if (cueMuted) {
    return true;
  }

  // A trampoline allocation is intentionally retained if a later step fails;
  // the patch helper does not expose ownership of that executable allocation.
  // Once its entry patch is restored no game thread can reach the allocation.
  const bool patchesRestored = RestoreInstalledPatches(
    updateInstalled, stopInstalled, startInstalled);
  bool cueRestored = true;
  const auto *cue = reinterpret_cast<const std::uint32_t *>(
    kMovieAudioCueTable);
  if (cue[g_nativeMovieId] == kNoMovieAudioCue &&
      originalCue != kNoMovieAudioCue) {
    cueRestored = ExchangeMovieCue(kNoMovieAudioCue, originalCue);
  }

  if (patchesRestored && cueRestored) {
    CloseIpcObjects();
    g_startTrampoline = 0;
    g_stopTrampoline = 0;
    g_nativeMovieId = reburn::movies::ipc::kInvalidMovieId;
  }
  return false;
#endif
}

} // namespace reburn::b3::movies
