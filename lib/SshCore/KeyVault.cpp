#include "KeyVault.h"

#include <cstring>

#if defined(ESP_PLATFORM)
#include <esp_random.h>
#include <mbedtls/gcm.h>
#include <mbedtls/md.h>
#include <mbedtls/pkcs5.h>
#include <mbedtls/platform_util.h>
#else
#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/rand.h>
#endif

namespace keyvault {

namespace {

constexpr char kMagic[4] = {'C', 'S', 'K', '1'};
constexpr uint8_t kKdfPbkdf2Sha256 = 1;
constexpr size_t kSaltSize = 16;
constexpr size_t kNonceSize = 12;
constexpr size_t kCheckSize = 16;
constexpr size_t kKeySize = 32;
constexpr size_t kDerivedSize = kKeySize + kCheckSize;
constexpr size_t kOffKdf = 4, kOffIter = 5, kOffSalt = 9, kOffNonce = 25, kOffCheck = 37, kOffTag = 53;
constexpr size_t kOffCipher = kOffTag + kTagSize;

static_assert(kOffCheck + kCheckSize == kHeaderSize, "header layout");

void putU32(uint8_t* p, uint32_t v) {
  for (int i = 0; i < 4; i++) p[i] = static_cast<uint8_t>(v >> (8 * i));
}

uint32_t getU32(const uint8_t* p) {
  return static_cast<uint32_t>(p[0]) | static_cast<uint32_t>(p[1]) << 8 | static_cast<uint32_t>(p[2]) << 16 |
         static_cast<uint32_t>(p[3]) << 24;
}

void secureZero(void* p, size_t n) {
#if defined(ESP_PLATFORM)
  mbedtls_platform_zeroize(p, n);
#else
  OPENSSL_cleanse(p, n);
#endif
}

bool derive(const std::string& pass, const uint8_t* salt, uint32_t iterations, uint8_t out[kDerivedSize]) {
#if defined(ESP_PLATFORM)
  return mbedtls_pkcs5_pbkdf2_hmac_ext(MBEDTLS_MD_SHA256, reinterpret_cast<const unsigned char*>(pass.data()),
                                       pass.size(), salt, kSaltSize, iterations, kDerivedSize, out) == 0;
#else
  return PKCS5_PBKDF2_HMAC(pass.data(), static_cast<int>(pass.size()), salt, kSaltSize, static_cast<int>(iterations),
                           EVP_sha256(), kDerivedSize, out) == 1;
#endif
}

// AES-256-GCM. encrypt: in -> out and tag; decrypt: in + tag -> out.
bool gcm(bool encrypt, const uint8_t* key, const uint8_t* nonce, const uint8_t* aad, size_t aadLen, const uint8_t* in,
         size_t len, uint8_t* out, uint8_t* tag) {
#if defined(ESP_PLATFORM)
  mbedtls_gcm_context ctx;
  mbedtls_gcm_init(&ctx);
  bool ok = mbedtls_gcm_setkey(&ctx, MBEDTLS_CIPHER_ID_AES, key, kKeySize * 8) == 0;
  if (ok && encrypt) {
    ok = mbedtls_gcm_crypt_and_tag(&ctx, MBEDTLS_GCM_ENCRYPT, len, nonce, kNonceSize, aad, aadLen, in, out, kTagSize,
                                   tag) == 0;
  } else if (ok) {
    ok = mbedtls_gcm_auth_decrypt(&ctx, len, nonce, kNonceSize, aad, aadLen, tag, kTagSize, in, out) == 0;
  }
  mbedtls_gcm_free(&ctx);
  return ok;
#else
  EVP_CIPHER_CTX* ctx = EVP_CIPHER_CTX_new();
  if (!ctx) return false;
  int n = 0;
  bool ok = (encrypt ? EVP_EncryptInit_ex(ctx, EVP_aes_256_gcm(), nullptr, nullptr, nullptr)
                     : EVP_DecryptInit_ex(ctx, EVP_aes_256_gcm(), nullptr, nullptr, nullptr)) == 1 &&
            EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_SET_IVLEN, kNonceSize, nullptr) == 1 &&
            (encrypt ? EVP_EncryptInit_ex(ctx, nullptr, nullptr, key, nonce)
                     : EVP_DecryptInit_ex(ctx, nullptr, nullptr, key, nonce)) == 1;
  if (ok && encrypt) {
    ok = EVP_EncryptUpdate(ctx, nullptr, &n, aad, static_cast<int>(aadLen)) == 1 &&
         (len == 0 || EVP_EncryptUpdate(ctx, out, &n, in, static_cast<int>(len)) == 1) &&
         EVP_EncryptFinal_ex(ctx, out + len, &n) == 1 &&
         EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_GET_TAG, kTagSize, tag) == 1;
  } else if (ok) {
    ok = EVP_DecryptUpdate(ctx, nullptr, &n, aad, static_cast<int>(aadLen)) == 1 &&
         (len == 0 || EVP_DecryptUpdate(ctx, out, &n, in, static_cast<int>(len)) == 1) &&
         EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_SET_TAG, kTagSize, tag) == 1 &&
         EVP_DecryptFinal_ex(ctx, out + len, &n) == 1;
  }
  EVP_CIPHER_CTX_free(ctx);
  return ok;
