#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>
#include <vector>

// Breaks text into lines the way Licorice's font:layout and g:text_box do.
// Knows nothing about fonts: the caller supplies each character's advance.
namespace ink::inkapp {

enum class Wrap : uint8_t { Word, Char, None };
enum class Overflow : uint8_t { Clip, Ellipsis, Visible };

struct LayoutOptions {
  int width = 0;
  int height = 0;
  int lineHeight = 0;
  int lineGap = 0;
  Wrap wrap = Wrap::Word;
  Overflow overflow = Overflow::Clip;
};

// Bytes [start, end) of the text, without the spaces around them.
struct LayoutLine {
  size_t start = 0;
  size_t end = 0;
  bool ellipsis = false;  // drawn with an ellipsis after it
};

struct LayoutResult {
  std::vector<LayoutLine> lines;
  int height = 0;
  size_t consumed = 0;  // bytes the lines take from the text, breaks included
};

// Advance of one character in 1/16 pixel.
struct AdvanceSource {
  int32_t (*advance)(const void* context, uint32_t codepoint);
  const void* context;
};

// text must be followed by a NUL, as Lua strings are.
LayoutResult layoutText(std::string_view text, const LayoutOptions& options, const AdvanceSource& source);

}  // namespace ink::inkapp
