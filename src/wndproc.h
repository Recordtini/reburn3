#include <Windows.h>

#include <filesystem>
#include <string>

#define DWSTYLE_WINDOWED WS_OVERLAPPEDWINDOW
#define DWSTYLE_FULLSCREEN WS_POPUP

LRESULT WINAPI MainWndProc(HWND hWnd, UINT uMsg, WPARAM wParam, LPARAM lParam);

bool InitializeNativeMovieHost(
  const std::filesystem::path& gameRoot,
  const std::filesystem::path& ffmpegExecutable,
  std::string& error
);
void ShutdownNativeMovieHost() noexcept;