#endif
}

bool constantTimeEqual(const uint8_t* a, const uint8_t* b, size_t n) {
  uint8_t diff = 0;
  for (size_t i = 0; i < n; i++) diff |= static_cast<uint8_t>(a[i] ^ b[i]);
  return diff == 0;
}

}  // namespace

RandomFn systemRandom() {
  return [](uint8_t* out, size_t len) {
#if defined(ESP_PLATFORM)
    esp_fill_random(out, len);  // hardware RNG; Wi-Fi or BT on makes it a true RNG
    return true;
#else
    return RAND_bytes(out, static_cast<int>(len)) == 1;
#endif
  };
}

bool seal(const std::string& plain, const std::string& passphrase, uint32_t iterations, std::vector<uint8_t>& out,
          const RandomFn& random) {
  if (iterations < kMinIterations || iterations > kMaxIterations) return false;
  out.assign(kOffCipher + plain.size(), 0);
  std::memcpy(out.data(), kMagic, sizeof(kMagic));
  out[kOffKdf] = kKdfPbkdf2Sha256;
  putU32(&out[kOffIter], iterations);
  if (!random(&out[kOffSalt], kSaltSize) || !random(&out[kOffNonce], kNonceSize)) return false;

  uint8_t derived[kDerivedSize];
  bool ok = derive(passphrase, &out[kOffSalt], iterations, derived);
  if (ok) {
    std::memcpy(&out[kOffCheck], derived + kKeySize, kCheckSize);
    ok = gcm(true, derived, &out[kOffNonce], out.data(), kHeaderSize, reinterpret_cast<const uint8_t*>(plain.data()),
             plain.size(), &out[kOffCipher], &out[kOffTag]);
  }
  secureZero(derived, sizeof(derived));
  if (!ok) wipe(out);
  return ok;
}

OpenResult open(const std::vector<uint8_t>& blob, const std::string& passphrase, std::string& plain) {
  plain.clear();
  const uint32_t iter = iterations(blob);
  if (iter == 0) return OpenResult::Corrupt;

  uint8_t derived[kDerivedSize];
  if (!derive(passphrase, &blob[kOffSalt], iter, derived)) {
    secureZero(derived, sizeof(derived));
    return OpenResult::Corrupt;
  }
  if (!constantTimeEqual(derived + kKeySize, &blob[kOffCheck], kCheckSize)) {
    secureZero(derived, sizeof(derived));
    return OpenResult::WrongPassphrase;
  }
  const size_t len = blob.size() - kOffCipher;
  std::vector<uint8_t> tag(&blob[kOffTag], &blob[kOffTag] + kTagSize);
  plain.assign(len, '\0');
  const bool ok = gcm(false, derived, &blob[kOffNonce], blob.data(), kHeaderSize, &blob[kOffCipher], len,
                      reinterpret_cast<uint8_t*>(&plain[0]), tag.data());
  secureZero(derived, sizeof(derived));
  if (!ok) {
    wipe(plain);
    return OpenResult::Corrupt;  // right passphrase, but the data or header was changed
  }
  return OpenResult::Ok;
}

uint32_t iterations(const std::vector<uint8_t>& blob) {
  if (blob.size() < kOffCipher || std::memcmp(blob.data(), kMagic, sizeof(kMagic)) != 0) return 0;
  if (blob[kOffKdf] != kKdfPbkdf2Sha256) return 0;
  const uint32_t iter = getU32(&blob[kOffIter]);
  return (iter < kMinIterations || iter > kMaxIterations) ? 0 : iter;
}

uint32_t calibrate(uint32_t targetMs, const std::function<uint32_t()>& nowMs) {
  // Time a short run and scale it; PBKDF2 cost is linear in iterations.
  constexpr uint32_t kProbe = 2000;
  const uint8_t salt[kSaltSize] = {0};
  uint8_t out[kDerivedSize];
  const uint32_t start = nowMs();
  derive("calibration", salt, kProbe, out);
  const uint32_t elapsed = nowMs() - start;
  if (elapsed == 0) return 1000000;  // too fast to measure
  const uint64_t iter = static_cast<uint64_t>(kProbe) * targetMs / elapsed;
  if (iter < kMinIterations) return kMinIterations;
  if (iter > kMaxIterations) return kMaxIterations;
  return static_cast<uint32_t>(iter);
}

void wipe(std::string& s) {
  if (!s.empty()) secureZero(&s[0], s.size());
  s.clear();
}

void wipe(std::vector<uint8_t>& v) {
  if (!v.empty()) secureZero(v.data(), v.size());
  v.clear();
}

}  // namespace keyvault
