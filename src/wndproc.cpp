#include "wndproc.h"

#include <shlwapi.h>
#include <stdio.h>

#include "cxbx/cxbxbinding.h"
#include "define.h"
#include "inject.h"
#include "movies/movie_host.h"
#include "movies/movie_overlay.h"

HWND childHwnd = NULL;

namespace {

constexpr DWORD kRemoteInitializationTimeoutMs = 10000;

reburn::movies::MovieHost g_movieHost;
reburn::movies::MovieOverlay g_movieOverlay;

void LayoutCxbxChild(HWND parentWindow) noexcept
{
  if (!IsWindow(parentWindow) || !IsWindow(childHwnd) ||
      GetParent(childHwnd) != parentWindow) {
    return;
  }

  RECT client = {};
  if (!GetClientRect(parentWindow, &client)) {
    return;
  }

  const reburn::core::display::IntRect destination =
    reburn::core::display::ComputeAspectFitRect(
      client.right - client.left,
      client.bottom - client.top,
      g_displayConfig.aspect
    );
  if (destination.width() <= 0 || destination.height() <= 0) {
    return;
  }

  MoveWindow(
    childHwnd,
    destination.left,
    destination.top,
    destination.width(),
    destination.height(),
    FALSE
  );
  if (g_movieOverlay.IsCreated()) {
    g_movieOverlay.ResizeToCxbxChild();
    g_movieOverlay.ReassertZOrder();
  }
}

bool InjectReburnDll(HANDLE process, const wchar_t *dllName)
{
  const size_t dllNameBytes = (wcslen(dllName) + 1) * sizeof(wchar_t);
  void *remoteName = VirtualAllocEx(
    process,
    nullptr,
    dllNameBytes,
    MEM_RESERVE | MEM_COMMIT,
    PAGE_READWRITE
  );
  if (remoteName == nullptr || !WriteProcessMemory(
        process, remoteName, dllName, dllNameBytes, nullptr)) {
    if (remoteName != nullptr) {
      VirtualFreeEx(process, remoteName, 0, MEM_RELEASE);
    }
    return false;
  }

  auto loadLibrary = reinterpret_cast<LPTHREAD_START_ROUTINE>(
    GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "LoadLibraryW")
  );
  HANDLE loadThread = CreateRemoteThread(
    process, nullptr, 0, loadLibrary, remoteName, 0, nullptr);
  if (loadThread == nullptr) {
    VirtualFreeEx(process, remoteName, 0, MEM_RELEASE);
    return false;
  }

  const DWORD loadWait = WaitForSingleObject(
    loadThread, kRemoteInitializationTimeoutMs);
  DWORD remoteModule = 0;
  const bool loaded = loadWait == WAIT_OBJECT_0 &&
    GetExitCodeThread(loadThread, &remoteModule) && remoteModule != 0;
  CloseHandle(loadThread);
  VirtualFreeEx(process, remoteName, 0, MEM_RELEASE);
  if (!loaded) {
    return false;
  }

  HMODULE localModule = LoadLibraryExW(
    dllName, nullptr, DONT_RESOLVE_DLL_REFERENCES);
  if (localModule == nullptr) {
    return false;
  }
  const FARPROC localInitialize = GetProcAddress(
    localModule, "ReburnInitialize");
  if (localInitialize == nullptr) {
    FreeLibrary(localModule);
    return false;
  }

  const uintptr_t initializeOffset =
    reinterpret_cast<uintptr_t>(localInitialize) -
    reinterpret_cast<uintptr_t>(localModule);
  FreeLibrary(localModule);
  auto remoteInitialize = reinterpret_cast<LPTHREAD_START_ROUTINE>(
    static_cast<uintptr_t>(remoteModule) + initializeOffset
  );

  HANDLE initializeThread = CreateRemoteThread(
    process, nullptr, 0, remoteInitialize, nullptr, 0, nullptr);
  if (initializeThread == nullptr) {
    return false;
  }
  const DWORD initializeWait = WaitForSingleObject(
    initializeThread, kRemoteInitializationTimeoutMs);
  CloseHandle(initializeThread);
  return initializeWait == WAIT_OBJECT_0;
}

} // namespace

bool InitializeNativeMovieHost(
  const std::filesystem::path& gameRoot,
  const std::filesystem::path& ffmpegExecutable,
  std::string& error
)
{
  return g_movieHost.Initialize(
    gameRoot, ffmpegExecutable, g_windowHandle, error);
}

void ShutdownNativeMovieHost() noexcept
{
  g_movieHost.Shutdown();
  if (g_movieOverlay.IsCreated()) {
    g_movieOverlay.Destroy();
  }
  childHwnd = nullptr;
}

