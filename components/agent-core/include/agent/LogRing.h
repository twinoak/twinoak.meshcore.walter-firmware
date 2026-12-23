// The last kilobytes of the log, so that a board on a windowsill can be asked what happened
// before you got there.
//
// The Pi agent has a journal and somebody who can ssh in; a board has neither (EXIT-NODES §5,
// "What it cannot do"), and its serial console only shows what was printed while a terminal was
// attached. So every line `logf` prints is also written here, into a fixed circular buffer, and
// `dump` on the console prints what it holds - oldest first, whole lines only.
//
// There is nothing to redact on the way in and that is the point: a line that reaches the log
// has already been through the rails of README.md - no secret is ever an argument, nothing the
// mesh says is logged as text, and a password is redacted where it is formatted, not here. The
// ring is the same bytes the port carried, which is what makes `dump` worth reading: if a
// secret could reach it, it would already have reached the terminal.
//
// **How much it holds is the board's, since task p1.31-89.** The ring is **handed its storage**:
// its own four kilobytes are what a board without PSRAM uses, as every board did before, and a
// board with PSRAM hands it sixty-four kilobytes of that instead, once, at start
// (`attach`, src/platform/LogStorage.h). Nothing here allocates anything, ever.
//
// **And it numbers its lines**, because MeshMaster follows the log by them (task p1.31-89 and
// meshmaster.dk's task p4.63-293): `lines()` is how many have been written since the board
// started, `firstHeldLine()` is the number of the oldest whole line still here, and
// `copyLinesFrom` hands over the whole lines from a given number on. A **line** is what one call
// of `add` carries and it ends with a newline, which is what the log's own sink writes; the
// numbering is the count of those calls, from 1.
//
// Host-portable: no Arduino. test/test_buffers holds the wrap, the bound and the whole-line
// rule without a board, and test/test_log_follow holds the numbering and the reader.

#pragma once

#include <cstddef>
#include <cstdint>

namespace mm {

class LogRing {
 public:
  // The storage it has of its own: four kilobytes, which is what `dump` printed before task
  // p1.31-89 and about fifty of this firmware's log lines - a boot, a join, a clock, a config
  // call and a job or two. A board with PSRAM leaves these four kilobytes unused and gives the
  // ring more (`attach`), because the four are cheaper than a branch in a log sink.
  static constexpr size_t kCapacity = 4096;

  // Append one line. A NUL is not written and the text is not read after this call; a line
  // longer than the ring is cut to its last `capacity()` bytes.
  void add(const char* text, size_t len);
  void add(const char* text);

  // Take storage of the caller's instead of the four kilobytes above: `cap` bytes at `buf`,
  // which must outlive the ring. **What is held is carried over** - the whole lines of it,
  // oldest first - and every count with it, so a board may do this after the first lines have
  // been written and lose none of them. A null buffer, a capacity of 0 or one smaller than what
  // is already held leaves the ring exactly as it was and answers false.
  bool attach(char* buf, size_t cap);

  size_t capacity() const { return cap_; }
  size_t size() const { return size_; }
  bool empty() const { return size_ == 0; }
  bool wrapped() const { return wrapped_; }
  uint32_t lines() const { return lines_; }      // lines written since the board started, from 1
  uint32_t dropped() const { return dropped_; }  // lines the ring overwrote

  // The number of the oldest **whole** line the ring still holds, or 0 when it holds none. The
  // front of a wrapped ring is usually the middle of a line, and that line is one `forEachChunk`
  // leaves out and this one counts as gone.
  uint32_t firstHeldLine() const;

  // Hand what is held to `sink`, oldest first, in at most two runs (the ring's two halves), so
  // that printing four kilobytes needs no four-kilobyte buffer to print them from. When the
  // front of the ring is the middle of a line that line is left out rather than printed half -
  // the first byte handed over is the one after its newline - so `dump` never starts mid-word.
  void forEachChunk(void* ctx, void (*sink)(void* ctx, const char* text, size_t len)) const;

  // The same, into a buffer of the caller's: `cap` bytes including the NUL. Returns the length
  // written, without it.
  size_t copyTo(char* out, size_t cap) const;

  // The whole lines from line `from` on (1-based), oldest first, into `out`: as many of them as
  // `cap` holds, and never a part of one. Returns the bytes written.
  //
  //   `firstLine`  the number of the first line written - **greater than `from`** when the ring
  //                no longer holds `from`, which is how a follower counts what it lost - and
  //                `from` itself when there was nothing to write at all
  //   `lines`      how many whole lines were written
  //
  // A line whose newline is not held yet is not a whole line and is not written: the next call
  // sends it once it is finished. This is the whole of what a followed log is made of
  // (src/console/Followed.h).
  size_t copyLinesFrom(uint32_t from, char* out, size_t cap, uint32_t& firstLine, uint32_t& lines) const;

  void clear();

 private:
  // Where the held bytes begin and how many there are, with the number of the first whole line:
  // the front's partial line, if there is one, is already left out. False when nothing whole is
  // held. `start` is an index into the storage and the run may wrap.
  bool heldWholeLines(size_t& start, size_t& n, uint32_t& firstLine) const;

  char at(size_t index) const { return buf_[index < cap_ ? index : index - cap_]; }

  char own_[kCapacity] = {0};  // the four kilobytes every board has
  char* buf_ = own_;           // and where the bytes really go: these, or a board's own storage
  size_t cap_ = kCapacity;
  size_t next_ = 0;    // where the next byte goes
  size_t size_ = 0;    // how much of buf_ is real
  bool wrapped_ = false;
  bool frontWhole_ = true;  // the oldest byte held is the first byte of a line
  uint32_t lines_ = 0;
  uint32_t dropped_ = 0;
};

// The one ring this firmware writes to, filled by Log.cpp and printed by `dump`.
LogRing& logRing();

}  // namespace mm
