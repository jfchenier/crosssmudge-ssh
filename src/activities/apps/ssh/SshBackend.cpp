#if CROSSSMUDGE_APP_CAP_SSH

#include "SshBackend.h"

#include <Arduino.h>
#include <KeyVault.h>
#include <KnownHosts.h>
#include <Logging.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <libssh/libssh.h>

#include <algorithm>
#include <new>

namespace {

// libssh's key exchange and ed25519 code run deep; x4ssh measured well under
// this with key generation, so 20 KB leaves headroom.
constexpr uint32_t kTaskStack = 20 * 1024;
constexpr uint32_t kKeepAliveMs = 30 * 1000;
constexpr long kConnectTimeoutSec = 15;
constexpr uint32_t kIdlePollMs = 5;  // a typed key waits up to this long, and its echo again

// Owns the libssh objects for one run of the task.
struct SessionGuard {
  ssh_session session = nullptr;
  ssh_channel channel = nullptr;
  ssh_key key = nullptr;
  ~SessionGuard() {
    if (channel) {
      ssh_channel_close(channel);
      ssh_channel_free(channel);
    }
    if (session) {
      ssh_disconnect(session);
      ssh_free(session);
    }
    if (key) ssh_key_free(key);
  }
};

}  // namespace

SshBackend::SshBackend(SshProfile profile, std::string password, std::string privateKey, std::string knownHosts,
                       int cols, int rows)
    : profile_(std::move(profile)),
      password_(std::move(password)),
      privateKey_(std::move(privateKey)),
      cols_(cols),
      rows_(rows),
      knownHosts_(std::move(knownHosts)) {}

std::string SshBackend::knownHostsText() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return knownHosts_;
}

bool SshBackend::takeKnownHostsChange(std::string& text) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (!knownHostsChanged_) return false;
  knownHostsChanged_ = false;
  text = knownHosts_;
  return true;
}

SshBackend::~SshBackend() {
  // No task is running here: it holds a reference while it does.
  keyvault::wipe(privateKey_);
  keyvault::wipe(password_);
}

void SshBackend::start() {
  setState(State::Connecting, "Connecting to " + profile_.host + "...");
  // The task's own reference; taskEntry() takes it over.
  auto* ref = new (std::nothrow) std::shared_ptr<SshBackend>(shared_from_this());
  if (!ref || xTaskCreate(taskEntry, "ssh", kTaskStack, ref, 2, nullptr) != pdPASS) {
    delete ref;
    LOG_ERR("SSH", "Could not start the session task");
    setState(State::Closed, "Not enough memory to start SSH");
  }
}

void SshBackend::stop() { stopRequested_ = true; }

void SshBackend::send(const std::string& bytes) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (tx_.size() < 16 * 1024) tx_ += bytes;
}

void SshBackend::resize(int cols, int rows) {
  cols_ = cols;
  rows_ = rows;
  resizePending_ = true;
}

void SshBackend::taskEntry(void* arg) {
  auto* ref = static_cast<std::shared_ptr<SshBackend>*>(arg);
  (*ref)->run();
  delete ref;  // may free the backend; vTaskDelete() does not return
  vTaskDelete(nullptr);
}

