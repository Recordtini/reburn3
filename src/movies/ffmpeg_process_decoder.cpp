#include "ffmpeg_process_decoder.h"

#ifndef _WIN32
#error FfmpegProcessDecoder currently requires Win32 process and Job APIs
#endif

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <condition_variable>
#include <deque>
#include <exception>
#include <iterator>
#include <limits>
#include <mutex>
#include <new>
#include <sstream>
#include <thread>
#include <utility>

namespace reburn::movies {
namespace {

constexpr std::uint64_t kOutputFramesPerSecond = 30;
constexpr std::uint64_t kNanosecondsPerSecond = 1'000'000'000ull;
constexpr std::uint64_t kMaximumAggregateFrameBytes =
  256ull * 1024ull * 1024ull;
constexpr std::size_t kMaximumStderrTailBytes = 64 * 1024;
constexpr DWORD kChildExitTimeoutMs = 10'000;

class UniqueHandle {
public:
  UniqueHandle() = default;
  explicit UniqueHandle(HANDLE value) noexcept : value_(value) {}
  ~UniqueHandle() { Reset(); }

  UniqueHandle(const UniqueHandle&) = delete;
  UniqueHandle& operator=(const UniqueHandle&) = delete;

  UniqueHandle(UniqueHandle&& other) noexcept : value_(other.Release()) {}

  UniqueHandle& operator=(UniqueHandle&& other) noexcept
  {
    if (this != &other) {
      Reset(other.Release());
    }
    return *this;
  }

  HANDLE Get() const noexcept { return value_; }
  explicit operator bool() const noexcept
  {
    return value_ != nullptr && value_ != INVALID_HANDLE_VALUE;
  }

  HANDLE Release() noexcept
  {
    const HANDLE value = value_;
    value_ = nullptr;
    return value;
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

class ProcThreadAttributeList {
public:
  ProcThreadAttributeList() = default;
  ~ProcThreadAttributeList()
  {
    if (list_ != nullptr) {
      DeleteProcThreadAttributeList(list_);
    }
  }

  ProcThreadAttributeList(const ProcThreadAttributeList&) = delete;
  ProcThreadAttributeList& operator=(const ProcThreadAttributeList&) = delete;

  bool Initialize(DWORD& nativeError)
  {
    SIZE_T requiredBytes = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &requiredBytes);
    if (requiredBytes == 0) {
      nativeError = GetLastError();
      return false;
    }

    try {
      storage_.resize(requiredBytes);
    } catch (const std::bad_alloc&) {
      nativeError = ERROR_NOT_ENOUGH_MEMORY;
      return false;
    }

    list_ = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage_.data());
    if (!InitializeProcThreadAttributeList(list_, 1, 0, &requiredBytes)) {
      nativeError = GetLastError();
      list_ = nullptr;
      return false;
    }
    return true;
  }

  bool SetInheritedHandles(HANDLE* handles, std::size_t count,
                           DWORD& nativeError)
  {
    if (count > (std::numeric_limits<SIZE_T>::max)() / sizeof(HANDLE)) {
      nativeError = ERROR_ARITHMETIC_OVERFLOW;
      return false;
    }
    const SIZE_T byteCount = static_cast<SIZE_T>(count * sizeof(HANDLE));
    if (!UpdateProcThreadAttribute(
          list_, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, handles, byteCount,
          nullptr, nullptr)) {
      nativeError = GetLastError();
      return false;
    }
    return true;
  }