void toggleFullScreen(HWND hWnd)
{
  static RECT storedRect;
  static bool haveStoredRect = false;
  const LONG_PTR style = GetWindowLongPtr(hWnd, GWL_STYLE);
  if ((style & WS_POPUP) != 0) {
    // Restore the exact windowed rectangle if one was captured. If the
    // launcher started directly in fullscreen there is no prior rectangle;
    // fall back to the configured client size and let Windows frame it.
    SetWindowLongPtr(hWnd, GWL_STYLE, DWSTYLE_WINDOWED);
    if (haveStoredRect) {
      SetWindowPos(
        hWnd,
        NULL,
        storedRect.left,
        storedRect.top,
        storedRect.right - storedRect.left,
        storedRect.bottom - storedRect.top,
        SWP_FRAMECHANGED
      );
    } else {
      RECT desired = {
        0,
        0,
        static_cast<LONG>(g_displayConfig.width),
        static_cast<LONG>(g_displayConfig.height)
      };
      AdjustWindowRect(&desired, DWSTYLE_WINDOWED, FALSE);
      const int desiredWidth = desired.right - desired.left;
      const int desiredHeight = desired.bottom - desired.top;
      int desiredLeft = CW_USEDEFAULT;
      int desiredTop = CW_USEDEFAULT;
      MONITORINFO monitor = {sizeof(monitor)};
      if (GetMonitorInfo(
            MonitorFromWindow(hWnd, MONITOR_DEFAULTTONEAREST), &monitor)) {
        desiredLeft = monitor.rcWork.left +
          ((monitor.rcWork.right - monitor.rcWork.left) - desiredWidth) / 2;
        desiredTop = monitor.rcWork.top +
          ((monitor.rcWork.bottom - monitor.rcWork.top) - desiredHeight) / 2;
      }
      SetWindowPos(
        hWnd,
        NULL,
        desiredLeft,
        desiredTop,
        desiredWidth,
        desiredHeight,
        SWP_FRAMECHANGED
      );
    }
    ShowWindow(hWnd, SW_RESTORE);
    g_displayConfig.fullscreen = false;
  } else {
    GetWindowRect(hWnd, &storedRect);
    haveStoredRect = true;
    MONITORINFO monitor = {sizeof(monitor)};
    if (GetMonitorInfo(
          MonitorFromWindow(hWnd, MONITOR_DEFAULTTONEAREST), &monitor)) {
      SetWindowLongPtr(hWnd, GWL_STYLE, DWSTYLE_FULLSCREEN);
      SetWindowPos(
        hWnd,
        HWND_TOP,
        monitor.rcMonitor.left,
        monitor.rcMonitor.top,
        monitor.rcMonitor.right - monitor.rcMonitor.left,
        monitor.rcMonitor.bottom - monitor.rcMonitor.top,
        SWP_FRAMECHANGED | SWP_NOACTIVATE
      );
      ShowWindow(hWnd, SW_SHOWNOACTIVATE);
      g_displayConfig.fullscreen = true;
    }
  }
  LayoutCxbxChild(hWnd);
}

LRESULT WINAPI MainWndProc(HWND hWnd, UINT uMsg, WPARAM wParam, LPARAM lParam)
{
  switch (uMsg) {
  case reburn::movies::MovieHost::kOverlayVisibilityMessage:
    g_movieHost.HandleUiMessage(wParam);
    return 0;

  case WM_CLOSE:
    PostMessage(NULL, WM_QUIT, wParam, lParam);
    return 0;
  case WM_PARENTNOTIFY:
    switch(LOWORD(wParam)) {
    case WM_CREATE:
    {
      const HWND createdChild = reinterpret_cast<HWND>(lParam);
      DWORD childProcessId = 0;
      GetWindowThreadProcessId(createdChild, &childProcessId);
      if (g_cxbxHandle != nullptr &&
          childProcessId == GetProcessId(g_cxbxHandle)) {
        childHwnd = createdChild;
        LayoutCxbxChild(hWnd);
        if (g_movieHost.IsInitialized() && !g_movieOverlay.IsCreated() &&
            g_movieOverlay.Create(hWnd, childHwnd)) {
          g_movieOverlay.Hide();
          g_movieHost.AttachOverlay(&g_movieOverlay);
        }
      }
      return 0;
    }
    case WM_DESTROY:
      if (reinterpret_cast<HWND>(lParam) == childHwnd) {
        childHwnd = nullptr;
        PostMessage(NULL, WM_QUIT, wParam, lParam);
      }
      return 0;
    case WM_COMMAND:
      switch (HIWORD(wParam)) {
      case CXBX_ID_GUI_STATUS_KRNL_IS_READY:
        // Cxbx expects a signal from the GUI after sending this message
        CxbxrSignalReady();
        break;
      case CXBX_ID_GUI_STATUS_LLE_FLAGS:
        // We don't actually handle this message, but once we get it, we know
        // the XBE has been mapped into memory, so we take the opportunity to
        // inject our own code.
        wchar_t dllName[MAX_PATH] = {};
        GetModuleFileNameW(GetModuleHandle(nullptr), dllName, MAX_PATH);
        PathRemoveFileSpecW(dllName);
        PathAppendW(dllName, L"reburn3inject.dll");

        OutputDebugStringA(InjectReburnDll(g_cxbxHandle, dllName)
          ? "[Reburn] Injection initialization completed\n"
          : "[Reburn] Injection initialization failed\n");
        return 0;
      }
      break;
    }
    break;
  case WM_SIZE:
  {
    LayoutCxbxChild(hWnd);
    break;
  }
  case WM_KEYDOWN:
    if (wParam == VK_F11) {
      toggleFullScreen(hWnd);
    }
    break;
  case WM_SYSKEYDOWN:
    if ((HIWORD(lParam) & KF_ALTDOWN) && wParam == VK_RETURN) {
      toggleFullScreen(hWnd);
    }
    break;
  }

  return DefWindowProc(hWnd, uMsg, wParam, lParam);
}