void SshBackend::run() {
  SessionGuard g;
  const std::string where = profile_.user + "@" + profile_.host;

  if (!privateKey_.empty()) {
    ssh_pki_import_privkey_base64(privateKey_.c_str(), nullptr, nullptr, nullptr, &g.key);
    keyvault::wipe(privateKey_);
  }

  g.session = ssh_new();
  if (!g.session) {
    setState(State::Closed, "Out of memory");
    return;
  }
  const int port = profile_.port;
  const long timeout = kConnectTimeoutSec;
  const int no = 0;
  ssh_options_set(g.session, SSH_OPTIONS_HOST, profile_.host.c_str());
  ssh_options_set(g.session, SSH_OPTIONS_PORT, &port);
  if (!profile_.user.empty()) ssh_options_set(g.session, SSH_OPTIONS_USER, profile_.user.c_str());
  ssh_options_set(g.session, SSH_OPTIONS_TIMEOUT, &timeout);
  ssh_options_set(g.session, SSH_OPTIONS_PROCESS_CONFIG, &no);

  const bool connected = ssh_connect(g.session) == SSH_OK;
  if (stopRequested_) {
    setState(State::Closed, "Disconnected");
    return;
  }
  if (!connected) {
    setState(State::Closed, std::string("Connect failed: ") + ssh_get_error(g.session));
    return;
  }

  // Host key: trust on first use, refuse a change.
  {
    ssh_key server = nullptr;
    unsigned char* hash = nullptr;
    size_t hashLen = 0;
    if (ssh_get_server_publickey(g.session, &server) != SSH_OK ||
        ssh_get_publickey_hash(server, SSH_PUBLICKEY_HASH_SHA256, &hash, &hashLen) != SSH_OK) {
      if (server) ssh_key_free(server);
      setState(State::Closed, "Could not read the server's host key");
      return;
    }
    ssh_key_free(server);
    char* fp = ssh_get_fingerprint_hash(SSH_PUBLICKEY_HASH_SHA256, hash, hashLen);
    ssh_clean_pubkey_hash(&hash);
    const std::string fingerprint = fp ? fp : "";
    ssh_string_free_char(fp);

    // The SD card is only touched from the UI loop: the screen hands the
    // known_hosts text in and saves it back when knownHostsChanged() is set.
    sshcore::KnownHosts known(knownHostsText());
    switch (known.check(profile_.host, profile_.port, fingerprint)) {
      case sshcore::HostKeyStatus::Match:
        break;
      case sshcore::HostKeyStatus::Unknown: {
        known.remember(profile_.host, profile_.port, fingerprint);
        {
          std::lock_guard<std::mutex> lock(mutex_);
          knownHosts_ = known.text();
          knownHostsChanged_ = true;
        }
        const std::string note = "\r\n[New host key trusted: " + fingerprint + "]\r\n";
        pushOutput(note.data(), note.size());
        break;
      }
      case sshcore::HostKeyStatus::Changed:
        setState(State::Closed, "HOST KEY CHANGED for " + profile_.host +
                                    ". Refusing to connect. If this is expected, remove its line from "
                                    "/.crosssmudge/ssh/known_hosts.");
        return;
    }
  }

  setState(State::Connecting, "Logging in as " + where + "...");

  bool authed = g.key && ssh_userauth_publickey(g.session, nullptr, g.key) == SSH_AUTH_SUCCESS;
  if (!authed && !password_.empty()) {
    authed = ssh_userauth_password(g.session, nullptr, password_.c_str()) == SSH_AUTH_SUCCESS;
    // Do not keep the password around longer than the login needs it.
    std::fill(password_.begin(), password_.end(), '\0');
    password_.clear();
    if (!authed) {
      setState(State::Closed, "Login refused: wrong password?");
      return;
    }
  }
  if (!authed) {
    needsPassword_ = true;
    setState(State::Closed, "Key login refused. Add the device key to authorized_keys, or type a password.");
    return;
  }

  g.channel = ssh_channel_new(g.session);
  if (!g.channel || ssh_channel_open_session(g.channel) != SSH_OK ||
      ssh_channel_request_pty_size(g.channel, "xterm", cols_.load(), rows_.load()) != SSH_OK ||
      ssh_channel_request_shell(g.channel) != SSH_OK) {
    setState(State::Closed, std::string("Could not open a shell: ") + ssh_get_error(g.session));
    return;
  }
  setState(State::Open, where);
  LOG_INF("SSH", "Shell open on %s", where.c_str());

  char buf[512];
  uint32_t lastTraffic = millis();
  while (!stopRequested_ && ssh_channel_is_open(g.channel) && !ssh_channel_is_eof(g.channel)) {
    bool active = false;

    // Read only what the screen has room for. The rest waits in the channel,
    // whose window then makes the server slow down, so nothing is lost.
    int n = 0;
    int budget = static_cast<int>(std::min<size_t>(outputRoom(), 16 * 1024));
    while (budget >= static_cast<int>(sizeof(buf)) &&
           (n = ssh_channel_read_nonblocking(g.channel, buf, sizeof(buf), 0)) > 0) {
      pushOutput(buf, static_cast<size_t>(n));
      budget -= n;
      active = true;
    }
    if (n == SSH_ERROR) break;

    std::string out;
    {
      std::lock_guard<std::mutex> lock(mutex_);
      out.swap(tx_);
    }
    if (!out.empty()) {
      if (ssh_channel_write(g.channel, out.data(), out.size()) == SSH_ERROR) break;
      active = true;
    }

    if (resizePending_.exchange(false)) {
      ssh_channel_change_pty_size(g.channel, cols_.load(), rows_.load());
    }

    const uint32_t now = millis();
    if (active) {
      lastTraffic = now;
    } else if (now - lastTraffic > kKeepAliveMs) {
      // Keeps NAT and the server from dropping an idle session.
      if (ssh_send_ignore(g.session, "") != SSH_OK) break;
      lastTraffic = now;
    }
    // Always give way: this task outranks the main loop and the renderer.
    vTaskDelay(active ? 1 : pdMS_TO_TICKS(kIdlePollMs));
  }

  if (stopRequested_) {
    setState(State::Closed, "Disconnected");
    return;
  }
  // A logout leaves no error behind; anything else says what went wrong.
  const std::string error = ssh_get_error(g.session);
  if (error.empty()) {
    setState(State::Closed, "Connection closed by " + profile_.host);
    return;
  }
  LOG_ERR("SSH", "Connection lost: %s", error.c_str());
  setState(State::Closed, "Connection lost: " + error);
}

#endif
