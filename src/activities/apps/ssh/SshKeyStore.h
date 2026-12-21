#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

#if CROSSSMUDGE_APP_CAP_SSH || defined(SIMULATOR)

// The device's ed25519 login key.
//
// The private key lives in NVS (internal flash), never on the SD card, and is
// encrypted with a passphrase the owner types on the device
// (lib/SshCore/KeyVault: PBKDF2-HMAC-SHA256 + AES-256-GCM). Once unlocked it
// is kept in RAM only, until lock() (the SSH Terminal closes or sits idle) or
// a reboot/sleep. Keys made before passphrases existed are "Plain" until the
// owner adds one, which also deletes the plain copy.
//
// The public half is written to /.crosssmudge/ssh/id_ed25519.pub so it is
// easy to copy into the server's authorized_keys; it never changes when a
// passphrase is added or changed.
//
// The simulator has no libssh: it stores a stand-in key in a file on the
// simulated SD card so the passphrase screens can be tested.
namespace SshKeyStore {

enum class State { None, Plain, Encrypted };
enum class Unlock { Ok, WrongPassphrase, Corrupt, Wait, NoKey };

constexpr size_t kMinPassphrase = 6;
constexpr uint32_t kIdleLockMs = 10 * 60 * 1000;

State state();

// Make a new key protected by passphrase. Replaces nothing: fails when a key
// already exists.
bool create(const std::string& passphrase, std::string* error);
// Encrypt an existing plain key and delete the plain copy.
bool protect(const std::string& passphrase, std::string* error);
// Re-encrypt with a new passphrase. Returns Ok, or why not.
Unlock change(const std::string& oldPassphrase, const std::string& newPassphrase);

// Decrypt into RAM. Wait means too many wrong tries: see retryWaitMs().
Unlock unlock(const std::string& passphrase);
uint32_t retryWaitMs();
bool isUnlocked();  // also true for a plain key
void lock();
// Lock once the key has gone unused for kIdleLockMs. touch() marks use.
void touch();
void lockIfIdle();

// The private key for libssh (OpenSSH base64), only while unlocked.
std::string unlockedKey();

// "ssh-ed25519 AAAA... crosssmudge" or empty. Needs no passphrase.
std::string publicKeyLine();

}  // namespace SshKeyStore

#else

// Firmware without SSH: the terminal only has its local echo test, so there
// is no device key. Stubs keep the screens compiling.
namespace SshKeyStore {
enum class State { None, Plain, Encrypted };
enum class Unlock { Ok, WrongPassphrase, Corrupt, Wait, NoKey };
constexpr size_t kMinPassphrase = 6;
inline State state() { return State::Plain; }
inline bool create(const std::string&, std::string* error) {
  if (error) *error = "SSH is not in this firmware";
  return false;
}
inline bool protect(const std::string& p, std::string* error) { return create(p, error); }
inline Unlock change(const std::string&, const std::string&) { return Unlock::NoKey; }
inline Unlock unlock(const std::string&) { return Unlock::NoKey; }
inline uint32_t retryWaitMs() { return 0; }
inline bool isUnlocked() { return true; }
inline void lock() {}
inline void touch() {}
inline void lockIfIdle() {}
inline std::string unlockedKey() { return {}; }
inline std::string publicKeyLine() { return "SSH is not built into this firmware."; }
}  // namespace SshKeyStore

#endif
