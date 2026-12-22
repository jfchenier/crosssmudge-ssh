#pragma once

// Section jumps for the chapter list: holding Up/Down moves between the
// top-level entries of a nested table of contents (for example a newspaper's
// sections) instead of paging. Pure logic, covered by test/toc_section_jump.

namespace toc_section_jump {

// Returns the TOC level (1 = top) of entry `index`. A function pointer plus
// context keeps the chapter list free of std::function and templates.
using LevelFn = int (*)(void* ctx, int index);

// Index of the next (direction > 0) or previous (direction < 0) entry whose
// level is <= sectionLevel.
// - Forward with no later section stays on `from`.
// - Backward from inside a section goes to that section's own entry first,
//   then to the section before it; with none before, it goes to entry 0.
inline int jump(const int from, const int count, const int direction, const int sectionLevel, const LevelFn levelAt,
                void* ctx) {
  if (count <= 0) return 0;
  if (direction > 0) {
    for (int i = from + 1; i < count; ++i) {
      if (levelAt(ctx, i) <= sectionLevel) return i;
    }
    return from;
  }
  for (int i = from - 1; i >= 0; --i) {
    if (levelAt(ctx, i) <= sectionLevel) return i;
  }
  return 0;
}

}  // namespace toc_section_jump
