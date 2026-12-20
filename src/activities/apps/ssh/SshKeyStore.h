#pragma once

#if CROSSSMUDGE_APP_CAP_SSH

#include <string>

// The device's ed25519 login key. Generated on first use and kept in NVS
// (internal flash), not on the removable SD card. The public half is also
// written to /.crosssmudge/ssh/id_ed25519.pub so it is easy to copy into the
// server's authorized_keys.
namespace SshKeyStore {

// Ensures a key exists. Returns false with a reason on failure.
bool ensureKey(std::string* error);
// OpenSSH private key, base64 PEM body as libssh exports it. Empty if none.
std::string privateKeyBase64();
// "ssh-ed25519 AAAA... crosssmudge" or empty.
std::string publicKeyLine();

}  // namespace SshKeyStore

#endif
