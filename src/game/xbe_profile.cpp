#include "xbe_profile.h"

#include <Windows.h>
#include <bcrypt.h>

#include <algorithm>
#include <array>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <vector>

namespace reburn::b3::profile {
namespace {

constexpr std::array<unsigned char, 32> kNtscU10Sha256 = {
  0x9F, 0x49, 0x7A, 0xCD, 0x82, 0xAD, 0xB8, 0xED,
  0xFB, 0x72, 0xCC, 0x31, 0xAE, 0xEB, 0x35, 0x01,
  0x0B, 0x45, 0xD3, 0x2B, 0x13, 0xA3, 0xF1, 0xFC,
  0x65, 0x40, 0x71, 0x7F, 0xF2, 0x4D, 0x13, 0xF9,
};

std::string HexDigest(const std::array<unsigned char, 32> &digest)
{
  std::ostringstream output;
  output << std::hex << std::uppercase << std::setfill('0');
  for (const unsigned char byte : digest) {
    output << std::setw(2) << static_cast<unsigned int>(byte);
  }
  return output.str();
}

bool HashFile(
  const std::filesystem::path &path,
  std::array<unsigned char, 32> &digest,
  std::string &error
)
{
  BCRYPT_ALG_HANDLE algorithm = nullptr;
  BCRYPT_HASH_HANDLE hash = nullptr;
  std::vector<unsigned char> hashObject;

  auto cleanup = [&]() {
    if (hash != nullptr) {
      BCryptDestroyHash(hash);
    }
    if (algorithm != nullptr) {
      BCryptCloseAlgorithmProvider(algorithm, 0);
    }
  };

  if (BCryptOpenAlgorithmProvider(
        &algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0) {
    error = "Windows could not initialize SHA-256.";
    cleanup();
    return false;
  }

  DWORD objectLength = 0;
  DWORD resultLength = 0;
  if (BCryptGetProperty(
        algorithm,
        BCRYPT_OBJECT_LENGTH,
        reinterpret_cast<PUCHAR>(&objectLength),
        sizeof(objectLength),
        &resultLength,
        0) < 0 || objectLength == 0) {
    error = "Windows could not query SHA-256 state size.";
    cleanup();
    return false;
  }

  hashObject.resize(objectLength);
  if (BCryptCreateHash(
        algorithm,
        &hash,
        hashObject.data(),
        static_cast<ULONG>(hashObject.size()),
        nullptr,
        0,
        0) < 0) {
    error = "Windows could not create a SHA-256 operation.";
    cleanup();
    return false;
  }

  std::ifstream input(path, std::ios::binary);
  if (!input) {
    error = "Could not open the selected default.xbe for verification.";
    cleanup();
    return false;
  }

  std::array<char, 64 * 1024> buffer = {};
  while (input) {
    input.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
    const std::streamsize count = input.gcount();
    if (count > 0 && BCryptHashData(
          hash,
          reinterpret_cast<PUCHAR>(buffer.data()),
          static_cast<ULONG>(count),
          0) < 0) {
      error = "Windows could not hash the selected default.xbe.";
      cleanup();
      return false;
    }
  }
  if (!input.eof()) {
    error = "Could not read the complete selected default.xbe.";
    cleanup();
    return false;
  }

  if (BCryptFinishHash(
        hash,
        digest.data(),
        static_cast<ULONG>(digest.size()),
        0) < 0) {
    error = "Windows could not finish SHA-256 verification.";
    cleanup();
    return false;
  }

  cleanup();
  return true;
}

} // namespace

bool VerifyNtscU10Xbe(
  const std::filesystem::path &xbePath,
  std::string &error
)
{
  std::array<unsigned char, 32> digest = {};
  if (!HashFile(xbePath, digest, error)) {
    return false;
  }

  if (!std::equal(digest.begin(), digest.end(), kNtscU10Sha256.begin())) {
    error =
      "The selected default.xbe is not the supported Burnout 3 NTSC-U 1.0 "
      "image. SHA-256: " + HexDigest(digest);
    return false;
  }

  error.clear();
  return true;
}

} // namespace reburn::b3::profile
