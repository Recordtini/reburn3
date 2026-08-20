#pragma once

#include <windows.h>

#include <cstddef>
#include <cstdint>
#include <mutex>
#include <vector>

namespace reburn::movies {

// A non-owning view of a top-down BGRA frame. Row zero must be the top row and
// strideBytes must be at least width * 4. SubmitFrame copies the pixels before
// returning, so the decoder may immediately reuse its buffer.
struct BgraFrameView {
  const std::uint8_t* pixels = nullptr;
  std::uint32_t width = 0;
  std::uint32_t height = 0;
  std::size_t strideBytes = 0;
};

struct BgraColor {
  std::uint8_t blue = 0;
  std::uint8_t green = 0;
  std::uint8_t red = 0;
  std::uint8_t alpha = 255;
};

// Launcher-owned video surface displayed as a sibling above the Cxbx child.
//
// Create, Destroy, Show, Hide, ResizeToCxbxChild, and ReassertZOrder must be
// called on the UI thread. SubmitFrame, SubmitSolidColor, and ClearFrame may be
// called by a decoder thread. The object must outlive its child window.
class MovieOverlay final {
public:
  // Posted directly to the overlay window when a decoder submits a new frame.
  // The overlay's window procedure consumes it; the launcher need not forward
  // this message from its parent window procedure.
  static constexpr UINT kFrameReadyMessage = WM_APP + 0x3B3;

  MovieOverlay() = default;
  ~MovieOverlay();

  MovieOverlay(const MovieOverlay&) = delete;
  MovieOverlay& operator=(const MovieOverlay&) = delete;
  MovieOverlay(MovieOverlay&&) = delete;
  MovieOverlay& operator=(MovieOverlay&&) = delete;

  // parentWindow must be the Reburn launcher window and cxbxChildWindow must be
  // its direct Cxbx child. The new overlay starts visible and covers the Cxbx
  // child's current bounds.
  bool Create(HWND parentWindow, HWND cxbxChildWindow);
  bool Destroy() noexcept;

  bool Show() noexcept;
  bool Hide() noexcept;

  // Resizes the overlay to the Cxbx child's bounds in parent-client
  // coordinates and keeps it at the top of the sibling z-order.
  bool ResizeToCxbxChild() noexcept;
  bool ReassertZOrder() noexcept;

  // Copies a top-down BGRA frame and asynchronously schedules presentation on
  // the UI thread. Multiple outstanding frames coalesce to the newest one.
  bool SubmitFrame(const BgraFrameView& frame);

  // Convenience diagnostic path that submits a single solid BGRA frame.
  bool SubmitSolidColor(
    std::uint32_t width,
    std::uint32_t height,
    BgraColor color
  );

  // Removes the current image; the overlay remains visible and paints black.
  bool ClearFrame() noexcept;

  HWND WindowHandle() const noexcept;
  bool IsCreated() const noexcept;
  bool IsUiThread() const noexcept;

private:
  struct FrameBuffer {
    std::vector<std::uint8_t> pixels;
    std::uint32_t width = 0;
    std::uint32_t height = 0;

    bool HasPixels() const noexcept
    {
      return width != 0 && height != 0 && !pixels.empty();
    }
  };

  static constexpr const wchar_t* kWindowClassName =
    L"Reburn3MovieOverlayWindow";

  static bool EnsureWindowClass(HINSTANCE instance) noexcept;
  static LRESULT CALLBACK WindowProc(
    HWND window,
    UINT message,
    WPARAM wParam,
    LPARAM lParam
  );

  bool SubmitOwnedFrame(FrameBuffer&& frame) noexcept;
  bool HandleUiMessage(
    HWND window,
    UINT message,
    WPARAM wParam,
    LPARAM lParam,
    LRESULT& result
  ) noexcept;
  void PresentLatestFrame(HWND window) noexcept;
  void Paint(HWND window) noexcept;
  void OnWindowDestroyed(HWND window) noexcept;

  mutable std::mutex stateMutex_;
  HWND parentWindow_ = nullptr;
  HWND cxbxChildWindow_ = nullptr;
  HWND window_ = nullptr;
  DWORD uiThreadId_ = 0;
  bool frameMessagePending_ = false;
  FrameBuffer pendingFrame_;

  // Accessed only by the UI thread after Create succeeds.
  FrameBuffer displayedFrame_;
};

} // namespace reburn::movies
