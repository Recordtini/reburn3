#include <stdio.h>
#include <tchar.h>
#include <windows.h>

#include <filesystem>
#include <string>
#include <vector>

#include "cxbx/cxbxbinding.h"
#include "core/display/display_config.h"
#include "define.h"
#include "game/launch_preflight.h"
#include "memory.h"
#include "res/resource.h"
#include "wndproc.h"

#if defined(_WIN64)
#error Reburn 3 must be compiled in 32-bit mode
#endif

namespace {

std::string ReadEnvironmentValue(const char *name)
{
  const DWORD required = GetEnvironmentVariableA(name, nullptr, 0);
  if (required == 0) {
    return {};
  }

  std::vector<char> buffer(static_cast<std::size_t>(required) + 1, '\0');
  const DWORD copied = GetEnvironmentVariableA(
    name, buffer.data(), static_cast<DWORD>(buffer.size()));
  if (copied == 0 || copied >= buffer.size()) {
    return {};
  }
  return std::string(buffer.data(), copied);
}

bool ReadDisplayConfiguration(
  reburn::core::display::DisplayConfig &configuration,
  std::string &error
)
{
  const auto result = reburn::core::display::ParseDisplayConfig({
    ReadEnvironmentValue("REBURN_WIDTH"),
    ReadEnvironmentValue("REBURN_HEIGHT"),
    ReadEnvironmentValue("REBURN_FULLSCREEN"),
    ReadEnvironmentValue("REBURN_ASPECT"),
    ReadEnvironmentValue("REBURN_VSYNC"),
    ReadEnvironmentValue("REBURN_FPS_CAP"),
  });
  if (!result) {
    error = result.error;
    return false;
  }
  configuration = result.config;
  return true;
}

} // namespace

