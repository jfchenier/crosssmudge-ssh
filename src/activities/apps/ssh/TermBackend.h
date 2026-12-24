#pragma once

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>

// Where a terminal's bytes come from and go to. SshBackend talks to a real
// server from its own task; EchoBackend is a local stand-in used by the
// simulator so the terminal screen can be exercised without a network.
class TermBackend {
 public:
  enum class State : uint8_t { Idle, Connecting, Open, Closed };

  virtual ~TermBackend() = default;

  virtual void start() = 0;
  // Ask the session to end; safe to call from the UI loop.
  virtual void stop() = 0;
  virtual void send(const std::string& bytes) = 0;
  virtual void resize(int cols, int rows) = 0;

  // Move the oldest waiting output, at most max bytes, into out. Thread safe.
  void takeOutput(std::string& out, size_t max) {
    std::lock_guard<std::mutex> lock(mutex_);
    out.assign(rx_, 0, max);
    rx_.erase(0, out.size());
  }

  State state() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return state_;
  }
  // One line for the status bar: what is happening or what went wrong.
  std::string status() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return status_;
  }

 protected:
  void pushOutput(const char* data, size_t len) {
    std::lock_guard<std::mutex> lock(mutex_);
    rx_.append(data, len);
  }
  // How much more output the screen may fall behind by. A session stops
  // reading at 0: dropping bytes would cut escape sequences in half.
  size_t outputRoom() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return rx_.size() < kMaxPendingOutput ? kMaxPendingOutput - rx_.size() : 0;
  }
  void setState(State s, const std::string& status) {
    std::lock_guard<std::mutex> lock(mutex_);
    state_ = s;
    status_ = status;
  }

  mutable std::mutex mutex_;

 private:
  // Small, so that Ctrl-C soon shows an effect: everything already received is
  // still printed first.
  static constexpr size_t kMaxPendingOutput = 16 * 1024;
  std::string rx_;
  State state_ = State::Idle;
  std::string status_;
};

// Local line-echo shell for the simulator: prints a banner and answers a
// few commands, which is enough to drive scrolling, wrapping and the cursor.
class EchoBackend : public TermBackend {
 public:
  void start() override {
    setState(State::Open, "Local echo (simulator)");
    const char* banner =
        "CrossSmudge terminal test shell.\r\n"
        "Commands: help, seq N, colors, clear, exit\r\n$ ";
    pushOutput(banner, strlen(banner));
  }
  void stop() override { setState(State::Closed, "Session closed"); }
  void resize(int, int) override {}
  void send(const std::string& bytes) override {
    for (char c : bytes) {
      if (c == '\r') {
        pushOutput("\r\n", 2);
        runLine();
        line_.clear();
        if (state() == State::Open) pushOutput("$ ", 2);
      } else if (c == 0x7f) {
        if (!line_.empty()) {
          line_.pop_back();
          pushOutput("\b \b", 3);
        }
      } else if (c == 0x03) {
        line_.clear();
        pushOutput("^C\r\n$ ", 7);
      } else if (static_cast<unsigned char>(c) >= 0x20) {
        line_ += c;
        pushOutput(&c, 1);
      }
    }
  }

 private:
  void runLine() {
    std::string out;
    if (line_ == "help") {
      out = "help, seq N, colors, clear, exit\r\n";
    } else if (line_ == "colors") {
      // Powerline prompt segments (as Powerlevel10k / Starship draw them) and
      // coloured backgrounds, to check how they map to black and white.
      out =
          "\x1b[34m\xee\x82\xb6\x1b[44;97m ~/src \x1b[42;34m\xee\x82\xb0\x1b[30m main \x1b[0;32m\xee\x82\xb0\x1b[0m "
          "\x1b[30m\xee\x82\xb6\x1b[40;32m ok \x1b[0;30m\xee\x82\xb4\x1b[37m\xee\x82\xb6\x1b[47;30m 23:53 "
          "\x1b[0;37m\xee\x82\xb4\x1b[0m\r\n"
          "\x1b[44m blue \x1b[41m red \x1b[0m \x1b[47;30m white \x1b[0m \x1b[7m inverse \x1b[0m "
          "\x1b[48;5;236m 256 \x1b[48;2;240;240;240m rgb light \x1b[0m\r\n";
    } else if (line_.rfind("seq ", 0) == 0) {
      const int n = atoi(line_.c_str() + 4);
      for (int i = 1; i <= n && i <= 500; i++) out += std::to_string(i) + "\r\n";
    } else if (line_ == "clear") {
      out = "\x1b[2J\x1b[H";
    } else if (line_ == "exit") {
      setState(State::Closed, "Session closed");
      return;
    } else if (!line_.empty()) {
      out = line_ + ": command not found\r\n";
    }
    pushOutput(out.data(), out.size());
  }

  std::string line_;
};
