#ifndef REBURN_ORIGINAL_GUEST_IMAGE_WIN32_H
#define REBURN_ORIGINAL_GUEST_IMAGE_WIN32_H

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "../xbe/xbe_image.h"

namespace reburn::original {

// Owns one XBE image mapped at its original 32-bit virtual addresses. Mapping
// and finalizing protections do not execute any title code.
class GuestImage {
public:
  GuestImage() = default;
  ~GuestImage();

  GuestImage(const GuestImage &) = delete;
  GuestImage &operator=(const GuestImage &) = delete;
  GuestImage(GuestImage &&other) = delete;
  GuestImage &operator=(GuestImage &&other) = delete;

  bool Map(
    const xbe::Image &image,
    xbe::ByteView source,
    std::string &error
  );
  bool FinalizeProtections(const xbe::Image &image, std::string &error);
  void Reset() noexcept;

  bool mapped() const noexcept { return allocation_ != nullptr; }
  bool protectionsFinalized() const noexcept { return finalized_; }
  std::uint32_t baseAddress() const noexcept { return baseAddress_; }
  std::uint32_t size() const noexcept { return size_; }

private:
  void *allocation_ = nullptr;
  std::uint32_t baseAddress_ = 0;
  std::uint32_t size_ = 0;
  bool finalized_ = false;
  bool usesLoaderImage_ = false;
  std::vector<std::uint8_t> hostHeaderBackup_;
  std::vector<std::uint8_t> guestHeader_;
};

} // namespace reburn::original

#endif // REBURN_ORIGINAL_GUEST_IMAGE_WIN32_H
