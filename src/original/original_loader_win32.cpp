#define WIN32_LEAN_AND_MEAN
#include <Windows.h>

#pragma code_seg(".zcode")
#pragma const_seg(".zconst")

// The PE loader reserves this uninitialized section before Windows chooses an
// address for its NLS mappings. Once reburn3host.dll is running, the original
// XBE may overwrite this entire low image and control never returns here.
constexpr SIZE_T kGuestPlaceholderSize = 128U * 1024U * 1024U;
#pragma bss_seg(".arena")
unsigned char g_guestVirtualMemoryPlaceholder[kGuestPlaceholderSize];
// Avoid the deliberately small no-CRT startup stack for long Unicode paths.
wchar_t g_hostDllPath[32768];
#pragma bss_seg()
#pragma comment(linker, "/SECTION:.arena,ERW")

namespace {

void OutputLoaderMessage(const char *message)
{
  OutputDebugStringA(message);
  const HANDLE output = GetStdHandle(STD_ERROR_HANDLE);
  if (output == nullptr || output == INVALID_HANDLE_VALUE) {
    return;
  }
  DWORD length = 0;
  while (message[length] != '\0') {
    ++length;
  }
  DWORD written = 0;
  WriteFile(output, message, length, &written, nullptr);
}

} // namespace

extern "C" DWORD CALLBACK ReburnRawMain()
{
  // Keep the BSS reservation even under whole-program optimization.
  g_guestVirtualMemoryPlaceholder[0] = 0;

  const DWORD length = GetModuleFileNameW(nullptr, g_hostDllPath, 32768);
  if (length == 0 || length >= 32768) {
    OutputLoaderMessage("Could not locate the Reburn executable directory.\r\n");
    return ERROR_BAD_PATHNAME;
  }
  DWORD directoryEnd = length;
  while (directoryEnd != 0 && g_hostDllPath[directoryEnd - 1] != L'\\') {
    --directoryEnd;
  }
  constexpr wchar_t dllName[] = L"reburn3host.dll";
  if (directoryEnd == 0 || directoryEnd + sizeof(dllName) / sizeof(wchar_t) > 32768) {
    return ERROR_BAD_PATHNAME;
  }
  for (DWORD index = 0; index < sizeof(dllName) / sizeof(wchar_t); ++index) {
    g_hostDllPath[directoryEnd + index] = dllName[index];
  }
  const HMODULE host = LoadLibraryW(g_hostDllPath);
  if (host == nullptr) {
    OutputLoaderMessage(
      "Reburn 3 could not load reburn3host.dll beside reburn3.exe.\r\n");
    return ERROR_MOD_NOT_FOUND;
  }

  using HostMain = DWORD (WINAPI *)(void);
  const auto mainFunction = reinterpret_cast<HostMain>(
    GetProcAddress(host, "ReburnHostMain"));
  if (mainFunction == nullptr) {
    OutputLoaderMessage(
      "Reburn 3 host DLL does not export ReburnHostMain.\r\n");
    return ERROR_PROC_NOT_FOUND;
  }

  // ReburnHostMain terminates the process. Returning would be unsafe after the
  // host maps the XBE over this loader's low code and data.
  return mainFunction();
}
