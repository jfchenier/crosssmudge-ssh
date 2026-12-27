#include "activities/apps/lua/InkTextLayout.h"

#include <Utf8.h>

#include <algorithm>
#include <climits>

namespace ink::inkapp {

namespace {

constexpr uint32_t kEllipsis = 0x2026;

struct Glyph {
  size_t start;
  uint32_t cp;
  int32_t advance;
};

// Whitespace that wraps and takes no width at the ends of a line.
bool isSpace(uint32_t cp) {
  return cp == ' ' || (cp >= '\t' && cp <= '\r') || cp == 0x1680 || (cp >= 0x2000 && cp <= 0x200A && cp != 0x2007) ||
         cp == 0x2028 || cp == 0x2029 || cp == 0x205F || cp == 0x3000;
}

// CJK and Thai: a line may break beside them.
bool isWide(uint32_t cp) {
  return (cp >= 0x0E00 && cp <= 0x0E7F) || (cp >= 0x2E80 && cp <= 0x9FFF) || (cp >= 0xAC00 && cp <= 0xD7AF) ||
         (cp >= 0xF900 && cp <= 0xFAFF) || (cp >= 0xFE30 && cp <= 0xFE4F) || (cp >= 0xFF00 && cp <= 0xFFEF) ||
         (cp >= 0x20000 && cp <= 0x3FFFF);
}

// Marks and following vowels, which never start a line.
bool joinsPrevious(uint32_t cp) {
  return utf8IsCombiningMark(cp) || cp == 0x200C || cp == 0x200D || (cp >= 0xFE00 && cp <= 0xFE0F) ||
         (cp >= 0x0E30 && cp <= 0x0E3A) || (cp >= 0x0E45 && cp <= 0x0E4E) || (cp >= 0x0F71 && cp <= 0x0F84) ||
         (cp >= 0x0F8D && cp <= 0x0FBC);
}

// Thai leading vowels, which never end a line.
bool joinsNext(uint32_t cp) { return cp >= 0x0E40 && cp <= 0x0E44; }

template <size_t N>
bool contains(const char16_t (&set)[N], uint32_t cp) {
  return cp != 0 && cp <= 0xFFFF && std::find(set, set + N - 1, static_cast<char16_t>(cp)) != set + N - 1;
}

bool mayNotStartLine(uint32_t cp) {
  static constexpr char16_t kSet[] =
      u",.:;!?)]}\u3001\u3002\uFF0C\uFF0E\uFF1A\uFF1B\uFF01\uFF1F\u300D\u300F\u201D\u2019\uFF09\u3010\u3011\u300B"
      u"\u3009\u3015\uFF3D\uFF5D\u3017\u3019\u301B\u3041\u3043\u3045\u3047\u3049\u3063\u3083\u3085\u3087\u308E\u3095"
      u"\u3096\u30A1\u30A3\u30A5\u30A7\u30A9\u30C3\u30E3\u30E5\u30E7\u30EE\u30F5\u30F6\u30FC\u3005\u309D\u309E\u30FD"
      u"\u30FE";
  return contains(kSet, cp);
}

bool mayNotEndLine(uint32_t cp) {
  static constexpr char16_t kSet[] =
      u"([{\"\u2018\u201C\u300C\u300E\uFF08\u3010\u300A\u3008\u3014\u3016\u3018\u301A\uFF3B\uFF5B";
  return contains(kSet, cp);
}

// The characters of one line, decoded only as far as breaking it needs. An
// app may lay out a whole chapter and show one page of it.
class LineScanner {
 public:
  LineScanner(std::string_view text, const AdvanceSource& source) : text_(text), source_(source) {
    glyphs_.reserve(96);
  }

  void begin(size_t at) {
    glyphs_.clear();
    next_ = at;
  }

  // False past the end of the paragraph.
  bool has(size_t index) {
    while (glyphs_.size() <= index) {
      if (next_ >= text_.size() || text_[next_] == '\n') return false;
      const size_t start = next_;
      if (text_[next_] == '\0') {
        next_++;
        glyphs_.push_back({start, ' ', 0});
        continue;
      }
      const auto* p = reinterpret_cast<const unsigned char*>(text_.data()) + next_;
      const auto* from = p;
      const uint32_t cp = utf8NextCodepoint(&p);
      next_ = std::min(text_.size(), next_ + std::max<size_t>(1, p - from));
      const bool control = cp < 0x20 && cp != '\t';
      glyphs_.push_back({start, cp, control ? 0 : source_.advance(source_.context, cp == '\t' ? ' ' : cp)});
    }
    return true;
  }

  const Glyph& at(size_t index) const { return glyphs_[index]; }
  size_t known() const { return glyphs_.size(); }
  // Where the glyph starts, or where the paragraph ends.
  size_t byteAt(size_t index) { return has(index) ? glyphs_[index].start : next_; }

  // Whether glyph index starts a new character.
  bool boundary(size_t index) {
    return index == 0 || !has(index) || !(joinsPrevious(at(index).cp) || joinsNext(at(index - 1).cp));
  }

