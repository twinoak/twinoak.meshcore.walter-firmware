// The offline buffer for job results: what was answered while the server was away.
//
// "Offline is normal" (EXIT-NODES §5): a result the server did not take is kept and posted
// later with the timestamps it was made with, and the server takes a late result and
// de-duplicates on the client id it already carries. The Pi agent keeps that buffer in
// `results/` on a disk; a board that is its own exit node has no disk, so this is a ring in RAM
// - bounded, oldest dropped, every drop counted - which is exactly what EXIT-NODES §5's "What
// it cannot do" says of this shape of exit node, and what `docs/field.md` tells whoever flashes
// one.
//
// The bound is two numbers: the bytes of JSON it will hold and how many results, whichever runs
// out first. Results are variable-length - a `status` result is a few hundred bytes and a
// `config.read` of the default list is several thousand - so the bodies live end to end in one
// arena and the index holds (job id, offset, length). Pushing into a full buffer drops from the
// oldest end until the new one fits; a single result larger than the whole arena is refused and
// counted as a drop, because dropping everything for one result would be worse than losing it.
//
// Host-portable: no Arduino, no board. test/test_buffers holds the bounds, the drop counting and
// the order without one.

#pragma once

#include <cstddef>
#include <cstdint>

namespace mm {

class ResultBuffer {
 public:
  // **Eleven kilobytes and eight results**, and the eleven is not a round number: it is
  // `JobRunner::kBodyCap`, the largest body the runner can write, so that **every result this
  // firmware can make fits the arena whole**. A result longer than the arena is refused and
  // counted as a drop, and an arena that could not hold the largest result would turn the worst
  // outage - the one where a long `config.read` is the result that has to wait - into the one
  // where that result is never kept at all. A JobRunner's own static_assert holds the two
  // together, and test/test_buffers holds it without one.
  //
  // It was 12 288 until task p1.32-93, which is a V3's static RAM twice over what the invariant
  // needs: the 2 048 the arena had above the largest body could only ever be the tail of a
  // *second* result, and the cost of the change is that an outage long enough to make two
  // results of several kilobytes keeps the newer of them and counts the older dropped, where it
  // kept both. A claim hands over at most two jobs (kClaimMax) and a claim only happens after a
  // heartbeat the server answered, so results pile up only for the jobs that were already
  // running when it went away: two, plus whatever an earlier outage left. Eight results is room
  // over, and eleven kilobytes is one result of any size or a dozen small ones.
  //
  // It followed `kBodyCap` up to **11 264** in task p1.34-99, because the invariant above is the
  // whole reason for the number: that task took the job's log from one kilobyte to two, the body
  // grew by the same kilobyte to carry it, and an arena left at 10 240 would then have refused the
  // largest result this firmware can make - which is the one an outage most needs kept.
  static constexpr size_t kCapacityBytes = 11264;
  static constexpr size_t kMaxResults = 8;

  // Keep one result. `len` is the body's length without its NUL. Returns false only when the
  // body is longer than the whole arena, which is counted as a drop like any other.
  bool push(long long jobId, const char* body, size_t len);

  size_t count() const { return count_; }
  bool empty() const { return count_ == 0; }
  size_t bytes() const { return used_; }

  // The oldest result, which is the next to be posted. `len` is its length; nullptr when empty.
  const char* oldest(long long& jobId, size_t& len) const;
  // The result at `index`, 0 being the oldest; nullptr past `count()`. What a kept image is
  // written from (task p1.6-22), oldest first.
  const char* at(size_t index, long long& jobId, size_t& len) const;

  // Forget the oldest: what a result the server took costs.
  void popOldest();

  // Forget the `count` **newest**, counted as dropped: what a kept image too small for the whole
  // buffer costs at the end of a wake (task p1.6-22). The oldest are kept because the image is
  // written oldest first, whole results only, and stops at the first that does not fit; the
  // buffer is made to agree with the image, so that `dropped()` is the figure the heartbeat says
  // it is and a result lost to a small store is counted once, when it is lost.
  void dropNewest(size_t count);
  // Drops that happened before this object existed - the count a kept image carried across a
  // sleep - so `resultsDropped` is the unit's figure and not this boot's.
  void addDropped(uint32_t count) { dropped_ += count; }

  // How many results this buffer had to drop because it was full, and how many it has held in
  // all. `dropped` is what the heartbeat reports as `resultsDropped`.
  uint32_t dropped() const { return dropped_; }
  uint32_t held() const { return held_; }

  void clear();

 private:
  struct Entry {
    long long jobId = 0;
    size_t offset = 0;
    size_t len = 0;
  };

  // The arena is a queue, not a ring: the oldest is always at offset 0 and popping moves what is
  // left down. A result is posted far less often than it is written and the move is a few
  // kilobytes, so the simpler invariant is worth the memmove.
  char arena_[kCapacityBytes] = {0};
  Entry items_[kMaxResults];
  size_t count_ = 0;
  size_t used_ = 0;
  uint32_t dropped_ = 0;
  uint32_t held_ = 0;
};

}  // namespace mm
