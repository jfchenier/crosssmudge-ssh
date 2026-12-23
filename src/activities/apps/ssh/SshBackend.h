#pragma once

#if CROSSSMUDGE_APP_CAP_SSH

#include <atomic>
#include <memory>
#include <string>

#include "SshProfile.h"
#include "TermBackend.h"

// One SSH session on its own task: connect, check the host key against
// known_hosts (trust on first use, refuse a changed key), log in with the
// device key and fall back to a password, then shuttle bytes between the
// shell channel and the terminal.
//
// Create it with std::make_shared: the task keeps its own reference, so the
// screen can drop the session at any time, even while a connect is blocked for
// seconds. Whoever lets go last frees it.
class SshBackend : public TermBackend, public std::enable_shared_from_this<SshBackend> {
 public:
  // privateKey is the unlocked device key (OpenSSH base64), or empty to log
  // in with the password only. The backend wipes its copy once it is loaded.
  SshBackend(SshProfile profile, std::string password, std::string privateKey, std::string knownHosts, int cols,
             int rows);
  ~SshBackend() override;

  void start() override;
  void stop() override;
  void send(const std::string& bytes) override;
  void resize(int cols, int rows) override;

  // Set once public-key login is refused and no password was given, so the
  // screen can ask for one and start a new session.
  bool needsPassword() const { return needsPassword_.load(); }
  // Returns true once after a new host key was trusted, with the full
  // known_hosts text for the caller to save to the SD card.
  bool takeKnownHostsChange(std::string& text);

 private:
  static void taskEntry(void* arg);
  void run();

  SshProfile profile_;
  std::string password_;
  std::string privateKey_;
  std::atomic<int> cols_;
  std::atomic<int> rows_;
  std::atomic<bool> resizePending_{false};
  std::atomic<bool> stopRequested_{false};
  std::atomic<bool> needsPassword_{false};
  std::string knownHostsText() const;

  std::string tx_;          // guarded by mutex_
  std::string knownHosts_;  // guarded by mutex_
  bool knownHostsChanged_ = false;
};

#endif
