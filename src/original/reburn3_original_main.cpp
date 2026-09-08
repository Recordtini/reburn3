#include <Windows.h>
#include <commdlg.h>
#include <shellapi.h>

#include <array>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "guest_image_win32.h"
#include "kernel_thunks_win32.h"
#include "burnout3_kernel_manifest.h"
#include "burnout3_renderware_profile.h"
#include "../xbe/xbe_image.h"

namespace {

namespace fs = std::filesystem;

constexpr std::uint64_t kExpectedFileSize = 4308992ULL;
constexpr std::uint32_t kExpectedTitleId = 0x4541005BU;
constexpr std::uint32_t kExpectedEntryPoint = 0x001D2807U;
constexpr std::uint32_t kExpectedKernelThunkAddress = 0x0036B7C0U;
constexpr std::uint32_t kExpectedImageSize = 7766528U;
constexpr std::size_t kExpectedSectionCount = 17;
constexpr std::size_t kExpectedKernelImportCount = 147;
constexpr std::uint32_t kExpectedBootstrapReturn = 0x001D18EFU;
constexpr std::uint32_t kExpectedBootstrapStart = 0x001D2793U;
constexpr std::uint32_t kExpectedBootstrapSystemRoutine = 0x001D1818U;
constexpr std::string_view kExpectedSha256 =
  "9f497acd82adb8edfb72cc31aeeb35010b45d32b13a3f1fc6540717ff24d13f9";

enum class RunMode {
  VerifyOnly,
  PrepareOnly,
  ExecuteToThreadBootstrap,
  ExecuteSystemThreadToBoundary,
};

struct Options {
  std::optional<fs::path> xbe;
  std::optional<fs::path> gameRoot;
  RunMode mode = RunMode::VerifyOnly;
  bool showHelp = false;
};

void PrintUsage()
{
  std::cout
    << "Reburn 3 original-code execution milestone\n\n"
    << "Usage:\n"
    << "  reburn3.exe [--xbe <default.xbe> | --game-root <folder>] [mode]\n\n"
    << "Modes (default is safe verification):\n"
    << "  --verify-only                         Parse and verify; execute nothing\n"
    << "  --prepare                             Map the XBE and strict thunks; execute nothing\n"
    << "  --execute-entry-to-thread-bootstrap   Run original bytes only to the first\n"
    << "                                        PsCreateSystemThreadEx request\n\n"
    << "  --execute-system-thread-to-boundary   Then run original TLS setup to its\n"
    << "                                        first unsupported kernel call\n\n"
    << "Path discovery without a command-line path:\n"
    << "  [game] root=... in reburn3.ini beside the EXE, then\n"
    << "  REBURN_GAME_ROOT, then a default.xbe file picker.\n";
}

bool ParseOptions(int argc, wchar_t **argv, Options &options, std::string &error)
{
  bool modeWasSet = false;
  for (int index = 1; index < argc; ++index) {
    const std::wstring_view argument(argv[index]);
    if (argument == L"--help" || argument == L"-h" || argument == L"/?") {
      options.showHelp = true;
    } else if (argument == L"--xbe" || argument == L"--game-root") {
      if (index + 1 >= argc) {
        error = "path option is missing its value";
        return false;
      }
      fs::path value(argv[++index]);
      if (value.empty()) {
        error = "path option cannot be empty";
        return false;
      }
      if (argument == L"--xbe") {
        options.xbe = std::move(value);
      } else {
        options.gameRoot = std::move(value);
      }
    } else if (argument == L"--verify-only" || argument == L"--prepare" ||
               argument == L"--execute-entry-to-thread-bootstrap" ||
               argument == L"--execute-system-thread-to-boundary") {
      if (modeWasSet) {
        error = "choose exactly one execution mode";
        return false;
      }
      modeWasSet = true;
      if (argument == L"--prepare") {
        options.mode = RunMode::PrepareOnly;
      } else if (argument == L"--execute-entry-to-thread-bootstrap") {
        options.mode = RunMode::ExecuteToThreadBootstrap;
      } else if (argument == L"--execute-system-thread-to-boundary") {
        options.mode = RunMode::ExecuteSystemThreadToBoundary;
      } else {
        options.mode = RunMode::VerifyOnly;
      }
    } else {
      error = "unknown argument; use --help for the supported interface";
      return false;
    }
  }

  if (options.xbe.has_value() && options.gameRoot.has_value()) {
    error = "--xbe and --game-root are mutually exclusive";
    return false;
  }
  return true;
}

fs::path ExecutableDirectory()
{
  std::vector<wchar_t> buffer(32768, L'\0');
  const DWORD length = GetModuleFileNameW(
    nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
  if (length == 0 || length >= buffer.size()) {
    return {};
  }
  return fs::path(std::wstring(buffer.data(), length)).parent_path();
}

std::optional<fs::path> RootFromIni()
{
  const fs::path directory = ExecutableDirectory();
  if (directory.empty()) {
    return std::nullopt;
  }
  const fs::path ini = directory / L"reburn3.ini";
  if (!fs::is_regular_file(ini)) {
    return std::nullopt;
  }

  std::array<wchar_t, 32768> value = {};
  const DWORD length = GetPrivateProfileStringW(
    L"game",
    L"root",
    L"",
    value.data(),
    static_cast<DWORD>(value.size()),
    ini.c_str());
  if (length == 0 || length >= value.size() - 1) {
    return std::nullopt;
  }
  return fs::path(std::wstring(value.data(), length));
}

std::optional<fs::path> RootFromEnvironment()
{
  const DWORD required = GetEnvironmentVariableW(
    L"REBURN_GAME_ROOT", nullptr, 0);
  if (required <= 1) {
    return std::nullopt;
  }
  std::vector<wchar_t> value(required, L'\0');
  const DWORD length = GetEnvironmentVariableW(
    L"REBURN_GAME_ROOT", value.data(), required);
  if (length == 0 || length >= required) {
    return std::nullopt;
  }
  return fs::path(std::wstring(value.data(), length));
}

std::optional<fs::path> PickXbe()
{
  std::array<wchar_t, 32768> file = {};
  OPENFILENAMEW dialog = {};
  dialog.lStructSize = sizeof(dialog);
  dialog.lpstrFilter = L"Burnout 3 default.xbe\0default.xbe\0Xbox executables\0*.xbe\0";
  dialog.lpstrFile = file.data();
  dialog.nMaxFile = static_cast<DWORD>(file.size());
  dialog.lpstrTitle = L"Select your original Burnout 3 default.xbe";
  dialog.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST |
                 OFN_DONTADDTORECENT | OFN_NOCHANGEDIR;
  if (!GetOpenFileNameW(&dialog)) {
    return std::nullopt;
  }
  return fs::path(file.data());
}

std::optional<fs::path> XbeFromGameRoot(const fs::path &root)
{
  const fs::path direct = root / L"default.xbe";
  if (fs::is_regular_file(direct)) {
    return direct;
  }
  const fs::path xbox = root / L"XBOX" / L"default.xbe";
  if (fs::is_regular_file(xbox)) {
    return xbox;
  }
  return std::nullopt;
}

std::optional<fs::path> ResolveXbePath(const Options &options)
{
  if (options.xbe.has_value()) {
    return options.xbe;
  }
  if (options.gameRoot.has_value()) {
    return XbeFromGameRoot(*options.gameRoot);
  }
  if (const auto iniRoot = RootFromIni()) {
    if (const auto path = XbeFromGameRoot(*iniRoot)) {
      return path;
    }
  }
  if (const auto environmentRoot = RootFromEnvironment()) {
    if (const auto path = XbeFromGameRoot(*environmentRoot)) {
      return path;
    }
  }
  return PickXbe();
}

bool ReadFile(const fs::path &path, std::vector<std::uint8_t> &bytes,
              std::string &error)
{
  error.clear();
  std::error_code statusError;
  const std::uintmax_t size = fs::file_size(path, statusError);
  if (statusError || size == 0 || size > 512ULL * 1024ULL * 1024ULL ||
      size > std::numeric_limits<std::size_t>::max()) {
    error = "could not obtain a safe XBE file size";
    return false;
  }

  std::ifstream stream(path, std::ios::binary);
  if (!stream) {
    error = "could not open the selected XBE";
    return false;
  }
  bytes.resize(static_cast<std::size_t>(size));
  if (!stream.read(
        reinterpret_cast<char *>(bytes.data()),
        static_cast<std::streamsize>(bytes.size())) ||
      stream.peek() != std::ifstream::traits_type::eof()) {
    error = "could not read the complete XBE";
    bytes.clear();
    return false;
  }
  return true;
}

reburn::xbe::ImageProfile SupportedProfile()
{
  reburn::xbe::ImageProfile profile;
  profile.name = "Burnout 3 NTSC-U 1.0 retail";
  profile.fileSize = kExpectedFileSize;
  reburn::xbe::Sha256Digest digest = {};
  if (reburn::xbe::ParseSha256Hex(kExpectedSha256, digest)) {
    profile.sha256 = digest;
  }
  profile.titleId = kExpectedTitleId;
  profile.flavor = reburn::xbe::ImageFlavor::Retail;
  profile.entryPoint = kExpectedEntryPoint;
  return profile;
}

bool VerifyRuntimeShape(const reburn::xbe::Image &image, std::string &error)
{
  if (image.header.sizeOfImage != kExpectedImageSize ||
      image.kernelThunkAddress != kExpectedKernelThunkAddress ||
      image.sections.size() != kExpectedSectionCount ||
      image.kernelImports.size() != kExpectedKernelImportCount) {
    error = "verified XBE metadata does not match the strict runtime manifest";
    return false;
  }

  std::size_t bootstrapImports = 0;
  for (const reburn::xbe::KernelImport &import : image.kernelImports) {
    if (import.ordinal == reburn::original::kPsCreateSystemThreadExOrdinal) {
      ++bootstrapImports;
      if (import.thunkAddress != 0x0036B89CU) {
        error = "PsCreateSystemThreadEx is not in its verified thunk slot";
        return false;
      }
    }
  }
  if (bootstrapImports != 1) {
    error = "strict runtime requires exactly one PsCreateSystemThreadEx import";
    return false;
  }
  return true;
}

std::vector<reburn::original::KernelThunkSlot> MakeThunkSlots(
  const reburn::xbe::Image &image
)
{
  std::vector<reburn::original::KernelThunkSlot> result;
  result.reserve(image.kernelImports.size());
  for (const reburn::xbe::KernelImport &import : image.kernelImports) {
    result.push_back({import.thunkAddress, import.ordinal});
  }
  return result;
}

int Run(const Options &options)
{
  const std::optional<fs::path> xbePath = ResolveXbePath(options);
  if (!xbePath.has_value()) {
    std::cerr << "No XBE was selected. Nothing was executed.\n";
    return 2;
  }

  std::vector<std::uint8_t> bytes;
  std::string error;
  if (!ReadFile(*xbePath, bytes, error)) {
    std::cerr << "XBE read failed: " << error << "\n";
    return 2;
  }

  const reburn::xbe::ByteView source(bytes.data(), bytes.size());
  const reburn::xbe::ParseResult parsed = reburn::xbe::ParseXbe(source);
  if (!parsed) {
    std::cerr << "XBE parse failed at file offset 0x" << std::hex
              << parsed.error.fileOffset << std::dec << ": "
              << parsed.error.message << "\n";
    return 2;
  }
  const reburn::xbe::Image &image = *parsed.image;
  const reburn::xbe::ProfileVerification identity =
    reburn::xbe::VerifyProfile(image, SupportedProfile());
  if (!identity.matches) {
    std::cerr << "Refusing unsupported XBE:\n";
    for (const std::string &mismatch : identity.mismatches) {
      std::cerr << "  - " << mismatch << "\n";
    }
    return 3;
  }
  if (!VerifyRuntimeShape(image, error)) {
    std::cerr << "XBE runtime manifest failed: " << error << "\n";
    return 3;
  }
  if (!reburn::original::ValidateBurnout3KernelImports(image, error)) {
    std::cerr << "Canonical kernel import validation failed: " << error << "\n";
    return 3;
  }
  const auto rw = reburn::original::ValidateRenderWareProfile(
    image, source, reburn::original::Burnout3RenderWareProfile());
  if (!rw.matches) {
    std::cerr << "RenderWare profile validation failed:\n";
    for (const auto &mismatch : rw.mismatches) {
      std::cerr << "  " << mismatch << '\n';
    }
    return 3;
  }
  std::size_t dataImports = 0;
  for (const auto &definition : reburn::original::Burnout3KernelImports()) {
    dataImports += definition.kind == reburn::original::KernelExportKind::Data ? 1U : 0U;
  }

  std::wcout << L"Verified original XBE: " << xbePath->wstring() << L"\n";
  std::cout << "  SHA-256: " << reburn::xbe::Sha256ToHex(image.sha256) << "\n"
            << "  entry: 0x" << std::hex << image.entryPoint << std::dec << "\n"
            << "  sections: " << image.sections.size() << "\n"
            << "  kernel imports: " << image.kernelImports.size()
            << " (" << dataImports << " data exports)\n"
            << "  RenderWare file checks: " << rw.verifiedFileChecks << "\n"
            << "  RenderWare callback locations: " << rw.preparedBoundaries.size()
            << " (not installed; ABI validation pending)\n";

  if (options.mode == RunMode::VerifyOnly) {
    std::cout << "Verification complete. No game code was executed.\n";
    return 0;
  }

  reburn::original::GuestImage guest;
  if (!guest.Map(image, source, error)) {
    std::cerr << "Guest mapping failed: " << error << "\n";
    return 4;
  }

  reburn::original::KernelThunkArena thunks;
  if (!thunks.Install(MakeThunkSlots(image), error)) {
    std::cerr << "Strict kernel-thunk install failed: " << error << "\n";
    return 4;
  }
  if (!guest.FinalizeProtections(image, error)) {
    std::cerr << "Guest protection setup failed: " << error << "\n";
    return 4;
  }

  std::cout << "Prepared the original XBE at 0x" << std::hex
            << guest.baseAddress() << "-0x"
            << (guest.baseAddress() + guest.size()) << std::dec << " with "
            << image.kernelImports.size()
            << " strict kernel boundaries.\n";

  if (options.mode == RunMode::PrepareOnly) {
    std::cout << "Preparation complete. No game code was executed.\n";
    return 0;
  }

  const reburn::original::GuestStop stop =
    reburn::original::ExecuteToFirstThreadBootstrap(image.entryPoint);
  if (stop.reason != reburn::original::GuestStopReason::ThreadBootstrap) {
    std::cerr << "Original execution stopped at an unexpected boundary";
    if (stop.reason ==
        reburn::original::GuestStopReason::UnsupportedKernelImport) {
      std::cerr << " (kernel ordinal " << stop.unsupportedOrdinal << ")";
      if (const auto *definition = reburn::original::LookupBurnout3KernelImport(stop.unsupportedOrdinal)) {
        std::cerr << " " << definition->name;
      }
    }
    std::cerr << ": exception 0x" << std::hex << stop.exceptionCode
              << " at 0x" << stop.exceptionAddress
              << ", accessed address 0x" << stop.faultAddress << std::dec << ".\n";
    return 5;
  }

  const bool exact =
    stop.thread.guestReturnAddress == kExpectedBootstrapReturn &&
    stop.thread.startRoutine == kExpectedBootstrapStart &&
    stop.thread.systemRoutine == kExpectedBootstrapSystemRoutine;
  std::cout << "Original entrypoint reached PsCreateSystemThreadEx:\n"
            << "  guest return: 0x" << std::hex
            << stop.thread.guestReturnAddress << "\n"
            << "  start routine: 0x" << stop.thread.startRoutine << "\n"
            << "  system routine: 0x" << stop.thread.systemRoutine << std::dec
            << "\n";
  if (!exact) {
    std::cerr << "Bootstrap arguments did not match the verified original call.\n";
    return 6;
  }

  if (options.mode == RunMode::ExecuteSystemThreadToBoundary) {
    const auto next = reburn::original::ExecuteSystemRoutineToFirstKernelBoundary(stop.thread);
    std::cout << "Original system-routine stop: exception 0x" << std::hex << next.exceptionCode
              << " at 0x" << next.exceptionAddress << ", accessed 0x" << next.faultAddress
              << std::dec << ", ordinal " << next.unsupportedOrdinal;
    if (const auto* definition = reburn::original::LookupBurnout3KernelImport(next.unsupportedOrdinal)) {
      std::cout << " (" << definition->name << ")";
    }
    std::cout << '\n';
    if (next.reason != reburn::original::GuestStopReason::UnsupportedKernelImport ||
        next.unsupportedOrdinal != 322 || next.exceptionAddress != 0x001D3F34) {
      std::cerr << "System-thread execution did not reach the expected original boundary.\n";
      return 7;
    }
    std::cout << "Original TLS setup reached a strict kernel boundary. No frontend/gameplay yet.\n";
  } else {
    std::cout << "Original thread-bootstrap boundary reached; game thread was not started.\n";
  }
  return 0;
}

} // namespace

extern "C" __declspec(dllexport) DWORD WINAPI ReburnHostMain()
{
  int argc = 0;
  wchar_t **argv = CommandLineToArgvW(GetCommandLineW(), &argc);
  if (argv == nullptr) {
    std::cerr << "Could not parse the process command line. Nothing was executed.\n";
    ExitProcess(2);
  }

  Options options;
  std::string error;
  DWORD result = 0;
  if (!ParseOptions(argc, argv, options, error)) {
    std::cerr << "Argument error: " << error << "\n\n";
    PrintUsage();
    result = 2;
  } else if (options.showHelp) {
    PrintUsage();
  } else {
    try {
      result = static_cast<DWORD>(Run(options));
    } catch (const std::exception &exception) {
      std::cerr << "Runtime preparation failed: " << exception.what() << '\n';
      result = 4;
    }
  }

  LocalFree(argv);
  std::cout.flush();
  std::wcout.flush();
  std::cerr.flush();

  // The low-address loader may already have been replaced by the guest image.
  // It is never safe to return through its call frame.
  ExitProcess(result);
}
