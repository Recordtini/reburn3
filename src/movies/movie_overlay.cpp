#include "movies/movie_overlay.h"

#include <algorithm>
#include <cstring>
#include <limits>
#include <new>
#include <utility>

namespace reburn::movies {
namespace {

bool CalculateFrameSize(
  std::uint32_t width,
  std::uint32_t height,
  std::size_t& rowBytes,
  std::size_t& frameBytes
) noexcept
{
  if (width == 0 || height == 0) {
    return false;
  }

  constexpr std::uint32_t kMaximumGdiDimension =
    static_cast<std::uint32_t>((std::numeric_limits<LONG>::max)());
  if (width > kMaximumGdiDimension || height > kMaximumGdiDimension) {
    return false;
  }

  constexpr std::size_t kBytesPerPixel = 4;
  if (width > (std::numeric_limits<std::size_t>::max)() / kBytesPerPixel) {
    return false;
  }

  rowBytes = static_cast<std::size_t>(width) * kBytesPerPixel;
  if (height > (std::numeric_limits<std::size_t>::max)() / rowBytes) {
    return false;
  }

  frameBytes = static_cast<std::size_t>(height) * rowBytes;
  return true;
}

} // namespace

MovieOverlay::~MovieOverlay()
{
  // Launcher integration owns this object on the UI thread. Destroy returns
  // false rather than attempting the illegal cross-thread DestroyWindow call
  // if that lifetime contract is broken.
  Destroy();
}

bool MovieOverlay::EnsureWindowClass(HINSTANCE instance) noexcept
{
  WNDCLASSEXW windowClass = {};
  windowClass.cbSize = sizeof(windowClass);
  windowClass.style = CS_HREDRAW | CS_VREDRAW;
  windowClass.lpfnWndProc = &MovieOverlay::WindowProc;
  windowClass.hInstance = instance;
  windowClass.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
  windowClass.hbrBackground = nullptr;
  windowClass.lpszClassName = kWindowClassName;

  if (RegisterClassExW(&windowClass) != 0) {
    return true;
  }

  return GetLastError() == ERROR_CLASS_ALREADY_EXISTS;
}

bool MovieOverlay::Create(HWND parentWindow, HWND cxbxChildWindow)
{
  if (!IsWindow(parentWindow) || !IsWindow(cxbxChildWindow) ||
      GetParent(cxbxChildWindow) != parentWindow) {
    return false;
  }

  {
    std::lock_guard<std::mutex> lock(stateMutex_);
    if (window_ != nullptr) {
      return false;
    }
  }

  HINSTANCE instance = GetModuleHandleW(nullptr);
  if (instance == nullptr || !EnsureWindowClass(instance)) {
    return false;
  }

  const DWORD uiThreadId = GetCurrentThreadId();
  HWND window = CreateWindowExW(
    WS_EX_NOACTIVATE,
    kWindowClassName,
    L"",
    WS_CHILD | WS_VISIBLE,
    0,
    0,
    0,
    0,
    parentWindow,
    nullptr,
    instance,
    this
  );
  if (window == nullptr) {
    return false;
  }

  {
    std::lock_guard<std::mutex> lock(stateMutex_);
    parentWindow_ = parentWindow;
    cxbxChildWindow_ = cxbxChildWindow;
    window_ = window;
    uiThreadId_ = uiThreadId;
    frameMessagePending_ = false;
    pendingFrame_ = {};
  }

  if (!ResizeToCxbxChild()) {
    Destroy();
    return false;
  }

  return true;
}

bool MovieOverlay::Destroy() noexcept
{
  HWND window = nullptr;
  {
    std::lock_guard<std::mutex> lock(stateMutex_);
    if (window_ == nullptr) {
      return true;
    }
    if (uiThreadId_ != GetCurrentThreadId()) {
      OutputDebugStringW(
        L"[Reburn] MovieOverlay::Destroy must run on the UI thread.\n"
      );
      return false;
    }

    window = window_;
    // Stop decoder threads from posting any more work before DestroyWindow
    // starts delivering teardown messages.
    window_ = nullptr;
    frameMessagePending_ = false;
    pendingFrame_ = {};
  }

  const bool destroyed = !IsWindow(window) || DestroyWindow(window) != FALSE;

  if (!destroyed) {
    // Keep the object/window association intact so the owner can retry instead
    // of leaving a live window with a dangling GWLP_USERDATA pointer.
    std::lock_guard<std::mutex> lock(stateMutex_);
    window_ = window;
    return false;
  }

  {
    std::lock_guard<std::mutex> lock(stateMutex_);
    parentWindow_ = nullptr;
    cxbxChildWindow_ = nullptr;
    uiThreadId_ = 0;
  }
  displayedFrame_ = {};
  return destroyed;
}

bool MovieOverlay::Show() noexcept
{
  if (!IsUiThread()) {
    return false;
  }

  const HWND window = WindowHandle();
  if (window == nullptr || !IsWindow(window)) {
    return false;
  }

  ShowWindow(window, SW_SHOWNOACTIVATE);
  const bool resized = ResizeToCxbxChild();
  InvalidateRect(window, nullptr, FALSE);
  return resized;
}

bool MovieOverlay::Hide() noexcept
{
  if (!IsUiThread()) {
    return false;
  }

  const HWND window = WindowHandle();
  if (window == nullptr || !IsWindow(window)) {
    return false;
  }

  ShowWindow(window, SW_HIDE);
  return true;
}

bool MovieOverlay::ResizeToCxbxChild() noexcept
{
  if (!IsUiThread()) {
    return false;
  }

  HWND parentWindow = nullptr;
  HWND cxbxChildWindow = nullptr;
  HWND window = nullptr;
  {
    std::lock_guard<std::mutex> lock(stateMutex_);
    parentWindow = parentWindow_;
    cxbxChildWindow = cxbxChildWindow_;
    window = window_;
  }

  if (!IsWindow(parentWindow) || !IsWindow(cxbxChildWindow) ||
      !IsWindow(window) || GetParent(cxbxChildWindow) != parentWindow) {
    return false;
  }

  RECT childBounds = {};
  if (!GetWindowRect(cxbxChildWindow, &childBounds)) {
    return false;
  }

  SetLastError(ERROR_SUCCESS);
  const int mapped = MapWindowPoints(
    HWND_DESKTOP,
    parentWindow,
    reinterpret_cast<POINT*>(&childBounds),
    2
  );
  if (mapped == 0 && GetLastError() != ERROR_SUCCESS) {
    return false;
  }

  const int width = std::max<LONG>(0, childBounds.right - childBounds.left);
  const int height = std::max<LONG>(0, childBounds.bottom - childBounds.top);
  if (!SetWindowPos(
        window,
        HWND_TOP,
        childBounds.left,
        childBounds.top,
        width,
        height,
        SWP_NOACTIVATE
      )) {
    return false;
  }

  InvalidateRect(window, nullptr, FALSE);
  return true;
}

bool MovieOverlay::ReassertZOrder() noexcept
{
  if (!IsUiThread()) {
    return false;
  }

  const HWND window = WindowHandle();
  if (window == nullptr || !IsWindow(window)) {
    return false;
  }

  return SetWindowPos(
           window,
           HWND_TOP,
           0,
           0,
           0,
           0,
           SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE
         ) != FALSE;
}

bool MovieOverlay::SubmitFrame(const BgraFrameView& frame)
{
  std::size_t rowBytes = 0;
  std::size_t frameBytes = 0;
  if (frame.pixels == nullptr ||
      !CalculateFrameSize(frame.width, frame.height, rowBytes, frameBytes) ||
      frame.strideBytes < rowBytes) {
    return false;
  }

  FrameBuffer ownedFrame;
  try {
    ownedFrame.pixels.resize(frameBytes);
  } catch (const std::bad_alloc&) {
    return false;
  }
  ownedFrame.width = frame.width;
  ownedFrame.height = frame.height;

  for (std::uint32_t row = 0; row < frame.height; ++row) {
    std::memcpy(
      ownedFrame.pixels.data() + static_cast<std::size_t>(row) * rowBytes,
      frame.pixels + static_cast<std::size_t>(row) * frame.strideBytes,
      rowBytes
    );
  }

  return SubmitOwnedFrame(std::move(ownedFrame));
}

bool MovieOverlay::SubmitSolidColor(
  std::uint32_t width,
  std::uint32_t height,
  BgraColor color
)
{
  std::size_t rowBytes = 0;
  std::size_t frameBytes = 0;
  if (!CalculateFrameSize(width, height, rowBytes, frameBytes)) {
    return false;
  }

  FrameBuffer frame;
  try {
    frame.pixels.resize(frameBytes);
  } catch (const std::bad_alloc&) {
    return false;
  }
  frame.width = width;
  frame.height = height;

  for (std::size_t offset = 0; offset < frameBytes; offset += 4) {
    frame.pixels[offset + 0] = color.blue;
    frame.pixels[offset + 1] = color.green;
    frame.pixels[offset + 2] = color.red;
    frame.pixels[offset + 3] = color.alpha;
  }

  return SubmitOwnedFrame(std::move(frame));
}

bool MovieOverlay::ClearFrame() noexcept
{
  return SubmitOwnedFrame(FrameBuffer{});
}

bool MovieOverlay::SubmitOwnedFrame(FrameBuffer&& frame) noexcept
{
  std::lock_guard<std::mutex> lock(stateMutex_);
  if (window_ == nullptr || !IsWindow(window_)) {
    return false;
  }

  pendingFrame_ = std::move(frame);
  if (frameMessagePending_) {
    return true;
  }

  frameMessagePending_ = true;
  if (!PostMessageW(window_, kFrameReadyMessage, 0, 0)) {
    frameMessagePending_ = false;
    return false;
  }

  return true;
}

HWND MovieOverlay::WindowHandle() const noexcept
{
  std::lock_guard<std::mutex> lock(stateMutex_);
  return window_;
}

bool MovieOverlay::IsCreated() const noexcept
{
  return WindowHandle() != nullptr;
}

bool MovieOverlay::IsUiThread() const noexcept
{
  std::lock_guard<std::mutex> lock(stateMutex_);
  return uiThreadId_ != 0 && uiThreadId_ == GetCurrentThreadId();
}

LRESULT CALLBACK MovieOverlay::WindowProc(
  HWND window,
  UINT message,
  WPARAM wParam,
  LPARAM lParam
)
{
  MovieOverlay* overlay = reinterpret_cast<MovieOverlay*>(
    GetWindowLongPtrW(window, GWLP_USERDATA)
  );

  if (message == WM_NCCREATE) {
    const auto* create = reinterpret_cast<const CREATESTRUCTW*>(lParam);
    overlay = static_cast<MovieOverlay*>(create->lpCreateParams);
    SetWindowLongPtrW(
      window,
      GWLP_USERDATA,
      reinterpret_cast<LONG_PTR>(overlay)
    );
  }

  LRESULT result = 0;
  if (overlay != nullptr &&
      overlay->HandleUiMessage(
        window,
        message,
        wParam,
        lParam,
        result
      )) {
    return result;
  }

  if (message == WM_NCDESTROY && overlay != nullptr) {
    SetWindowLongPtrW(window, GWLP_USERDATA, 0);
    overlay->OnWindowDestroyed(window);
  }

  return DefWindowProcW(window, message, wParam, lParam);
}

bool MovieOverlay::HandleUiMessage(
  HWND window,
  UINT message,
  WPARAM,
  LPARAM,
  LRESULT& result
) noexcept
{
  switch (message) {
  case kFrameReadyMessage:
    PresentLatestFrame(window);
    result = 0;
    return true;

  case WM_PAINT:
    Paint(window);
    result = 0;
    return true;

  case WM_ERASEBKGND:
    // Paint always fills the full client area, including letterbox bars.
    result = 1;
    return true;

  case WM_NCHITTEST:
    result = HTTRANSPARENT;
    return true;

  case WM_MOUSEACTIVATE:
    result = MA_NOACTIVATE;
    return true;

  default:
    return false;
  }
}

void MovieOverlay::PresentLatestFrame(HWND window) noexcept
{
  {
    std::lock_guard<std::mutex> lock(stateMutex_);
    frameMessagePending_ = false;
    displayedFrame_ = std::move(pendingFrame_);
    pendingFrame_ = {};
  }

  InvalidateRect(window, nullptr, FALSE);
}

void MovieOverlay::Paint(HWND window) noexcept
{
  PAINTSTRUCT paint = {};
  HDC deviceContext = BeginPaint(window, &paint);
  if (deviceContext == nullptr) {
    return;
  }

  RECT clientBounds = {};
  GetClientRect(window, &clientBounds);
  FillRect(
    deviceContext,
    &clientBounds,
    static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH))
  );

  const int clientWidth = clientBounds.right - clientBounds.left;
  const int clientHeight = clientBounds.bottom - clientBounds.top;
  if (clientWidth > 0 && clientHeight > 0 && displayedFrame_.HasPixels()) {
    const int sourceWidth = static_cast<int>(displayedFrame_.width);
    const int sourceHeight = static_cast<int>(displayedFrame_.height);

    int destinationWidth = clientWidth;
    int destinationHeight = static_cast<int>(
      static_cast<long long>(clientWidth) * sourceHeight / sourceWidth
    );
    if (destinationHeight > clientHeight) {
      destinationHeight = clientHeight;
      destinationWidth = static_cast<int>(
        static_cast<long long>(clientHeight) * sourceWidth / sourceHeight
      );
    }
    destinationWidth = std::max(1, destinationWidth);
    destinationHeight = std::max(1, destinationHeight);

    const int destinationX = (clientWidth - destinationWidth) / 2;
    const int destinationY = (clientHeight - destinationHeight) / 2;

    BITMAPINFO bitmap = {};
    bitmap.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bitmap.bmiHeader.biWidth = sourceWidth;
    // A negative DIB height makes the buffer top-down instead of the default
    // bottom-up layout.
    bitmap.bmiHeader.biHeight = -sourceHeight;
    bitmap.bmiHeader.biPlanes = 1;
    bitmap.bmiHeader.biBitCount = 32;
    bitmap.bmiHeader.biCompression = BI_RGB;

    SetStretchBltMode(deviceContext, HALFTONE);
    SetBrushOrgEx(deviceContext, 0, 0, nullptr);
    StretchDIBits(
      deviceContext,
      destinationX,
      destinationY,
      destinationWidth,
      destinationHeight,
      0,
      0,
      sourceWidth,
      sourceHeight,
      displayedFrame_.pixels.data(),
      &bitmap,
      DIB_RGB_COLORS,
      SRCCOPY
    );
  }

  EndPaint(window, &paint);
}

void MovieOverlay::OnWindowDestroyed(HWND window) noexcept
{
  std::lock_guard<std::mutex> lock(stateMutex_);
  if (window_ == window) {
    window_ = nullptr;
    parentWindow_ = nullptr;
    cxbxChildWindow_ = nullptr;
    uiThreadId_ = 0;
  }
  frameMessagePending_ = false;
  pendingFrame_ = {};
}

} // namespace reburn::movies
