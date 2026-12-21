#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

// Passphrase encryption for a secret at rest (the SSH device key).
//
// Format "CSK1", all integers little-endian:
//
//   offset size
//   0      4    magic "CSK1"
//   4      1    KDF id: 1 = PBKDF2-HMAC-SHA256
//   5      4    KDF iterations
//   9      16   salt (random)
//   25     12   AES-GCM nonce (random)
//   37     16   passphrase check: bytes 32..47 of the KDF output
//   53     16   AES-GCM tag
//   69     n    ciphertext
//
// The KDF derives 48 bytes: the first 32 are the AES-256-GCM key, the last
// 16 are stored as the passphrase check, so a wrong passphrase can be told
// apart from a damaged blob. Bytes 0..52 are the GCM additional data, so the
// header can't be changed either. The iteration count is stored per blob and
// can be raised for new blobs without breaking old ones.
namespace keyvault {

constexpr size_t kHeaderSize = 53;
constexpr size_t kTagSize = 16;
constexpr uint32_t kMinIterations = 10000;
constexpr uint32_t kMaxIterations = 10000000;

enum class OpenResult { Ok, WrongPassphrase, Corrupt };

// Fills out with len cryptographically random bytes.
using RandomFn = std::function<bool(uint8_t* out, size_t len)>;
RandomFn systemRandom();

bool seal(const std::string& plain, const std::string& passphrase, uint32_t iterations, std::vector<uint8_t>& out,
          const RandomFn& random = systemRandom());

OpenResult open(const std::vector<uint8_t>& blob, const std::string& passphrase, std::string& plain);

// KDF iterations in a blob, or 0 when it isn't one.
uint32_t iterations(const std::vector<uint8_t>& blob);

// How many iterations take about targetMs here, measured with nowMs.
uint32_t calibrate(uint32_t targetMs, const std::function<uint32_t()>& nowMs);

// Overwrite a secret before it is freed.
void wipe(std::string& s);
void wipe(std::vector<uint8_t>& v);

}  // namespace keyvault
