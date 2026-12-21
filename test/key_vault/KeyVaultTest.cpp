#include <gtest/gtest.h>

#include <string>
#include <vector>

#include "KeyVault.h"

namespace {

std::vector<uint8_t> fromHex(const std::string& hex) {
  std::vector<uint8_t> out;
  for (size_t i = 0; i + 1 < hex.size(); i += 2)
    out.push_back(static_cast<uint8_t>(std::stoi(hex.substr(i, 2), nullptr, 16)));
  return out;
}

// Deterministic "random" for the known-answer test: salt 00..0f, nonce 100..111.
keyvault::RandomFn fixedRandom() {
  auto calls = std::make_shared<int>(0);
  return [calls](uint8_t* out, size_t len) {
    const uint8_t base = (*calls)++ == 0 ? 0 : 100;
    for (size_t i = 0; i < len; i++) out[i] = static_cast<uint8_t>(base + i);
    return true;
  };
}

// Made with Python's hashlib.pbkdf2_hmac and cryptography's AESGCM, so the
// format is plain PBKDF2-HMAC-SHA256 + AES-256-GCM that any tool can check.
const char* kKnownBlob =
    "43534b310110270000000102030405060708090a0b0c0d0e0f6465666768696a6b6c6d6e6fde359379ba9768a200e6ffe519481dca4201fb"
    "275a2049bc92b082a9e1bc9012f1e8120ed0038ebb9b2f881c581527";

}  // namespace

TEST(KeyVaultTest, MatchesKnownAnswer) {
  std::vector<uint8_t> blob;
  ASSERT_TRUE(keyvault::seal("secret key body", "correct horse", 10000, blob, fixedRandom()));
  EXPECT_EQ(blob, fromHex(kKnownBlob));
  std::string plain;
  EXPECT_EQ(keyvault::open(fromHex(kKnownBlob), "correct horse", plain), keyvault::OpenResult::Ok);
  EXPECT_EQ(plain, "secret key body");
}

TEST(KeyVaultTest, RoundTripWithRandomSaltAndNonce) {
  std::vector<uint8_t> a, b;
  ASSERT_TRUE(keyvault::seal("b3BlbnNzaC1rZXktdjE=", "pass phrase", 10000, a));
  ASSERT_TRUE(keyvault::seal("b3BlbnNzaC1rZXktdjE=", "pass phrase", 10000, b));
  EXPECT_NE(a, b);  // fresh salt and nonce each time
  std::string plain;
  EXPECT_EQ(keyvault::open(a, "pass phrase", plain), keyvault::OpenResult::Ok);
  EXPECT_EQ(plain, "b3BlbnNzaC1rZXktdjE=");
  EXPECT_EQ(keyvault::iterations(a), 10000u);
}

TEST(KeyVaultTest, WrongPassphraseIsToldApartFromDamage) {
  std::vector<uint8_t> blob = fromHex(kKnownBlob);
  std::string plain;
  EXPECT_EQ(keyvault::open(blob, "Correct horse", plain), keyvault::OpenResult::WrongPassphrase);
  EXPECT_TRUE(plain.empty());

  std::vector<uint8_t> damaged = blob;
  damaged.back() ^= 0x01;  // ciphertext
  EXPECT_EQ(keyvault::open(damaged, "correct horse", plain), keyvault::OpenResult::Corrupt);
  EXPECT_TRUE(plain.empty());

  damaged = blob;
  damaged[60] ^= 0x80;  // tag
  EXPECT_EQ(keyvault::open(damaged, "correct horse", plain), keyvault::OpenResult::Corrupt);
}

TEST(KeyVaultTest, HeaderIsAuthenticated) {
  std::vector<uint8_t> blob = fromHex(kKnownBlob);
  blob[10] ^= 0x01;  // salt: the passphrase check fails, reported as wrong passphrase
  std::string plain;
  EXPECT_NE(keyvault::open(blob, "correct horse", plain), keyvault::OpenResult::Ok);

  blob = fromHex(kKnownBlob);
  blob[30] ^= 0x01;  // nonce: check passes, GCM fails
  EXPECT_EQ(keyvault::open(blob, "correct horse", plain), keyvault::OpenResult::Corrupt);
}

TEST(KeyVaultTest, RejectsBadBlobsAndSettings) {
  std::string plain;
  EXPECT_EQ(keyvault::open({}, "x", plain), keyvault::OpenResult::Corrupt);
  EXPECT_EQ(keyvault::open(fromHex("43534b32"), "x", plain), keyvault::OpenResult::Corrupt);
  std::vector<uint8_t> out;
  EXPECT_FALSE(keyvault::seal("x", "y", 100, out));  // below the minimum cost
  std::vector<uint8_t> truncated = fromHex(kKnownBlob);
  truncated.resize(keyvault::kHeaderSize);
  EXPECT_EQ(keyvault::open(truncated, "correct horse", plain), keyvault::OpenResult::Corrupt);
}

TEST(KeyVaultTest, CalibrateScalesWithMeasuredTime) {
  uint32_t t = 0;
  // Each call to the clock advances 10 ms: the probe of 2000 iterations "took" 10 ms.
  const uint32_t iter = keyvault::calibrate(1500, [&t]() { return t += 10; });
  EXPECT_EQ(iter, 300000u);
}

TEST(KeyVaultTest, WipeClears) {
  std::string s = "secret";
  keyvault::wipe(s);
  EXPECT_TRUE(s.empty());
}
