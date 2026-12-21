#include "SshKeyStore.h"

#if CROSSSMUDGE_APP_CAP_SSH || defined(SIMULATOR)

#include <Arduino.h>
#include <HalStorage.h>
#include <KeyVault.h>
#include <Logging.h>

#include <algorithm>
#include <vector>

#include "SshProfile.h"

#if CROSSSMUDGE_APP_CAP_SSH
#include <Preferences.h>
#include <libssh/libssh.h>
#include <libssh_esp32.h>
#endif

namespace SshKeyStore {

namespace {

// NVS keys (namespace "ssh").
constexpr const char* kPlainKey = "id_ed25519";  // legacy, unencrypted
constexpr const char* kSealedKey = "id_sealed";  // KeyVault blob
constexpr const char* kPubKey = "id_pub";        // public line, for locked keys
constexpr const char* kFails = "unlock_fails";

// About this long to derive the key on the device. Stored per blob, so it can
// be changed later without breaking existing keys.
constexpr uint32_t kKdfTargetMs = 1200;
constexpr uint32_t kFreeTries = 3;
constexpr uint32_t kMaxWaitMs = 5 * 60 * 1000;

std::string g_unlocked;  // decrypted key, RAM only
uint32_t g_lastUseMs = 0;
uint32_t g_lastFailMs = 0;

// --- Small key-value store: NVS on the device, files in the simulator. ---
#if CROSSSMUDGE_APP_CAP_SSH
constexpr const char* kNamespace = "ssh";

std::vector<uint8_t> getBytes(const char* key) {
  Preferences p;
  std::vector<uint8_t> out;
  if (!p.begin(kNamespace, true)) return out;
  const size_t len = p.isKey(key) ? p.getBytesLength(key) : 0;
  if (len > 0) {
    out.resize(len);
    p.getBytes(key, out.data(), len);
  }
  p.end();
  return out;
}

bool putBytes(const char* key, const std::vector<uint8_t>& v) {
  Preferences p;
  const bool ok = p.begin(kNamespace, false) && p.putBytes(key, v.data(), v.size()) == v.size();
  p.end();
  return ok;
}

std::string getString(const char* key) {
  Preferences p;
  if (!p.begin(kNamespace, true)) return {};
  const String v = p.isKey(key) ? p.getString(key, "") : String();
  p.end();
  return std::string(v.c_str());
}

bool putString(const char* key, const std::string& v) {
  Preferences p;
  const bool ok = p.begin(kNamespace, false) && p.putString(key, v.c_str()) > 0;
  p.end();
  return ok;
}

void removeKey(const char* key) {
  Preferences p;
  if (p.begin(kNamespace, false)) p.remove(key);
  p.end();
}

uint32_t getU32(const char* key) {
  Preferences p;
  if (!p.begin(kNamespace, true)) return 0;
  const uint32_t v = p.isKey(key) ? p.getUInt(key, 0) : 0;
  p.end();
  return v;
}

void putU32(const char* key, uint32_t v) {
  Preferences p;
  if (p.begin(kNamespace, false)) p.putUInt(key, v);
  p.end();
}
#else
std::string simPath(const char* key) { return std::string(SshFiles::kDir) + "/.sim-nvs-" + key; }

std::string getString(const char* key) {
  const std::string path = simPath(key);
  return Storage.exists(path.c_str()) ? std::string(Storage.readFile(path.c_str()).c_str()) : std::string();
}

bool putString(const char* key, const std::string& v) {
  Storage.ensureDirectoryExists(SshFiles::kDir);
  return Storage.writeFile(simPath(key).c_str(), String(v.c_str()));
}

std::vector<uint8_t> getBytes(const char* key) {
  // Stored as hex in the simulator.
  const std::string hex = getString(key);
  std::vector<uint8_t> out;
  for (size_t i = 0; i + 1 < hex.size(); i += 2)
    out.push_back(static_cast<uint8_t>(strtoul(hex.substr(i, 2).c_str(), nullptr, 16)));
  return out;
}

bool putBytes(const char* key, const std::vector<uint8_t>& v) {
  static const char* digits = "0123456789abcdef";
  std::string hex;
  for (uint8_t b : v) {
    hex += digits[b >> 4];
    hex += digits[b & 15];
  }
  return putString(key, hex);
}

void removeKey(const char* key) {
  const std::string path = simPath(key);
  if (Storage.exists(path.c_str())) Storage.remove(path.c_str());
}

uint32_t getU32(const char* key) { return static_cast<uint32_t>(strtoul(getString(key).c_str(), nullptr, 10)); }
void putU32(const char* key, uint32_t v) { putString(key, std::to_string(v)); }
#endif

// --- Key generation and public half. ---
#if CROSSSMUDGE_APP_CAP_SSH
void ensureLibssh() {
  static bool ready = false;
  if (!ready) {
    libssh_begin();
    ready = true;
  }
}

std::string publicFromPrivate(const std::string& priv) {
  ensureLibssh();
  ssh_key key = nullptr;
  if (ssh_pki_import_privkey_base64(priv.c_str(), nullptr, nullptr, nullptr, &key) != SSH_OK) return {};
  char* b64 = nullptr;
  std::string line;
  if (ssh_pki_export_pubkey_base64(key, &b64) == SSH_OK) {
    line = std::string("ssh-ed25519 ") + b64 + " crosssmudge";
    ssh_string_free_char(b64);
  }
  ssh_key_free(key);
  return line;
}

bool generate(std::string& priv, std::string* error) {
  ensureLibssh();
  LOG_INF("SSH", "Generating device key");
  ssh_key key = nullptr;
  if (ssh_pki_generate(SSH_KEYTYPE_ED25519, 0, &key) != SSH_OK) {
    if (error) *error = "Could not generate a key";
    return false;
  }
  char* b64 = nullptr;
  const int rc = ssh_pki_export_privkey_base64(key, nullptr, nullptr, nullptr, &b64);
  ssh_key_free(key);
  if (rc != SSH_OK || !b64) {
    if (error) *error = "Could not export the key";
    return false;
  }
  priv = b64;
  for (char* p = b64; *p; p++) *p = 0;
  ssh_string_free_char(b64);
  return true;
}
#else
std::string publicFromPrivate(const std::string& priv) {
  return priv.empty() ? std::string() : "ssh-ed25519 SIMULATOR" + priv.substr(0, 16) + " crosssmudge";
}

bool generate(std::string& priv, std::string*) {
  uint8_t raw[24];
  if (!keyvault::systemRandom()(raw, sizeof(raw))) return false;
  static const char* digits = "0123456789abcdef";
  priv.clear();
  for (uint8_t b : raw) {
    priv += digits[b >> 4];
    priv += digits[b & 15];
  }
  return true;
}
#endif

void writePublicFile(const std::string& line) {
  if (line.empty()) return;
  Storage.ensureDirectoryExists(SshFiles::kDir);
  Storage.writeFile(SshFiles::kPublicKey, String((line + "\n").c_str()));
}

bool sealAndStore(const std::string& priv, const std::string& passphrase, std::string* error) {
  if (passphrase.size() < kMinPassphrase) {
    if (error) *error = "Use at least " + std::to_string(kMinPassphrase) + " characters";
    return false;
  }
  const uint32_t iter = keyvault::calibrate(kKdfTargetMs, []() { return static_cast<uint32_t>(millis()); });
  std::vector<uint8_t> blob;
  if (!keyvault::seal(priv, passphrase, iter, blob)) {
    if (error) *error = "Could not encrypt the key";
    return false;
  }
  const std::string pub = publicFromPrivate(priv);
  const bool ok = putBytes(kSealedKey, blob) && putString(kPubKey, pub);
  keyvault::wipe(blob);
  if (!ok) {
    if (error) *error = "Could not save the key to flash";
    return false;
  }
  LOG_INF("SSH", "Device key encrypted (%u KDF iterations)", static_cast<unsigned>(iter));
  writePublicFile(pub);
  return true;
}

}  // namespace

State state() {
  if (!getBytes(kSealedKey).empty()) return State::Encrypted;
  if (!getString(kPlainKey).empty()) return State::Plain;
  return State::None;
}

bool create(const std::string& passphrase, std::string* error) {
  if (state() != State::None) {
    if (error) *error = "A key already exists";
    return false;
  }
  if (passphrase.size() < kMinPassphrase) {
    if (error) *error = "Use at least " + std::to_string(kMinPassphrase) + " characters";
    return false;
  }
  std::string priv;
  if (!generate(priv, error)) return false;
  const bool ok = sealAndStore(priv, passphrase, error);
  if (ok) {
    keyvault::wipe(g_unlocked);
    g_unlocked = priv;  // the owner just typed the passphrase: start unlocked
    touch();
  }
  keyvault::wipe(priv);
  return ok;
}

bool protect(const std::string& passphrase, std::string* error) {
  std::string priv = getString(kPlainKey);
  if (priv.empty()) {
    if (error) *error = "No unencrypted key to protect";
    return false;
  }
  const bool ok = sealAndStore(priv, passphrase, error);
  if (ok) {
    removeKey(kPlainKey);
    keyvault::wipe(g_unlocked);
    g_unlocked = priv;
    touch();
  }
  keyvault::wipe(priv);
  return ok;
}

uint32_t retryWaitMs() {
  const uint32_t fails = getU32(kFails);
  if (fails < kFreeTries) return 0;
  uint32_t wait = 1000u << std::min<uint32_t>(fails - kFreeTries, 16);
  if (wait > kMaxWaitMs) wait = kMaxWaitMs;
  const uint32_t since = millis() - g_lastFailMs;
  return since >= wait ? 0 : wait - since;
}

Unlock unlock(const std::string& passphrase) {
  const std::vector<uint8_t> blob = getBytes(kSealedKey);
  if (blob.empty()) return getString(kPlainKey).empty() ? Unlock::NoKey : Unlock::Ok;
  if (retryWaitMs() > 0) return Unlock::Wait;
  std::string priv;
  const auto r = keyvault::open(blob, passphrase, priv);
  if (r == keyvault::OpenResult::WrongPassphrase) {
    putU32(kFails, getU32(kFails) + 1);
    g_lastFailMs = millis();
    LOG_ERR("SSH", "Wrong device key passphrase");
    return Unlock::WrongPassphrase;
  }
  if (r == keyvault::OpenResult::Corrupt) {
    LOG_ERR("SSH", "Stored device key is damaged");
    return Unlock::Corrupt;
  }
  if (getU32(kFails) != 0) putU32(kFails, 0);
  keyvault::wipe(g_unlocked);
  g_unlocked = priv;
  keyvault::wipe(priv);
  touch();
  return Unlock::Ok;
}

Unlock change(const std::string& oldPassphrase, const std::string& newPassphrase) {
  const Unlock r = unlock(oldPassphrase);
  if (r != Unlock::Ok) return r;
  std::string error;
  if (!sealAndStore(g_unlocked, newPassphrase, &error)) {
    LOG_ERR("SSH", "Passphrase change failed: %s", error.c_str());
    return Unlock::Corrupt;
  }
  return Unlock::Ok;
}

bool isUnlocked() { return !g_unlocked.empty() || state() == State::Plain; }

void lock() {
  if (!g_unlocked.empty()) LOG_INF("SSH", "Device key locked");
  keyvault::wipe(g_unlocked);
}

void touch() { g_lastUseMs = millis(); }

void lockIfIdle() {
  if (!g_unlocked.empty() && millis() - g_lastUseMs > kIdleLockMs) lock();
}

std::string unlockedKey() {
  if (!g_unlocked.empty()) {
    touch();
    return g_unlocked;
  }
  if (getBytes(kSealedKey).empty()) return getString(kPlainKey);
  return {};
}

std::string publicKeyLine() {
  std::string pub = getString(kPubKey);
  if (pub.empty()) {
    std::string priv = getString(kPlainKey);
    pub = publicFromPrivate(priv);
    keyvault::wipe(priv);
  }
  if (!pub.empty() && !Storage.exists(SshFiles::kPublicKey)) writePublicFile(pub);
  return pub;
}

}  // namespace SshKeyStore

#else

// Firmware without SSH. Kept out of the header so the screens' checks are not
// folded away at compile or analysis time.
namespace SshKeyStore {
State state() { return State::Plain; }
bool create(const std::string&, std::string* error) {
  if (error) *error = "SSH is not in this firmware";
  return false;
}
bool protect(const std::string& passphrase, std::string* error) { return create(passphrase, error); }
Unlock change(const std::string&, const std::string&) { return Unlock::NoKey; }
Unlock unlock(const std::string&) { return Unlock::NoKey; }
uint32_t retryWaitMs() { return 0; }
bool isUnlocked() { return true; }
void lock() {}
void touch() {}
void lockIfIdle() {}
std::string unlockedKey() { return {}; }
std::string publicKeyLine() { return "SSH is not built into this firmware."; }
}  // namespace SshKeyStore

#endif
