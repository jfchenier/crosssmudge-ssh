#if CROSSSMUDGE_APP_CAP_SSH

#include "SshKeyStore.h"

#include <HalStorage.h>
#include <Logging.h>
#include <Preferences.h>
#include <libssh/libssh.h>
#include <libssh_esp32.h>

#include "SshProfile.h"

namespace SshKeyStore {

namespace {

constexpr const char* kNamespace = "ssh";
constexpr const char* kPrivKey = "id_ed25519";

bool g_libsshReady = false;

void ensureLibssh() {
  if (!g_libsshReady) {
    libssh_begin();
    g_libsshReady = true;
  }
}

std::string readPrivate() {
  Preferences prefs;
  if (!prefs.begin(kNamespace, true)) return {};
  String v = prefs.getString(kPrivKey, "");
  prefs.end();
  return std::string(v.c_str());
}

}  // namespace

std::string privateKeyBase64() { return readPrivate(); }

std::string publicKeyLine() {
  ensureLibssh();
  const std::string priv = readPrivate();
  if (priv.empty()) return {};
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

bool ensureKey(std::string* error) {
  ensureLibssh();
  if (!readPrivate().empty()) {
    // Keep the SD copy of the public key in place for the user.
    if (!Storage.exists(SshFiles::kPublicKey)) {
      Storage.ensureDirectoryExists(SshFiles::kDir);
      Storage.writeFile(SshFiles::kPublicKey, String((publicKeyLine() + "\n").c_str()));
    }
    return true;
  }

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
  Preferences prefs;
  bool stored = prefs.begin(kNamespace, false) && prefs.putString(kPrivKey, b64) > 0;
  prefs.end();
  ssh_string_free_char(b64);
  if (!stored) {
    if (error) *error = "Could not save the key to flash";
    return false;
  }
  Storage.ensureDirectoryExists(SshFiles::kDir);
  Storage.writeFile(SshFiles::kPublicKey, String((publicKeyLine() + "\n").c_str()));
  return true;
}

}  // namespace SshKeyStore

#endif