  LPPROC_THREAD_ATTRIBUTE_LIST Get() noexcept { return list_; }

private:
  std::vector<std::uint8_t> storage_;
  LPPROC_THREAD_ATTRIBUTE_LIST list_ = nullptr;
};

std::string Win32ErrorMessage(DWORD error)
{
  if (error == ERROR_SUCCESS) {
    return {};
  }

  char* systemMessage = nullptr;
  const DWORD size = FormatMessageA(
    FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM |
      FORMAT_MESSAGE_IGNORE_INSERTS,
    nullptr, error, 0, reinterpret_cast<char*>(&systemMessage), 0, nullptr);

  std::string message;
  if (size != 0 && systemMessage != nullptr) {
    message.assign(systemMessage, size);
    while (!message.empty() &&
           (message.back() == '\r' || message.back() == '\n' ||
            message.back() == ' ')) {
      message.pop_back();
    }
  } else {
    message = "unknown Win32 error";
  }
  if (systemMessage != nullptr) {
    LocalFree(systemMessage);
  }
  return message;
}

std::string FailureMessage(const char* operation, DWORD nativeError)
{
  std::ostringstream message;
  message << operation << " failed (Win32 " << nativeError << "): "
          << Win32ErrorMessage(nativeError);
  return message.str();
}

bool IsSpaceOrTab(wchar_t value) noexcept
{
  return value == L' ' || value == L'\t';
}

// Implements the quoting rules consumed by CommandLineToArgvW. CreateProcessW
// receives lpApplicationName separately, but argv[0] is still included so
// FFmpeg receives a conventional command line.
std::wstring QuoteCommandLineArgument(const std::wstring& argument)
{
  if (!argument.empty() &&
      std::none_of(argument.begin(), argument.end(), [](wchar_t value) {
        return IsSpaceOrTab(value) || value == L'"';
      })) {
    return argument;
  }

  std::wstring quoted;
  quoted.push_back(L'"');
  std::size_t backslashCount = 0;
  for (const wchar_t value : argument) {
    if (value == L'\\') {
      ++backslashCount;
      continue;
    }
    if (value == L'"') {
      quoted.append(backslashCount * 2 + 1, L'\\');
      quoted.push_back(L'"');
      backslashCount = 0;
      continue;
    }
    quoted.append(backslashCount, L'\\');
    backslashCount = 0;
    quoted.push_back(value);
  }
  quoted.append(backslashCount * 2, L'\\');
  quoted.push_back(L'"');
  return quoted;
}

void AppendCommandLineArgument(std::wstring& commandLine,
                               const std::wstring& argument)
{
  if (!commandLine.empty()) {
    commandLine.push_back(L' ');
  }
  commandLine += QuoteCommandLineArgument(argument);
}

std::wstring BuildFfmpegCommandLine(const FfmpegDecodeRequest& request)
{
  std::wstring commandLine;
  AppendCommandLineArgument(commandLine, request.ffmpegExecutable.wstring());
  AppendCommandLineArgument(commandLine, L"-hide_banner");
  AppendCommandLineArgument(commandLine, L"-nostdin");
  AppendCommandLineArgument(commandLine, L"-loglevel");
  AppendCommandLineArgument(commandLine, L"warning");
  AppendCommandLineArgument(commandLine, L"-xerror");
  if (request.loop) {
    AppendCommandLineArgument(commandLine, L"-stream_loop");
    AppendCommandLineArgument(commandLine, L"-1");
  }
  AppendCommandLineArgument(commandLine, L"-i");
  AppendCommandLineArgument(commandLine, request.inputFile.wstring());
  AppendCommandLineArgument(commandLine, L"-map");
  AppendCommandLineArgument(commandLine, L"0:v:0");
  AppendCommandLineArgument(commandLine, L"-an");
  AppendCommandLineArgument(commandLine, L"-sn");
  AppendCommandLineArgument(commandLine, L"-dn");
  AppendCommandLineArgument(commandLine, L"-vf");
  AppendCommandLineArgument(
    commandLine,
    L"fps=30,scale=" + std::to_wstring(request.width) + L":" +
      std::to_wstring(request.height)
  );
  AppendCommandLineArgument(commandLine, L"-fps_mode");
  AppendCommandLineArgument(commandLine, L"cfr");
  AppendCommandLineArgument(commandLine, L"-pix_fmt");
  AppendCommandLineArgument(commandLine, L"bgra");
  AppendCommandLineArgument(commandLine, L"-f");
  AppendCommandLineArgument(commandLine, L"rawvideo");
  AppendCommandLineArgument(commandLine, L"pipe:1");
  return commandLine;
}

bool ValidateRegularFile(const std::filesystem::path& path,
                         const char* label,
                         std::string& error,
                         DWORD& nativeError)
{
  SetLastError(ERROR_SUCCESS);
  const DWORD attributes = GetFileAttributesW(path.c_str());
  if (attributes == INVALID_FILE_ATTRIBUTES) {
    nativeError = GetLastError();
    error = FailureMessage(label, nativeError);
    return false;
  }
  if ((attributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
    nativeError = ERROR_DIRECTORY;
    error = std::string(label) + " refers to a directory, not a file";
    return false;
  }
  return true;
}

enum class PipeReadKind {
  Complete,
  EndOfFile,
  PartialFrame,
  Failed,
};

struct PipeReadResult {
  PipeReadKind kind = PipeReadKind::Failed;
  DWORD nativeError = ERROR_SUCCESS;
  std::size_t bytesRead = 0;
};

PipeReadResult ReadCompleteFrame(HANDLE pipe,
                                 std::uint8_t* destination,
                                 std::size_t byteCount)
{
  std::size_t offset = 0;
  while (offset < byteCount) {
    const std::size_t remaining = byteCount - offset;
    const DWORD chunkSize = static_cast<DWORD>(std::min<std::size_t>(
      remaining, (std::numeric_limits<DWORD>::max)()));
    DWORD read = 0;
    if (!ReadFile(pipe, destination + offset, chunkSize, &read, nullptr)) {
      const DWORD error = GetLastError();
      if (error == ERROR_BROKEN_PIPE) {
        return {offset == 0 ? PipeReadKind::EndOfFile
                            : PipeReadKind::PartialFrame,
                error,
                offset};
      }
      return {PipeReadKind::Failed, error, offset};
    }
    if (read == 0) {
      return {offset == 0 ? PipeReadKind::EndOfFile
                          : PipeReadKind::PartialFrame,
              ERROR_HANDLE_EOF,
              offset};
    }
    offset += read;
  }
  return {PipeReadKind::Complete, ERROR_SUCCESS, offset};
}

} // namespace

struct FfmpegProcessDecoder::Impl {
  struct WorkerOutcome {
    FfmpegDecoderState state = FfmpegDecoderState::Failed;
    DWORD nativeError = ERROR_SUCCESS;
    DWORD childExitCode = 0;
    std::string error;
  };

