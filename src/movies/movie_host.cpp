#include "movies/movie_host.h"

#include "core/assets/asset_path.h"
#include "core/movies/xmv.h"
#include "movies/ffmpeg_process_decoder.h"
#include "movies/movie_overlay.h"
#include "movies/movie_protocol.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstring>
#include <exception>
#include <iterator>
#include <mutex>
#include <sstream>
#include <thread>
#include <utility>

namespace reburn::movies {
namespace {

namespace ipc = reburn::movies::ipc;

constexpr wchar_t kIpcEnvironmentVariable[] = L"REBURN_MOVIE_IPC_BASE";
constexpr DWORD kHostPollIntervalMs = 8;
constexpr auto kDecoderStopTimeout = std::chrono::seconds(10);

class UniqueHandle {
public:
  UniqueHandle() = default;
  explicit UniqueHandle(HANDLE value) noexcept : value_(value) {}
  ~UniqueHandle() { Reset(); }

  UniqueHandle(const UniqueHandle&) = delete;
  UniqueHandle& operator=(const UniqueHandle&) = delete;

  HANDLE Get() const noexcept { return value_; }
  explicit operator bool() const noexcept
  {
    return value_ != nullptr && value_ != INVALID_HANDLE_VALUE;
  }

  void Reset(HANDLE value = nullptr) noexcept
  {
    if (*this) {
      CloseHandle(value_);
    }
    value_ = value;
  }

private:
  HANDLE value_ = nullptr;
};

volatile LONG* InterlockedField(volatile std::uint32_t& value) noexcept
{
  return reinterpret_cast<volatile LONG*>(&value);
}

std::uint32_t AtomicRead(volatile std::uint32_t& value) noexcept
{
  return static_cast<std::uint32_t>(
    InterlockedCompareExchange(InterlockedField(value), 0, 0));
}

void AtomicWrite(volatile std::uint32_t& value, std::uint32_t replacement)
  noexcept
{
  InterlockedExchange(
    InterlockedField(value), static_cast<LONG>(replacement));
}

std::uint32_t AtomicIncrement(volatile std::uint32_t& value) noexcept
{
  return static_cast<std::uint32_t>(
    InterlockedIncrement(InterlockedField(value)));
}

std::wstring AppendSuffix(const std::wstring& base, const wchar_t* suffix)
{
  return base + suffix;
}

std::string Win32Failure(const char* operation, DWORD error)
{
  std::ostringstream message;
  message << operation << " failed (Win32 " << error << ')';
  return message.str();
}

std::wstring MakeIpcBaseName()
{
  static std::atomic<std::uint32_t> nonce{0};
  std::wostringstream name;
  name << L"Local\\Reburn3.Movie." << GetCurrentProcessId() << L'.'
       << GetTickCount64() << L'.' << ++nonce;
  return name.str();
}

} // namespace

struct MovieHost::Impl {
  struct RequestSnapshot {
    std::uint32_t sequence = 0;
    std::uint32_t generation = 0;
    std::uint32_t movieId = ipc::kInvalidMovieId;
    bool loop = false;
    std::string logicalPath;
  };

  ~Impl() { Shutdown(); }

