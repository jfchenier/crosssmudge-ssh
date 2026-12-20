#include "KeyInput.h"

#include <atomic>

#include "KeyEventQueue.h"
#include "SerialKeyDecoder.h"

namespace keyinput {

namespace {

constexpr size_t kQueueCapacity = 128;
// Headroom for the events one more escape sequence or UTF-8 char can add.
constexpr size_t kRoomThreshold = kQueueCapacity - 8;
KeyEventQueue<kQueueCapacity> g_queue;
std::atomic<bool> g_capture{false};
std::atomic<uint8_t> g_sources{0};
std::atomic<bool> g_activity{false};

void decoderSink(const KeyEvent& ev, void*) { post(ev); }

SerialKeyDecoder g_serialDecoder(decoderSink, nullptr);

}  // namespace

void setCaptureEnabled(bool enabled) {
  const bool was = g_capture.exchange(enabled);
  if (was != enabled) {
    g_serialDecoder.reset();
    g_queue.clear();
  }
}

bool captureEnabled() { return g_capture.load(); }

void post(const KeyEvent& ev) {
  if (!g_capture.load()) return;
  g_queue.push(ev);
  g_activity.store(true);
}

bool takeActivity() { return g_activity.exchange(false); }

bool poll(KeyEvent& out) { return g_queue.pop(out); }

bool hasRoom() { return g_queue.size() < kRoomThreshold; }

void clear() { g_queue.clear(); }

void feedSerial(uint8_t byte, uint32_t nowMs) {
  if (!g_capture.load()) return;
  g_serialDecoder.feed(byte, nowMs);
}

void tick(uint32_t nowMs) {
  if (!g_capture.load()) return;
  g_serialDecoder.flush(nowMs);
}

void setSourceConnected(Source source, bool connected) {
  if (connected) {
    g_sources.fetch_or(source);
  } else {
    g_sources.fetch_and(static_cast<uint8_t>(~source));
  }
}

uint8_t connectedSources() { return g_sources.load(); }

}  // namespace keyinput
