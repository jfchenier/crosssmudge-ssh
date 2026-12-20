#pragma once

#include <cstddef>
#include <mutex>

#include "KeyEvent.h"

namespace keyinput {

// Bounded FIFO of key events. Sources may push from another task (the BLE
// host task later on); the UI loop pops. When full, the oldest event is
// dropped so a stalled app never blocks a keyboard source.
template <size_t Capacity>
class KeyEventQueue {
 public:
  void push(const KeyEvent& ev) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (count_ == Capacity) {
      head_ = (head_ + 1) % Capacity;
      count_--;
      dropped_++;
    }
    buf_[(head_ + count_) % Capacity] = ev;
    count_++;
  }

  bool pop(KeyEvent& out) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (count_ == 0) return false;
    out = buf_[head_];
    head_ = (head_ + 1) % Capacity;
    count_--;
    return true;
  }

  void clear() {
    std::lock_guard<std::mutex> lock(mutex_);
    head_ = 0;
    count_ = 0;
  }

  size_t size() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return count_;
  }

  size_t dropped() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return dropped_;
  }

 private:
  KeyEvent buf_[Capacity];
  size_t head_ = 0;
  size_t count_ = 0;
  size_t dropped_ = 0;
  mutable std::mutex mutex_;
};

}  // namespace keyinput