  struct ChildSession {
    explicit ChildSession(Impl& ownerValue) : owner(ownerValue) {}

    ~ChildSession() { Finalize(); }

    ChildSession(const ChildSession&) = delete;
    ChildSession& operator=(const ChildSession&) = delete;

    void RegisterJob()
    {
      owner.RegisterActiveJob(job.Get());
      jobRegistered = true;
    }

    void Finalize() noexcept
    {
      if (finalized) {
        return;
      }

      // This is intentional even after the main FFmpeg process exits: any
      // descendant which inherited a pipe writer is killed before stderrDrain
      // is joined, so shutdown cannot leave an orphan or wait forever for EOF.
      if (job && !TerminateJobObject(job.Get(), ERROR_CANCELLED)) {
        // A process can exit between the normal wait and this cleanup. If
        // the Job API rejects termination, still try the direct process
        // handle so an escaped writer cannot keep the stderr reader alive.
        if (process) {
          TerminateProcess(process.Get(), ERROR_CANCELLED);
        }
      }
      if (stderrDrain.joinable()) {
        // DrainStderr uses synchronous ReadFile. Cancelling that I/O makes
        // teardown bounded even if a descendant retained a pipe writer or a
        // Job termination raced with process exit.
        CancelSynchronousIo(stderrDrain.native_handle());
        stderrDrain.join();
      }
      if (jobRegistered) {
        owner.ClearActiveJob(job.Get());
        jobRegistered = false;
      }
      finalized = true;
    }

    Impl& owner;
    UniqueHandle job;
    UniqueHandle process;
    UniqueHandle stdoutRead;
    UniqueHandle stderrRead;
    std::thread stderrDrain;
    bool jobRegistered = false;
    bool finalized = false;
  };

  Impl()
    : cancelEvent(CreateEventW(nullptr, TRUE, FALSE, nullptr))
  {
  }

  ~Impl()
  {
    Cancel();
    WaitForStop(std::chrono::milliseconds{-1});
  }

