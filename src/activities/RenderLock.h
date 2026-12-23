#pragma once

class Activity;  // forward declaration

// RAII helper to lock rendering mutex for the duration of a scope.
class RenderLock {
  bool isLocked = false;

 public:
  enum class Mode { Blocking, Try };
  explicit RenderLock(Mode mode = Mode::Blocking);
  explicit RenderLock(Activity&, Mode mode = Mode::Blocking);  // Compatibility overload used by activity call sites.
  RenderLock(const RenderLock&) = delete;
  RenderLock& operator=(const RenderLock&) = delete;
  ~RenderLock();
  void unlock();
  bool ownsLock() const { return isLocked; }
  static bool peek();
  // For helpers reached both inside a render lock and from main-loop shortcuts.
  static bool heldByCurrentTask();
};

// Holds the render lock for a scope, unless this task already holds it. For
// helpers that are reached both from loop() and from code that has the lock.
class NestedRenderLock {
 public:
  NestedRenderLock() : lock_(RenderLock::heldByCurrentTask() ? RenderLock::Mode::Try : RenderLock::Mode::Blocking) {}

 private:
  RenderLock lock_;
};
