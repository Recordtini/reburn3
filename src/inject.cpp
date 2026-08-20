#include "inject.h"

#include <array>
#include <cstring>
#include <stdio.h>

#include "cxbx/cxbxbinding.h"
#include "game/burnout3_addresses.h"
#include "game/movie_hooks_x86.h"
#include "game/movie_redirect.h"
#if REBURN_REPLACE_GRAPHICS_MANAGER
#include "game/cb3graphicsmanager.h"
#endif
#include "patch.h"

namespace {

struct BootPatchSite {
  uintptr_t address;
  const uint8_t *expected;
  size_t size;
};

constexpr std::array<BootPatchSite, 6> kBootPatchSites = {{
  {reburn::b3::ntscu10::kBootPatch0,
   reburn::b3::ntscu10::kBootPatch0Expected.data(),
   reburn::b3::ntscu10::kBootPatch0Expected.size()},
  {reburn::b3::ntscu10::kBootPatch1,
   reburn::b3::ntscu10::kBootPatch1Expected.data(),
   reburn::b3::ntscu10::kBootPatch1Expected.size()},
  {reburn::b3::ntscu10::kBootPatch2,
   reburn::b3::ntscu10::kBootPatch2Expected.data(),
   reburn::b3::ntscu10::kBootPatch2Expected.size()},
  {reburn::b3::ntscu10::kBootPatch3,
   reburn::b3::ntscu10::kBootPatch3Expected.data(),
   reburn::b3::ntscu10::kBootPatch3Expected.size()},
  {reburn::b3::ntscu10::kBootPatch4,
   reburn::b3::ntscu10::kBootPatch4Expected.data(),
   reburn::b3::ntscu10::kBootPatch4Expected.size()},
  {reburn::b3::ntscu10::kBootPatch5,
   reburn::b3::ntscu10::kBootPatch5Expected.data(),
   reburn::b3::ntscu10::kBootPatch5Expected.size()},
}};

bool IsSupportedProfileRequested()
{
  constexpr char variable[] = "REBURN_XBE_PROFILE";
  constexpr char supported[] = "burnout3-ntscu-1.0";
  char value[32] = {};
  const DWORD length = GetEnvironmentVariableA(
    variable,
    value,
    static_cast<DWORD>(sizeof(value))
  );
  return length == sizeof(supported) - 1 &&
         strcmp(value, supported) == 0;
}

bool HasExpectedBootPatchSites()
{
  for (const BootPatchSite &site : kBootPatchSites) {
    if (!reburn::patch::Matches(site.address, site.expected, site.size)) {
      return false;
    }
  }
  return true;
}

bool InstallBootPatches()
{
  if (!HasExpectedBootPatchSites()) {
    return false;
  }

  size_t installed = 0;
  for (; installed < kBootPatchSites.size(); ++installed) {
    const BootPatchSite &site = kBootPatchSites[installed];
    if (!reburn::patch::WriteNopsChecked(
          site.address, site.expected, site.size)) {
      // Write() can report a protection-restore failure after the bytes were
      // copied, so include the current site in the best-effort rollback.
      reburn::patch::RestoreNopsChecked(
        site.address, site.expected, site.size);
      while (installed > 0) {
        --installed;
        const BootPatchSite &previous = kBootPatchSites[installed];
        reburn::patch::RestoreNopsChecked(
          previous.address, previous.expected, previous.size);
      }
      return false;
    }
  }
  return true;
}

} // namespace

void Inject()
{
  // Novelty hack to replace the loading screen text
  /*const wchar_t *msg = L"WELCOME TO REBURN";
  WriteMemory(0x2f845, &msg, sizeof(const wchar_t *));
  WriteMemory(0x2f87A, &msg, sizeof(const wchar_t *));*/

  if (!IsSupportedProfileRequested() || !HasExpectedBootPatchSites()) {
    OutputDebugStringA(
      "[Reburn] Unsupported XBE profile; no patches were installed\n"
    );
    return;
  }

  // Fix initial graphics and crashes. The write set is rolled back if any
  // individual site unexpectedly becomes unwritable.
  bool patched = InstallBootPatches();

  if (patched) {
    switch (reburn::b3::movies::RequestedRedirectMode()) {
    case reburn::b3::movies::RedirectMode::Short:
      patched = reburn::b3::movies::InstallShortMovieRedirect();
      break;
    case reburn::b3::movies::RedirectMode::Native:
      patched = reburn::b3::movies::InstallNativeMovieHooks();
      break;
    case reburn::b3::movies::RedirectMode::Original:
      break;
    }
  }

  // Display sizing is launcher-owned. The historical 0x1dd670/0x1dd6b8
  // writes are intentionally not used: they were unguarded guesses against
  // the XBE's display path and could desynchronize the game's timing state.

#if REBURN_REPLACE_GRAPHICS_MANAGER
  if (patched) {
    using namespace reburn::b3::ntscu10;
    void (CB3GraphicsManager::* pFunc)() = &CB3GraphicsManager::ConstructLTCG;
    patched = reburn::patch::WriteRelativeJump(
      kGraphicsManagerConstruct,
      reinterpret_cast<uintptr_t>((void *&) pFunc)
    );
  }
#endif

  //void (CB3GraphicsManager::* pFunc)() = &CB3GraphicsManager::OpenRenderWare;
  //WriteJmpRet(0x0003d690, (size_t) (void*&) pFunc);

  OutputDebugStringA(patched
    ? "[Reburn] Burnout 3 hooks installed\n"
    : "[Reburn] One or more Burnout 3 hooks failed\n");
}

extern "C" DWORD WINAPI ReburnInitialize(LPVOID)
{
  static volatile LONG initialized = 0;
  if (InterlockedCompareExchange(&initialized, 1, 0) != 0) {
    return ERROR_ALREADY_INITIALIZED;
  }

  Inject();
  return ERROR_SUCCESS;
}