int WINAPI WinMain(
  HINSTANCE hInstance,
  HINSTANCE hPrevInstance,
  LPSTR     lpCmdLine,
  int       nShowCmd
)
{
  /*if (MEMORY_BUFFER != (LPVOID) 0x11000) {
    MessageBox(0, TEXT("Memory buffer has been compiled to the wrong offset."), 0, 0);
    return 0;
  }*/

  TCHAR xbePath[MAX_PATH];
  TCHAR cxbxPath[MAX_PATH];

  xbePath[0] = 0;
  cxbxPath[0] = 0;

  const HKEY rootKey = HKEY_CURRENT_USER;
  const TCHAR *regKey = TEXT("Software\\Reburn\\Reburn 3");
  const TCHAR *xbeKey = TEXT("xbepath");
  const TCHAR *cxbxKey = TEXT("cxbxpath");

  HKEY hKey;
  LSTATUS result = RegOpenKey(rootKey, regKey, &hKey);
  if (result == ERROR_SUCCESS) {
    DWORD sz;
    sz = MAX_PATH;
    RegQueryValueEx(hKey, xbeKey, NULL, NULL, (BYTE *) xbePath, &sz);
    sz = MAX_PATH;
    RegQueryValueEx(hKey, cxbxKey, NULL, NULL, (BYTE *) cxbxPath, &sz);
  } else {
    if (result == ERROR_FILE_NOT_FOUND) {
      result = RegCreateKey(rootKey, regKey, &hKey);
    }
  }

  OPENFILENAME ofn;
  ZeroMemory(&ofn, sizeof(ofn));
  ofn.lStructSize = sizeof(ofn);
  ofn.nMaxFile = MAX_PATH;

  if (xbePath[0] == 0 || GetFileAttributes(xbePath) == INVALID_FILE_ATTRIBUTES) {
    ofn.lpstrFilter = TEXT("default.xbe\0default.xbe\0");
    ofn.lpstrFile = xbePath;
    ofn.lpstrTitle = TEXT("Where is Burnout 3 located?");

    if (!GetOpenFileName(&ofn)) {
      return 0;
    }

    if (result == ERROR_SUCCESS) {
      RegSetValueEx(hKey, xbeKey, NULL, REG_SZ, (const BYTE *) xbePath, (_tcslen(xbePath) + 1) * sizeof(TCHAR));
    }
  }

  if (cxbxPath[0] == 0 || GetFileAttributes(cxbxPath) == INVALID_FILE_ATTRIBUTES) {
    ofn.lpstrFilter = TEXT("cxbxr-ldr.exe\0cxbxr-ldr.exe\0");
    ofn.lpstrFile = cxbxPath;
    ofn.lpstrTitle = TEXT("Where is Cxbx located?");

    if (!GetOpenFileName(&ofn)) {
      return 0;
    }

    if (result == ERROR_SUCCESS) {
      RegSetValueEx(hKey, cxbxKey, NULL, REG_SZ, (const BYTE *) cxbxPath, (_tcslen(cxbxPath) + 1) * sizeof(TCHAR));
    }
  }

  if (result == ERROR_SUCCESS) {
    RegCloseKey(hKey);
  }

  reburn::core::display::DisplayConfig displayConfig;
  std::string displayError;
  if (!ReadDisplayConfiguration(displayConfig, displayError)) {
    MessageBoxA(
      nullptr,
      displayError.c_str(),
      "Reburn 3 display configuration is invalid",
      MB_OK | MB_ICONERROR
    );
    return 0;
  }
  g_displayConfig = displayConfig;

  reburn::b3::LaunchPreflightSummary preflight;
  std::string preflightError;
  if (!reburn::b3::PrepareLaunch(
        std::filesystem::path(xbePath),
        preflight,
        preflightError)) {
    MessageBoxA(
      nullptr,
      preflightError.c_str(),
      "Reburn 3 could not validate the game install",
      MB_OK | MB_ICONERROR
    );
    return 0;
  }

  char preflightMessage[256] = {};
  sprintf_s(
    preflightMessage,
    "[Reburn] Native asset preflight: %zu live assets, %zu movies, "
    "%zu excluded local files, movie mode %s, fallback %u ms\n",
    preflight.liveAssetCount,
    preflight.movieCount,
    preflight.excludedAssetCount,
    preflight.movieMode.c_str(),
    preflight.fallbackDurationMs
  );
  OutputDebugStringA(preflightMessage);

  char displayMessage[256] = {};
  sprintf_s(
    displayMessage,
    "[Reburn] PC display profile: %ux%u, %s, aspect %s, vsync %s, FPS cap %u%s\n",
    g_displayConfig.width,
    g_displayConfig.height,
    g_displayConfig.fullscreen ? "fullscreen" : "windowed",
    g_displayConfig.aspect == reburn::core::display::AspectMode::FourByThree
      ? "4:3"
      : g_displayConfig.aspect ==
          reburn::core::display::AspectMode::SixteenByNine
        ? "16:9"
        : "stretch",
    g_displayConfig.vsync ? "on" : "off",
    g_displayConfig.fpsCap,
    g_displayConfig.fpsCap == 0 ? " (backend default)" : ""
  );
  OutputDebugStringA(displayMessage);

  const TCHAR *CLASS_NAME = TEXT("mainWnd");

  WNDCLASS wndclass;
  ZeroMemory(&wndclass, sizeof(WNDCLASS));
  wndclass.hInstance = hInstance;
  wndclass.hbrBackground = (HBRUSH) GetStockObject(BLACK_BRUSH);
  wndclass.lpszClassName = CLASS_NAME;
  wndclass.lpfnWndProc = MainWndProc;
  wndclass.hIcon = LoadIcon(hInstance, MAKEINTRESOURCE(IDI_ICON1));
  RegisterClass(&wndclass);

  DWORD dwStyle = g_displayConfig.fullscreen
    ? DWSTYLE_FULLSCREEN
    : DWSTYLE_WINDOWED;

  if (g_displayConfig.fullscreen) {
    dwStyle = DWSTYLE_FULLSCREEN;
    nShowCmd = SW_SHOWMAXIMIZED;
  }

  RECT wndrect = {
    0,
    0,
    static_cast<LONG>(g_displayConfig.width),
    static_cast<LONG>(g_displayConfig.height)
  };
  AdjustWindowRect(&wndrect, dwStyle, false);

  g_windowHandle = CreateWindow(CLASS_NAME, TEXT("Reburn 3: Takedown"), dwStyle,
                          CW_USEDEFAULT, CW_USEDEFAULT,
                          wndrect.right - wndrect.left, wndrect.bottom - wndrect.top,
                          NULL, NULL, hInstance, NULL);
  if (g_windowHandle == NULL) {
    MessageBox(0, TEXT("Failed to create window"), 0, 0);
    return 0;
  }

  ShowWindow(g_windowHandle, nShowCmd);

  if (preflight.movieMode == "native") {
    std::string movieHostError;
    if (!InitializeNativeMovieHost(
          std::filesystem::path(xbePath).parent_path(),
          preflight.ffmpegPath,
          movieHostError)) {
      MessageBoxA(
        g_windowHandle,
        movieHostError.c_str(),
        "Reburn 3 could not start the native movie host",
        MB_OK | MB_ICONERROR
      );
      DestroyWindow(g_windowHandle);
      return 0;
    }
  }

  if (!CxbxrExec(g_windowHandle, cxbxPath, xbePath)) {
    ShutdownNativeMovieHost();
    return 0;
  }

  MSG msg;
  bool quit = false;
  while (!quit) {
    while (PeekMessage(&msg, NULL, 0, 0, PM_REMOVE)) {
      if (msg.message == WM_QUIT) {
        quit = true;
        break;
      }

      TranslateMessage(&msg);
      DispatchMessage(&msg);
    }

    WaitMessage();
  }

  ShutdownNativeMovieHost();
  DestroyWindow(g_windowHandle);

  return msg.wParam;
}