  bool Start(const FfmpegDecodeRequest& request, std::string* immediateError)
  {
    if (immediateError != nullptr) {
      immediateError->clear();
    }

    auto reject = [immediateError](const char* message) {
      if (immediateError != nullptr) {
        *immediateError = message;
      }
      return false;
    };

    if (!cancelEvent) {
      return reject("could not create the decoder cancellation event");
    }
    if (request.ffmpegExecutable.empty()) {
      return reject("ffmpeg executable path is empty");
    }
    if (request.inputFile.empty()) {
      return reject("XMV input path is empty");
    }
    if (request.width == 0 || request.height == 0) {
      return reject("movie dimensions must be non-zero");
    }
    if (request.queueCapacity < 2 || request.queueCapacity > 3) {
      return reject("movie frame queue capacity must be 2 or 3");
    }
    if (request.width > (std::numeric_limits<std::uint32_t>::max)() / 4u) {
      return reject("movie frame stride overflows 32 bits");
    }
    const std::uint64_t frameBytes =
      static_cast<std::uint64_t>(request.width) * request.height * 4ull;
    const std::uint64_t simultaneouslyLiveFrames =
      static_cast<std::uint64_t>(request.queueCapacity) + 1u;
    if (frameBytes >
          kMaximumAggregateFrameBytes / simultaneouslyLiveFrames ||
        frameBytes > (std::numeric_limits<std::size_t>::max)()) {
      return reject(
        "movie frame buffers exceed the 256 MiB aggregate safety limit");
    }

    std::lock_guard<std::mutex> lifecycleLock(lifecycleMutex);
    {
      std::lock_guard<std::mutex> stateLock(stateMutex);
      if (!workerExited) {
        return reject("a movie decoder worker is already active");
      }
    }
    if (worker.joinable()) {
      worker.join();
    }

    if (!ResetEvent(cancelEvent.Get())) {
      const DWORD resetError = GetLastError();
      if (immediateError != nullptr) {
        *immediateError = FailureMessage("ResetEvent", resetError);
      }
      return false;
    }

    {
      std::lock_guard<std::mutex> stateLock(stateMutex);
      state = FfmpegDecoderState::Starting;
      publishedFrames = 0;
      droppedFrames = 0;
      nativeError = ERROR_SUCCESS;
      childExitCode = 0;
      error.clear();
      stderrTail.clear();
      frames.clear();
      queueCapacity = request.queueCapacity;
      workerExited = false;
    }

    try {
      worker = std::thread([this, request] { WorkerMain(request); });
    } catch (const std::exception& exception) {
      std::lock_guard<std::mutex> stateLock(stateMutex);
      state = FfmpegDecoderState::Failed;
      error = std::string("could not create the FFmpeg worker thread: ") +
              exception.what();
      workerExited = true;
      stateChanged.notify_all();
      if (immediateError != nullptr) {
        *immediateError = error;
      }
      return false;
    }
    return true;
  }

  void Cancel() noexcept
  {
    if (cancelEvent) {
      SetEvent(cancelEvent.Get());
    }

    std::lock_guard<std::mutex> processLock(processMutex);
    if (activeJob != nullptr) {
      TerminateJobObject(activeJob, ERROR_CANCELLED);
    }
  }

  bool WaitForStop(std::chrono::milliseconds timeout)
  {
    // Serialize the generation being waited on with Start(). Otherwise a
    // waiter could observe the previous worker's terminal state and then join
    // a newly-started worker.
    std::lock_guard<std::mutex> lifecycleLock(lifecycleMutex);
    {
      std::unique_lock<std::mutex> stateLock(stateMutex);
      bool stopped = false;
      if (timeout.count() < 0) {
        stateChanged.wait(stateLock, [this] { return workerExited; });
        stopped = true;
      } else {
        stopped = stateChanged.wait_for(
          stateLock, timeout, [this] { return workerExited; });
      }
      if (!stopped) {
        return false;
      }
    }

    if (worker.joinable()) {
      worker.join();
    }
    return true;
  }

  bool TryTakeLatestFrame(DecodedMovieFrame& destination)
  {
    std::lock_guard<std::mutex> lock(stateMutex);
    if (frames.empty()) {
      return false;
    }

    if (frames.size() > 1) {
      droppedFrames += static_cast<std::uint64_t>(frames.size() - 1);
    }
    destination = std::move(frames.back());
    frames.clear();
    return true;
  }

  FfmpegDecoderSnapshot Snapshot() const
  {
    std::lock_guard<std::mutex> lock(stateMutex);
    FfmpegDecoderSnapshot snapshot;
    snapshot.state = state;
    snapshot.publishedFrames = publishedFrames;
    snapshot.droppedFrames = droppedFrames;
    snapshot.queuedFrames = frames.size();
    snapshot.nativeError = nativeError;
    snapshot.childExitCode = childExitCode;
    snapshot.error = error;
    snapshot.stderrTail = stderrTail;
    return snapshot;
  }