  bool Initialize(
    const std::filesystem::path& requestedGameRoot,
    const std::filesystem::path& requestedFfmpeg,
    HWND requestedParent,
    std::string& error
  )
  {
    if (initialized) {
      error = "the native movie host is already initialized";
      return false;
    }
    if (!IsWindow(requestedParent)) {
      error = "the native movie host requires a valid launcher window";
      return false;
    }

    gameRoot = requestedGameRoot;
    ffmpegExecutable = requestedFfmpeg;
    parentWindow = requestedParent;
    ipcBaseName = MakeIpcBaseName();

    const std::wstring mappingName = AppendSuffix(
      ipcBaseName, ipc::kControlMappingSuffix);
    const std::wstring requestName = AppendSuffix(
      ipcBaseName, ipc::kRequestEventSuffix);
    const std::wstring cancelName = AppendSuffix(
      ipcBaseName, ipc::kCancelEventSuffix);
    const std::wstring statusName = AppendSuffix(
      ipcBaseName, ipc::kStatusEventSuffix);
    if (mappingName.size() >= ipc::kObjectNameCapacity ||
        requestName.size() >= ipc::kObjectNameCapacity ||
        cancelName.size() >= ipc::kObjectNameCapacity ||
        statusName.size() >= ipc::kObjectNameCapacity) {
      error = "the generated native movie IPC name is too long";
      return false;
    }

    controlMapping.Reset(CreateFileMappingW(
      INVALID_HANDLE_VALUE,
      nullptr,
      PAGE_READWRITE,
      0,
      static_cast<DWORD>(sizeof(ipc::MovieControlBlock)),
      mappingName.c_str()
    ));
    if (!controlMapping || GetLastError() == ERROR_ALREADY_EXISTS) {
      error = Win32Failure("CreateFileMappingW(movie control)", GetLastError());
      return false;
    }

    control = static_cast<ipc::MovieControlBlock*>(MapViewOfFile(
      controlMapping.Get(), FILE_MAP_ALL_ACCESS, 0, 0,
      sizeof(ipc::MovieControlBlock)));
    if (control == nullptr) {
      error = Win32Failure("MapViewOfFile(movie control)", GetLastError());
      return false;
    }

    requestEvent.Reset(CreateEventW(
      nullptr, FALSE, FALSE, requestName.c_str()));
    cancelEvent.Reset(CreateEventW(
      nullptr, FALSE, FALSE, cancelName.c_str()));
    statusEvent.Reset(CreateEventW(
      nullptr, FALSE, FALSE, statusName.c_str()));
    shutdownEvent.Reset(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    if (!requestEvent || !cancelEvent || !statusEvent || !shutdownEvent) {
      error = Win32Failure("CreateEventW(movie IPC)", GetLastError());
      return false;
    }

    std::memset(control, 0, sizeof(*control));
    control->magic = ipc::kMovieProtocolMagic;
    control->protocolVersion = ipc::kMovieProtocolVersion;
    control->structSize = sizeof(*control);
    control->movieId = ipc::kInvalidMovieId;
    control->hostProcessId = GetCurrentProcessId();
    AtomicWrite(control->status,
                static_cast<std::uint32_t>(ipc::MovieStatus::Idle));

    if (!SetEnvironmentVariableW(
          kIpcEnvironmentVariable, ipcBaseName.c_str())) {
      error = Win32Failure(
        "SetEnvironmentVariableW(REBURN_MOVIE_IPC_BASE)", GetLastError());
      return false;
    }

    try {
      worker = std::thread([this] { WorkerMain(); });
    } catch (const std::exception& exception) {
      error = std::string("could not start the native movie host: ") +
              exception.what();
      SetEnvironmentVariableW(kIpcEnvironmentVariable, nullptr);
      return false;
    }

    initialized = true;
    AtomicWrite(control->hostReady, 1);
    // Publish the initial idle response as a complete seqlock transaction.
    // Leaving statusSequence odd here would make every reader reject the
    // status forever until the first movie request completed.
    AtomicIncrement(control->statusSequence); // odd
    control->statusGeneration = AtomicRead(control->generation);
    MemoryBarrier();
    AtomicWrite(
      control->status,
      static_cast<std::uint32_t>(ipc::MovieStatus::Idle));
    AtomicIncrement(control->statusSequence); // even
    SetEvent(statusEvent.Get());
    error.clear();
    return true;
  }

  void Shutdown() noexcept
  {
    if (control != nullptr) {
      AtomicWrite(control->hostReady, 0);
      AtomicIncrement(control->statusSequence); // odd
      control->statusGeneration = AtomicRead(control->generation);
      MemoryBarrier();
      AtomicWrite(
        control->status,
        static_cast<std::uint32_t>(ipc::MovieStatus::Offline));
      AtomicIncrement(control->statusSequence); // even
      if (statusEvent) {
        SetEvent(statusEvent.Get());
      }
    }

    decoder.Cancel();
    if (shutdownEvent) {
      SetEvent(shutdownEvent.Get());
    }
    if (requestEvent) {
      SetEvent(requestEvent.Get());
    }
    if (cancelEvent) {
      SetEvent(cancelEvent.Get());
    }
    if (worker.joinable()) {
      worker.join();
    }
    decoder.WaitForStop(kDecoderStopTimeout);

    {
      std::lock_guard<std::mutex> lock(overlayMutex);
      overlay = nullptr;
    }

    if (!ipcBaseName.empty()) {
      wchar_t current[ipc::kObjectNameCapacity] = {};
      const DWORD length = GetEnvironmentVariableW(
        kIpcEnvironmentVariable,
        current,
        static_cast<DWORD>(std::size(current))
      );
      if (length == ipcBaseName.size() && ipcBaseName == current) {
        SetEnvironmentVariableW(kIpcEnvironmentVariable, nullptr);
      }
    }

    if (control != nullptr) {
      UnmapViewOfFile(control);
      control = nullptr;
    }
    shutdownEvent.Reset();
    statusEvent.Reset();
    cancelEvent.Reset();
    requestEvent.Reset();
    controlMapping.Reset();
    initialized = false;
    parentWindow = nullptr;
    ipcBaseName.clear();
  }

  bool SnapshotRequest(RequestSnapshot& request) const
  {
    if (control == nullptr) {
      return false;
    }
    for (int attempt = 0; attempt < 4; ++attempt) {
      const std::uint32_t before = AtomicRead(control->requestSequence);
      MemoryBarrier();
      request.generation = AtomicRead(control->generation);
      request.movieId = AtomicRead(control->movieId);
      request.loop = AtomicRead(control->loop) != 0;
      const std::size_t length = strnlen_s(
        control->logicalXboxPath, ipc::kLogicalXboxPathCapacity);
      if (length >= ipc::kLogicalXboxPathCapacity) {
        return false;
      }
      request.logicalPath.assign(control->logicalXboxPath, length);
      MemoryBarrier();
      const std::uint32_t after = AtomicRead(control->requestSequence);
      if (before == after && before != 0 && (before & 1u) == 0) {
        request.sequence = before;
        return true;
      }
    }
    return false;
  }

  void PublishStatus(
    ipc::MovieStatus status,
    std::uint32_t generation,
    std::string error = {},
    DWORD nativeError = ERROR_SUCCESS
  )
  {
    if (control == nullptr || AtomicRead(control->generation) != generation) {
      return;
    }

    AtomicIncrement(control->statusSequence); // odd: response write in progress
    control->statusGeneration = generation;
    control->lastNativeError = nativeError;
    const std::size_t copyLength = std::min(
      error.size(), ipc::kMovieErrorTextCapacity - 1);
    std::memcpy(control->errorText, error.data(), copyLength);
    control->errorText[copyLength] = '\0';
    if (copyLength + 1 < ipc::kMovieErrorTextCapacity) {
      std::memset(
        control->errorText + copyLength + 1,
        0,
        ipc::kMovieErrorTextCapacity - copyLength - 1
      );
    }
    MemoryBarrier();
    AtomicWrite(control->status, static_cast<std::uint32_t>(status));
    AtomicIncrement(control->statusSequence); // even: response is stable
    SetEvent(statusEvent.Get());
  }

  void PostOverlayVisibility(bool visible) const noexcept
  {
    if (IsWindow(parentWindow)) {
      PostMessageW(
        parentWindow,
        MovieHost::kOverlayVisibilityMessage,
        visible ? 1 : 0,
        0
      );
    }
  }

  void ClearOverlayFrame() noexcept
  {
    std::lock_guard<std::mutex> lock(overlayMutex);
    if (overlay != nullptr) {
      overlay->ClearFrame();
    }
  }

  void SubmitFrame(const DecodedMovieFrame& frame) noexcept
  {
    std::lock_guard<std::mutex> lock(overlayMutex);
    if (overlay != nullptr) {
      overlay->SubmitFrame({
        frame.bgra.data(), frame.width, frame.height, frame.stride
      });
    }
  }

  bool StartRequest(const RequestSnapshot& request)
  {
    decoder.Cancel();
    if (!decoder.WaitForStop(kDecoderStopTimeout)) {
      PublishStatus(
        ipc::MovieStatus::Failed,
        request.generation,
        "the previous FFmpeg decoder did not stop within 10 seconds",
        WAIT_TIMEOUT
      );
      return false;
    }

    auto resolved = core::assets::ResolveXboxAssetPath(
      gameRoot, request.logicalPath);
    if (!resolved) {
      PublishStatus(
        ipc::MovieStatus::Failed,
        request.generation,
        "movie path resolution failed: " + resolved.error()->message
      );
      return false;
    }

    core::movies::XmvParseLimits limits;
    limits.maxFileBytes = 512u * 1024u * 1024u;
    auto metadata = core::movies::ParseXmvFile(
      resolved.value()->host_path, limits);
    if (!metadata) {
      PublishStatus(
        ipc::MovieStatus::Failed,
        request.generation,
        "XMV validation failed: " + metadata.error.message
      );
      return false;
    }

    PublishStatus(ipc::MovieStatus::Starting, request.generation);
    ClearOverlayFrame();
    PostOverlayVisibility(true);

    FfmpegDecodeRequest decode;
    decode.ffmpegExecutable = ffmpegExecutable;
    decode.inputFile = resolved.value()->host_path;
    decode.width = metadata.metadata.width;
    decode.height = metadata.metadata.height;
    decode.loop = request.loop;
    std::string immediateError;
    if (!decoder.Start(decode, &immediateError)) {
      PublishStatus(
        ipc::MovieStatus::Failed,
        request.generation,
        "FFmpeg decoder start failed: " + immediateError
      );
      PostOverlayVisibility(false);
      return false;
    }

    activeGeneration = request.generation;
    active = true;
    playingPublished = false;
    return true;
  }

  void HandleRequest()
  {
    RequestSnapshot request;
    if (!SnapshotRequest(request) ||
        request.sequence == consumedRequestSequence) {
      return;
    }
    consumedRequestSequence = request.sequence;
    StartRequest(request);
  }

  void HandleCancel()
  {
    if (!active) {
      PostOverlayVisibility(false);
      return;
    }
    decoder.Cancel();
    PublishStatus(ipc::MovieStatus::Cancelled, activeGeneration);
    active = false;
    playingPublished = false;
    ClearOverlayFrame();
    PostOverlayVisibility(false);
  }

  void PumpDecoder()
  {
    if (!active) {
      return;
    }
    if (control == nullptr || AtomicRead(control->generation) != activeGeneration) {
      decoder.Cancel();
      active = false;
      PostOverlayVisibility(false);
      return;
    }

    DecodedMovieFrame frame;
    if (decoder.TryTakeLatestFrame(frame)) {
      SubmitFrame(frame);
      AtomicIncrement(control->frameSequence); // odd
      control->frameGeneration = activeGeneration;
      control->frameWidth = frame.width;
      control->frameHeight = frame.height;
      control->frameStride = frame.stride;
      MemoryBarrier();
      AtomicIncrement(control->frameSequence); // even
    }

    const FfmpegDecoderSnapshot snapshot = decoder.Snapshot();
    if (snapshot.state == FfmpegDecoderState::Running) {
      if (!playingPublished) {
        PublishStatus(ipc::MovieStatus::Playing, activeGeneration);
        playingPublished = true;
      }
      return;
    }
    if (snapshot.state == FfmpegDecoderState::Starting) {
      return;
    }

    if (snapshot.state == FfmpegDecoderState::Completed) {
      PublishStatus(ipc::MovieStatus::Completed, activeGeneration);
    } else if (snapshot.state == FfmpegDecoderState::Cancelled) {
      PublishStatus(ipc::MovieStatus::Cancelled, activeGeneration);
      PostOverlayVisibility(false);
    } else if (snapshot.state == FfmpegDecoderState::Failed) {
      PublishStatus(
        ipc::MovieStatus::Failed,
        activeGeneration,
        snapshot.error,
        snapshot.nativeError
      );
      PostOverlayVisibility(false);
    }
    active = false;
    playingPublished = false;
  }

  void WorkerMain() noexcept
  {
    HANDLE handles[] = {
      requestEvent.Get(), cancelEvent.Get(), shutdownEvent.Get()
    };
    for (;;) {
      const DWORD wait = WaitForMultipleObjects(
        static_cast<DWORD>(std::size(handles)),
        handles,
        FALSE,
        kHostPollIntervalMs
      );
      if (wait == WAIT_OBJECT_0) {
        HandleRequest();
      } else if (wait == WAIT_OBJECT_0 + 1) {
        HandleCancel();
      } else if (wait == WAIT_OBJECT_0 + 2 || wait == WAIT_FAILED) {
        break;
      }
      PumpDecoder();
    }

    decoder.Cancel();
    decoder.WaitForStop(kDecoderStopTimeout);
    ClearOverlayFrame();
    PostOverlayVisibility(false);
  }

  void AttachOverlay(MovieOverlay* requested) noexcept
  {
    std::lock_guard<std::mutex> lock(overlayMutex);
    overlay = requested;
  }

  void DetachOverlay(MovieOverlay* requested) noexcept
  {
    std::lock_guard<std::mutex> lock(overlayMutex);
    if (overlay == requested) {
      overlay = nullptr;
    }
  }

  bool HandleUiMessage(WPARAM visibility) noexcept
  {
    std::lock_guard<std::mutex> lock(overlayMutex);
    if (overlay == nullptr || !overlay->IsCreated()) {
      return false;
    }
    if (visibility != 0) {
      return overlay->Show() && overlay->ReassertZOrder();
    }
    return overlay->Hide();
  }

  std::filesystem::path gameRoot;
  std::filesystem::path ffmpegExecutable;
  HWND parentWindow = nullptr;
  std::wstring ipcBaseName;
  UniqueHandle controlMapping;
  UniqueHandle requestEvent;
  UniqueHandle cancelEvent;
  UniqueHandle statusEvent;
  UniqueHandle shutdownEvent;
  ipc::MovieControlBlock* control = nullptr;
  std::thread worker;
  FfmpegProcessDecoder decoder;
  bool initialized = false;
  std::uint32_t consumedRequestSequence = 0;
  std::uint32_t activeGeneration = 0;
  bool active = false;
  bool playingPublished = false;
  std::mutex overlayMutex;
  MovieOverlay* overlay = nullptr;
};

MovieHost::MovieHost() : impl_(std::make_unique<Impl>()) {}
MovieHost::~MovieHost() = default;

bool MovieHost::Initialize(
  const std::filesystem::path& gameRoot,
  const std::filesystem::path& ffmpegExecutable,
  HWND parentWindow,
  std::string& error
)
{
  if (impl_->initialized) {
    return impl_->Initialize(gameRoot, ffmpegExecutable, parentWindow, error);
  }
  const bool initialized = impl_->Initialize(
    gameRoot, ffmpegExecutable, parentWindow, error);
  if (!initialized) {
    impl_->Shutdown();
  }
  return initialized;
}

void MovieHost::Shutdown() noexcept
{
  impl_->Shutdown();
}

void MovieHost::AttachOverlay(MovieOverlay* overlay) noexcept
{
  impl_->AttachOverlay(overlay);
}

void MovieHost::DetachOverlay(MovieOverlay* overlay) noexcept
{
  impl_->DetachOverlay(overlay);
}

bool MovieHost::HandleUiMessage(WPARAM visibility) noexcept
{
  return impl_->HandleUiMessage(visibility);
}

bool MovieHost::IsInitialized() const noexcept
{
  return impl_->initialized;
}

const std::wstring& MovieHost::IpcBaseName() const noexcept
{
  return impl_->ipcBaseName;
}

} // namespace reburn::movies