  bool mayBreakBefore(size_t index, Wrap wrap) {
    if (wrap == Wrap::None || !has(index) || isSpace(at(index).cp) || !boundary(index)) return false;
    const uint32_t before = at(index - 1).cp;
    return wrap == Wrap::Char || isSpace(before) || isWide(before) || isWide(at(index).cp) || before == 0x0F0B;
  }

 private:
  std::string_view text_;
  const AdvanceSource& source_;
  std::vector<Glyph> glyphs_;
  size_t next_ = 0;
};

// Moves a break off punctuation that may not start or end a line, if a better
// one is close by.
size_t avoidBadBreak(LineScanner& line, size_t first, size_t chosen) {
  const auto bad = [&line](size_t i) {
    return line.has(i) && (mayNotStartLine(line.at(i).cp) || mayNotEndLine(line.at(i - 1).cp));
  };
  if (!bad(chosen)) return chosen;
  for (size_t back = 1; back <= 8 && chosen > first + back; back++) {
    if (!bad(chosen - back) && line.mayBreakBefore(chosen - back, Wrap::Word)) return chosen - back;
  }
  return chosen;
}

// Index of the glyph the next line starts at. Takes at least one character.
size_t findBreak(LineScanner& line, int32_t available, Wrap wrap) {
  size_t first = 0;
  while (line.has(first) && isSpace(line.at(first).cp)) first++;
  int32_t width = 0;
  size_t candidate = 0;
  size_t i = first;
  for (; line.has(i); i++) {
    const Glyph glyph = line.at(i);
    if (wrap != Wrap::None && i > first && !isSpace(glyph.cp) && width + glyph.advance > available) {
      size_t chosen = candidate;
      for (size_t q = i; chosen == 0 && q > first; q--) {
        if (line.boundary(q)) chosen = q;
      }
      if (chosen == 0) {
        chosen = first + 1;
        while (!line.boundary(chosen)) chosen++;
      }
      return avoidBadBreak(line, first, chosen);
    }
    width += glyph.advance;
    if (line.mayBreakBefore(i + 1, wrap)) candidate = i + 1;
  }
  return i;
}

int maxLines(const LayoutOptions& o) {
  if (o.overflow == Overflow::Visible) return INT_MAX;
  if (o.lineHeight <= 0 || o.height < o.lineHeight) return 0;
  return (o.height - o.lineHeight) / std::max(1, o.lineHeight + o.lineGap) + 1;
}

}  // namespace

LayoutResult layoutText(std::string_view text, const LayoutOptions& options, const AdvanceSource& source) {
  LayoutResult result;
  const int limit = maxLines(options);
  const int32_t available = static_cast<int32_t>(std::clamp(options.width, 0, 100000)) * 16;
  LineScanner line(text, source);
  bool lastLineTooWide = false;

  size_t at = 0;
  while (at < text.size() && static_cast<int>(result.lines.size()) < limit) {
    line.begin(at);
    const size_t end = findBreak(line, available, options.wrap);
    size_t from = 0, to = end;
    while (from < to && isSpace(line.at(from).cp)) from++;
    while (to > from && isSpace(line.at(to - 1).cp)) to--;

    int32_t width = 0;
    size_t fits = from;
    for (size_t i = from; i < to; i++) {
      width += line.at(i).advance;
      if (width <= available) fits = i + 1;
    }
    lastLineTooWide = width > available;
    // A line that can't wrap is cut at the edge of the box.
    if (lastLineTooWide && options.overflow == Overflow::Clip) to = fits;

    LayoutLine out;
    out.start = line.byteAt(from);
    out.end = std::max(out.start, line.byteAt(to));
    out.ellipsis = lastLineTooWide && options.overflow == Overflow::Ellipsis;
    result.lines.push_back(out);

    const bool paragraphDone = !line.has(end);
    at = line.byteAt(end);
    if (paragraphDone && at < text.size()) at++;  // the newline
    result.consumed = at;
  }

  if (options.overflow == Overflow::Ellipsis && !result.lines.empty() && result.consumed < text.size()) {
    result.lines.back().ellipsis = true;
  }
  for (LayoutLine& entry : result.lines) {
    if (!entry.ellipsis) continue;
    // Take whole characters off the end until the ellipsis fits.
    const int32_t room = available - source.advance(source.context, kEllipsis);
    line.begin(entry.start);
    size_t kept = 0;
    int32_t width = 0;
    for (size_t i = 0; line.has(i) && line.at(i).start < entry.end; i++) {
      width += line.at(i).advance;
      if (width > room) break;
      if (line.boundary(i + 1)) kept = i + 1;
    }
    while (kept > 0 && (isSpace(line.at(kept - 1).cp) || joinsNext(line.at(kept - 1).cp))) kept--;
    const size_t end = std::min(entry.end, line.byteAt(kept));
    if (&entry == &result.lines.back() && result.consumed < text.size() && end < entry.end) result.consumed = end;
    entry.end = end;
  }

  const int count = static_cast<int>(result.lines.size());
  if (count > 0) result.height = count * options.lineHeight + (count - 1) * options.lineGap;
  return result;
}

}  // namespace ink::inkapp
