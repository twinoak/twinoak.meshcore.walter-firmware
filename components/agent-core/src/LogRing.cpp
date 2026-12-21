#include <agent/LogRing.h>

#include <cstring>

namespace mm {

namespace {

// The one ring, at namespace scope rather than inside logRing(): a function-local static would
// need a guard variable and a lock on the first call, and this is called from the log.
LogRing g_ring;

struct CopySink {
  char* out;
  size_t cap;
  size_t written;
};

void copySink(void* ctx, const char* text, size_t len) {
  CopySink* c = static_cast<CopySink*>(ctx);
  if (c->cap == 0) return;
  size_t room = c->cap - 1 - c->written;
  if (room > len) room = len;
  std::memcpy(c->out + c->written, text, room);
  c->written += room;
}

}  // namespace

LogRing& logRing() { return g_ring; }

void LogRing::add(const char* text, size_t len) {
  if (text == nullptr || len == 0 || buf_ == nullptr || cap_ == 0) return;
  if (len > cap_) {
    text += len - cap_;
    len = cap_;
  }
  for (size_t i = 0; i < len; i++) {
    if (size_ == cap_) {
      // next_ is the oldest byte: overwriting a newline is one line lost from the front, and
      // what follows it is then the first byte of the next line. Overwriting anything else
      // leaves the front in the middle of a line, which is the line `forEachChunk` leaves out.
      if (buf_[next_] == '\n') {
        dropped_++;
        frontWhole_ = true;
      } else {
        frontWhole_ = false;
      }
      wrapped_ = true;
    } else {
      size_++;
    }
    buf_[next_] = text[i];
    next_ = next_ + 1 == cap_ ? 0 : next_ + 1;
  }
  lines_++;
}

void LogRing::add(const char* text) { add(text, text == nullptr ? 0 : std::strlen(text)); }

bool LogRing::attach(char* buf, size_t cap) {
  if (buf == nullptr || cap == 0) return false;
  size_t start = 0;
  size_t n = 0;
  uint32_t first = 0;
  const bool held = heldWholeLines(start, n, first);
  if (held && n > cap) return false;  // smaller than what is held: the ring stays as it was
  if (held) {
    for (size_t i = 0; i < n; i++) buf[i] = at(start + i);
  } else {
    n = 0;
  }
  buf_ = buf;
  cap_ = cap;
  size_ = n;
  next_ = n == cap ? 0 : n;
  wrapped_ = n == cap;
  // The bytes carried over begin at a line, and the partial line the front may have had is gone
  // for good: `dropped_` says so, and firstHeldLine() still answers the number it answered.
  frontWhole_ = true;
  if (held && first > 0) dropped_ = first - 1;
  return true;
}

bool LogRing::heldWholeLines(size_t& start, size_t& n, uint32_t& firstLine) const {
  start = 0;
  n = 0;
  firstLine = 0;
  if (buf_ == nullptr || cap_ == 0 || size_ == 0) return false;
  size_t s = (next_ + cap_ - size_) % cap_;
  size_t len = size_;
  uint32_t line = dropped_ + 1;
  if (!frontWhole_) {
    // The front is the middle of a line: that line goes, up to and including its newline, so
    // that nothing is ever handed over half.
    size_t skip = 0;
    while (skip < len && at(s + skip) != '\n') skip++;
    if (skip >= len) return false;  // no newline at all: nothing whole is held
    skip++;
    s = (s + skip) % cap_;
    len -= skip;
    line++;
  }
  if (len == 0) return false;
  start = s;
  n = len;
  firstLine = line;
  return true;
}

uint32_t LogRing::firstHeldLine() const {
  size_t start = 0;
  size_t n = 0;
  uint32_t first = 0;
  return heldWholeLines(start, n, first) ? first : 0;
}

void LogRing::forEachChunk(void* ctx, void (*sink)(void* ctx, const char* text, size_t len)) const {
  size_t start = 0;
  size_t n = 0;
  uint32_t first = 0;
  if (sink == nullptr || !heldWholeLines(start, n, first)) return;
  const size_t head = n <= cap_ - start ? n : cap_ - start;
  sink(ctx, buf_ + start, head);
  if (n > head) sink(ctx, buf_, n - head);
}

size_t LogRing::copyTo(char* out, size_t cap) const {
  if (out == nullptr || cap == 0) return 0;
  CopySink c = {out, cap, 0};
  forEachChunk(&c, &copySink);
  out[c.written] = '\0';
  return c.written;
}

size_t LogRing::copyLinesFrom(uint32_t from, char* out, size_t cap, uint32_t& firstLine, uint32_t& lines) const {
  firstLine = from;
  lines = 0;
  size_t start = 0;
  size_t n = 0;
  uint32_t line = 0;
  if (out == nullptr || cap == 0 || !heldWholeLines(start, n, line)) return 0;

  // Past the lines the caller has already had. A ring that has overwritten some of them answers
  // with a number greater than `from`, which is the whole of how a follower counts what it lost.
  size_t i = 0;
  while (line < from && i < n) {
    while (i < n && at(start + i) != '\n') i++;
    if (i < n) i++;
    line++;
  }
  if (i >= n) return 0;  // nothing of `from` or later is held: there is nothing new to send
  if (line > from) firstLine = line;

  size_t written = 0;
  while (i < n) {
    size_t j = i;
    while (j < n && at(start + j) != '\n') j++;
    if (j >= n) break;  // the newest line has no newline yet: it goes when it is finished
    const size_t lineLen = j + 1 - i;
    if (written + lineLen > cap) break;  // whole lines only: the rest goes in the next post
    for (size_t k = 0; k < lineLen; k++) out[written + k] = at(start + i + k);
    written += lineLen;
    lines++;
    i = j + 1;
  }
  return written;
}

void LogRing::clear() {
  next_ = 0;
  size_ = 0;
  wrapped_ = false;
  frontWhole_ = true;
}

}  // namespace mm
