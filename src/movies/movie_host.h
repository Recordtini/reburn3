#pragma once

#include <Windows.h>

#include <filesystem>
#include <memory>
#include <string>

namespace reburn::movies {

class MovieOverlay;

// Launcher-side owner of the temporary Cxbx-to-native-movie bridge. The game
// process only publishes lifecycle requests; all path resolution, parsing,
// process creation, decoding, pacing, and presentation stay in Reburn.
class MovieHost final {
public:
  static constexpr UINT kOverlayVisibilityMessage = WM_APP + 0x3B4;

  MovieHost();
  ~MovieHost();

  MovieHost(const MovieHost&) = delete;
  MovieHost& operator=(const MovieHost&) = delete;

  bool Initialize(
    const std::filesystem::path& gameRoot,
    const std::filesystem::path& ffmpegExecutable,
    HWND parentWindow,
    std::string& error
  );
  void Shutdown() noexcept;

  // The overlay is owned by the UI thread. Submission is thread-safe; show
  // and hide requests are posted back to parentWindow and handled here.
  void AttachOverlay(MovieOverlay* overlay) noexcept;
  void DetachOverlay(MovieOverlay* overlay) noexcept;
  bool HandleUiMessage(WPARAM visibility) noexcept;

  bool IsInitialized() const noexcept;
  const std::wstring& IpcBaseName() const noexcept;

private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

} // namespace reburn::movies