  void RegisterActiveJob(HANDLE job)
  {
    std::lock_guard<std::mutex> lock(processMutex);
    activeJob = job;
    if (WaitForSingleObject(cancelEvent.Get(), 0) == WAIT_OBJECT_0) {
      TerminateJobObject(activeJob, ERROR_CANCELLED);
    }
  }

  void ClearActiveJob(HANDLE job) noexcept
  {
    std::lock_guard<std::mutex> lock(processMutex);
    if (activeJob == job) {
      activeJob = nullptr;
    }
  }

  bool IsCancellationRequested() const noexcept
  {
    return WaitForSingleObject(cancelEvent.Get(), 0) == WAIT_OBJECT_0;
  }

  bool PaceUntil(std::chrono::steady_clock::time_point deadline) const
  {
    for (;;) {
      const auto now = std::chrono::steady_clock::now();
      if (now >= deadline) {
        return !IsCancellationRequested();
      }

      const auto remaining =
        std::chrono::duration_cast<std::chrono::nanoseconds>(deadline - now);
      std::uint64_t waitMs =
        (static_cast<std::uint64_t>(remaining.count()) + 999'999ull) /
        1'000'000ull;
      waitMs = std::max<std::uint64_t>(1, waitMs);
      waitMs = std::min<std::uint64_t>(waitMs, 1'000);
      const DWORD result = WaitForSingleObject(
        cancelEvent.Get(), static_cast<DWORD>(waitMs));
      if (result == WAIT_OBJECT_0 || result == WAIT_FAILED) {
        return false;
      }
    }
  }

  void PublishFrame(std::vector<std::uint8_t> pixels,
                    std::uint64_t frameIndex,
                    std::uint32_t width,
                    std::uint32_t height)
  {
    DecodedMovieFrame frame;
    frame.sequence = frameIndex + 1;
    frame.presentationTime = std::chrono::nanoseconds(
      (frameIndex * kNanosecondsPerSecond) / kOutputFramesPerSecond);
    frame.width = width;
    frame.height = height;
    frame.stride = width * 4u;
    frame.bgra = std::move(pixels);

    std::lock_guard<std::mutex> lock(stateMutex);
    while (frames.size() >= queueCapacity) {
      frames.pop_front();
      ++droppedFrames;
    }
    frames.push_back(std::move(frame));
    publishedFrames = frameIndex + 1;
  }

  void AppendStderr(const char* bytes, std::size_t byteCount)
  {
    std::lock_guard<std::mutex> lock(stateMutex);
    if (byteCount >= kMaximumStderrTailBytes) {
      stderrTail.assign(
        bytes + (byteCount - kMaximumStderrTailBytes),
        kMaximumStderrTailBytes);
      return;
    }
    if (stderrTail.size() + byteCount > kMaximumStderrTailBytes) {
      stderrTail.erase(
        0, stderrTail.size() + byteCount - kMaximumStderrTailBytes);
    }
    stderrTail.append(bytes, byteCount);
  }

  void DrainStderr(HANDLE pipe)
  {
    char buffer[4096];
    for (;;) {
      DWORD read = 0;
      if (!ReadFile(pipe, buffer, sizeof(buffer), &read, nullptr) || read == 0) {
        return;
      }
      AppendStderr(buffer, read);
    }
  }

  std::string StderrSummary() const
  {
    std::lock_guard<std::mutex> lock(stateMutex);
    std::string summary = stderrTail;
    while (!summary.empty() &&
           (summary.back() == '\r' || summary.back() == '\n' ||
            summary.back() == ' ' || summary.back() == '\t')) {
      summary.pop_back();
    }
    constexpr std::size_t kSummaryLimit = 2048;
    if (summary.size() > kSummaryLimit) {
      summary.erase(0, summary.size() - kSummaryLimit);
    }
    return summary;
  }

  WorkerOutcome Failed(const std::string& message,
                       DWORD errorCode = ERROR_SUCCESS,
                       DWORD exitCode = 0) const
  {
    WorkerOutcome outcome;
    outcome.state = FfmpegDecoderState::Failed;
    outcome.nativeError = errorCode;
    outcome.childExitCode = exitCode;
    outcome.error = message;
    const std::string stderrSummary = StderrSummary();
    if (!stderrSummary.empty()) {
      outcome.error += "\nFFmpeg: ";
      outcome.error += stderrSummary;
    }
    return outcome;
  }

  WorkerOutcome Cancelled() const
  {
    WorkerOutcome outcome;
    outcome.state = FfmpegDecoderState::Cancelled;
    return outcome;
  }

  WorkerOutcome Run(const FfmpegDecodeRequest& request)
  {
    DWORD errorCode = ERROR_SUCCESS;
    std::string validationError;
    if (!ValidateRegularFile(request.ffmpegExecutable, "FFmpeg executable",
                             validationError, errorCode)) {
      return Failed(validationError, errorCode);
    }
    if (!ValidateRegularFile(request.inputFile, "XMV input",
                             validationError, errorCode)) {
      return Failed(validationError, errorCode);
    }
    if (IsCancellationRequested()) {
      return Cancelled();
    }

    ChildSession child(*this);
    SECURITY_ATTRIBUTES inheritable{};
    inheritable.nLength = sizeof(inheritable);
    inheritable.bInheritHandle = TRUE;

    UniqueHandle stdoutWrite;
    HANDLE rawRead = nullptr;
    HANDLE rawWrite = nullptr;
    if (!CreatePipe(&rawRead, &rawWrite, &inheritable, 0)) {
      errorCode = GetLastError();
      return Failed(FailureMessage("CreatePipe(stdout)", errorCode),
                    errorCode);
    }
    child.stdoutRead.Reset(rawRead);
    stdoutWrite.Reset(rawWrite);
    if (!SetHandleInformation(child.stdoutRead.Get(), HANDLE_FLAG_INHERIT, 0)) {
      errorCode = GetLastError();
      return Failed(
        FailureMessage("SetHandleInformation(stdout)", errorCode), errorCode);
    }

    UniqueHandle stderrWrite;
    rawRead = nullptr;
    rawWrite = nullptr;
    if (!CreatePipe(&rawRead, &rawWrite, &inheritable, 0)) {
      errorCode = GetLastError();
      return Failed(FailureMessage("CreatePipe(stderr)", errorCode),
                    errorCode);
    }
    child.stderrRead.Reset(rawRead);
    stderrWrite.Reset(rawWrite);
    if (!SetHandleInformation(child.stderrRead.Get(), HANDLE_FLAG_INHERIT, 0)) {
      errorCode = GetLastError();
      return Failed(
        FailureMessage("SetHandleInformation(stderr)", errorCode), errorCode);
    }

    UniqueHandle nullInput(CreateFileW(
      L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &inheritable,
      OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
    if (!nullInput) {
      errorCode = GetLastError();
      return Failed(FailureMessage("CreateFileW(NUL)", errorCode), errorCode);
    }

    child.job.Reset(CreateJobObjectW(nullptr, nullptr));
    if (!child.job) {
      errorCode = GetLastError();
      return Failed(FailureMessage("CreateJobObjectW", errorCode), errorCode);
    }
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION jobLimits{};
    jobLimits.BasicLimitInformation.LimitFlags =
      JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (!SetInformationJobObject(
          child.job.Get(), JobObjectExtendedLimitInformation, &jobLimits,
          sizeof(jobLimits))) {
      errorCode = GetLastError();
      return Failed(FailureMessage("SetInformationJobObject", errorCode),
                    errorCode);
    }

    ProcThreadAttributeList attributes;
    if (!attributes.Initialize(errorCode)) {
      return Failed(
        FailureMessage("InitializeProcThreadAttributeList", errorCode),
        errorCode);
    }
    HANDLE inheritedHandles[] = {
      stdoutWrite.Get(), stderrWrite.Get(), nullInput.Get()};
    if (!attributes.SetInheritedHandles(
          inheritedHandles, std::size(inheritedHandles), errorCode)) {
      return Failed(
        FailureMessage("UpdateProcThreadAttribute(handle list)", errorCode),
        errorCode);
    }

    STARTUPINFOEXW startup{};
    startup.StartupInfo.cb = sizeof(startup);
    startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    startup.StartupInfo.hStdOutput = stdoutWrite.Get();
    startup.StartupInfo.hStdError = stderrWrite.Get();
    startup.StartupInfo.hStdInput = nullInput.Get();
    startup.lpAttributeList = attributes.Get();

    const std::wstring commandLineText = BuildFfmpegCommandLine(request);
    if (commandLineText.size() >= 32'767) {
      return Failed("FFmpeg command line exceeds the Win32 32,767-character limit",
                    ERROR_FILENAME_EXCED_RANGE);
    }
    std::vector<wchar_t> commandLine(commandLineText.begin(),
                                     commandLineText.end());
    commandLine.push_back(L'\0');

    PROCESS_INFORMATION processInfo{};
    const DWORD creationFlags = CREATE_NO_WINDOW | CREATE_SUSPENDED |
                                CREATE_UNICODE_ENVIRONMENT |
                                EXTENDED_STARTUPINFO_PRESENT;
    if (!CreateProcessW(
          request.ffmpegExecutable.c_str(), commandLine.data(), nullptr,
          nullptr, TRUE, creationFlags, nullptr, nullptr,
          &startup.StartupInfo, &processInfo)) {
      errorCode = GetLastError();
      return Failed(FailureMessage("CreateProcessW(FFmpeg)", errorCode),
                    errorCode);
    }

    child.process.Reset(processInfo.hProcess);
    UniqueHandle primaryThread(processInfo.hThread);
    if (!AssignProcessToJobObject(child.job.Get(), child.process.Get())) {
      errorCode = GetLastError();
      TerminateProcess(child.process.Get(), errorCode);
      return Failed(FailureMessage("AssignProcessToJobObject", errorCode),
                    errorCode);
    }
    child.RegisterJob();

    // The parent must not retain a writer. With the explicit inherited-handle
    // list, EOF is now guaranteed when the Job is empty.
    stdoutWrite.Reset();
    stderrWrite.Reset();
    nullInput.Reset();

    if (IsCancellationRequested()) {
      return Cancelled();
    }
    try {
      child.stderrDrain = std::thread(
        [this, pipe = child.stderrRead.Get()] { DrainStderr(pipe); });
    } catch (const std::exception& exception) {
      return Failed(std::string("could not create the stderr drain thread: ") +
                    exception.what());
    }

    if (ResumeThread(primaryThread.Get()) == static_cast<DWORD>(-1)) {
      errorCode = GetLastError();
      return Failed(FailureMessage("ResumeThread(FFmpeg)", errorCode),
                    errorCode);
    }
    primaryThread.Reset();

    {
      std::lock_guard<std::mutex> lock(stateMutex);
      state = FfmpegDecoderState::Running;
    }

    const std::size_t frameByteCount = static_cast<std::size_t>(
      static_cast<std::uint64_t>(request.width) * request.height * 4ull);
    std::uint64_t frameIndex = 0;
    bool playbackClockStarted = false;
    std::chrono::steady_clock::time_point playbackEpoch{};
    PipeReadResult lastRead;

    for (;;) {
      std::vector<std::uint8_t> pixels;
      try {
        pixels.resize(frameByteCount);
      } catch (const std::bad_alloc&) {
        return Failed("could not allocate a decoded BGRA frame",
                      ERROR_NOT_ENOUGH_MEMORY);
      }

      lastRead = ReadCompleteFrame(
        child.stdoutRead.Get(), pixels.data(), pixels.size());
      if (lastRead.kind != PipeReadKind::Complete) {
        break;
      }
      if (!playbackClockStarted) {
        playbackEpoch = std::chrono::steady_clock::now();
        playbackClockStarted = true;
      }
      const auto presentationTime = std::chrono::nanoseconds(
        (frameIndex * kNanosecondsPerSecond) / kOutputFramesPerSecond);
      if (!PaceUntil(playbackEpoch + presentationTime)) {
        return Cancelled();
      }
      PublishFrame(std::move(pixels), frameIndex, request.width,
                   request.height);
      ++frameIndex;
    }

    if (IsCancellationRequested()) {
      return Cancelled();
    }
    if (lastRead.kind == PipeReadKind::PartialFrame) {
      std::ostringstream message;
      message << "FFmpeg stdout ended after " << lastRead.bytesRead
              << " bytes of a " << frameByteCount << "-byte BGRA frame";
      child.Finalize();
      return Failed(message.str(), lastRead.nativeError);
    }
    if (lastRead.kind == PipeReadKind::Failed) {
      const std::string message =
        FailureMessage("ReadFile(FFmpeg stdout)", lastRead.nativeError);
      child.Finalize();
      return Failed(message, lastRead.nativeError);
    }

    HANDLE waitHandles[] = {child.process.Get(), cancelEvent.Get()};
    const DWORD waitResult =
      WaitForMultipleObjects(2, waitHandles, FALSE, kChildExitTimeoutMs);
    if (waitResult == WAIT_OBJECT_0 + 1) {
      return Cancelled();
    }
    if (waitResult == WAIT_TIMEOUT) {
      child.Finalize();
      return Failed("FFmpeg closed stdout but did not exit within 10 seconds",
                    WAIT_TIMEOUT);
    }
    if (waitResult == WAIT_FAILED) {
      errorCode = GetLastError();
      child.Finalize();
      return Failed(FailureMessage("WaitForMultipleObjects(FFmpeg)",
                                   errorCode),
                    errorCode);
    }

    DWORD exitCode = 0;
    if (!GetExitCodeProcess(child.process.Get(), &exitCode)) {
      errorCode = GetLastError();
      child.Finalize();
      return Failed(FailureMessage("GetExitCodeProcess(FFmpeg)", errorCode),
                    errorCode);
    }

    child.Finalize();
    if (IsCancellationRequested()) {
      return Cancelled();
    }
    if (exitCode != 0) {
      std::ostringstream message;
      message << "FFmpeg exited with code " << exitCode;
      return Failed(message.str(), ERROR_SUCCESS, exitCode);
    }

    WorkerOutcome outcome;
    outcome.state = FfmpegDecoderState::Completed;
    outcome.childExitCode = exitCode;
    return outcome;
  }

  void WorkerMain(const FfmpegDecodeRequest& request) noexcept
  {
    WorkerOutcome outcome;
    try {
      outcome = Run(request);
    } catch (const std::exception& exception) {
      outcome = Failed(std::string("FFmpeg worker exception: ") +
                       exception.what());
    } catch (...) {
      outcome = Failed("FFmpeg worker failed with an unknown exception");
    }

    {
      std::lock_guard<std::mutex> lock(stateMutex);
      state = outcome.state;
      nativeError = outcome.nativeError;
      childExitCode = outcome.childExitCode;
      error = std::move(outcome.error);
      workerExited = true;
    }
    stateChanged.notify_all();
  }

  mutable std::mutex stateMutex;
  std::condition_variable stateChanged;
  FfmpegDecoderState state = FfmpegDecoderState::Idle;
  std::uint64_t publishedFrames = 0;
  std::uint64_t droppedFrames = 0;
  DWORD nativeError = ERROR_SUCCESS;
  DWORD childExitCode = 0;
  std::string error;
  std::string stderrTail;
  std::deque<DecodedMovieFrame> frames;
  std::size_t queueCapacity = 3;
  bool workerExited = true;

  std::mutex lifecycleMutex;
  std::thread worker;
  UniqueHandle cancelEvent;

  std::mutex processMutex;
  HANDLE activeJob = nullptr; // Owned by the worker's ChildSession.
};

FfmpegProcessDecoder::FfmpegProcessDecoder()
  : impl_(std::make_unique<Impl>())
{
}

FfmpegProcessDecoder::~FfmpegProcessDecoder() = default;

bool FfmpegProcessDecoder::Start(const FfmpegDecodeRequest& request,
                                 std::string* error)
{
  return impl_->Start(request, error);
}

void FfmpegProcessDecoder::Cancel() noexcept
{
  impl_->Cancel();
}

bool FfmpegProcessDecoder::TryTakeLatestFrame(DecodedMovieFrame& frame)
{
  return impl_->TryTakeLatestFrame(frame);
}

FfmpegDecoderSnapshot FfmpegProcessDecoder::Snapshot() const
{
  return impl_->Snapshot();
}

bool FfmpegProcessDecoder::WaitForStop(std::chrono::milliseconds timeout)
{
  return impl_->WaitForStop(timeout);
}

} // namespace reburn::movies
