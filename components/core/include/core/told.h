// A few words one task writes and another reads, **never torn** (task p24-02).
//
// The second task that ends a wake (core/cycle/wake_watch.h) has to read what the main task knows
// - when the wake was armed and with what bound, which modem call is out and since when - while
// the main task may be in the middle of changing it, on the other core or one instruction into the
// write when it was preempted. A reader that saw half of a change could end a wake that was fine.
//
// So the words are written under a count (a *seqlock*):
//
//   the writer   adds one to the count (it is now odd), stores the words, adds one again (even);
//   the reader   reads the count, the words, and the count again - and has a reading only when
//                the two counts are the same and even. Anything else is *not this time*.
//
// Every word and the count are `std::atomic<std::uint32_t>`, so no read of one is a data race and
// none is ever half a word; the count is what makes the words belong together. Neither side can
// ever wait for the other - which is the point: the reader is the thing that must run when the
// writer never runs again. On the host a 32-bit atomic is one instruction. On the unit the build
// carries ESP-IDF's guard for external memory (CONFIG_STDATOMIC_S32C1I_SPIRAM_WORKAROUND, which
// CONFIG_SPIRAM turns on), so the compiler calls ESP-IDF for each one, and for a word in internal
// memory - which these are: they are static - that is the chip's own compare-and-store, in a loop
// that no other task can hold up. Had the word been in external memory it would be a critical
// section of a few instructions, which a blocked task is never inside either. So the standard's
// `is_always_lock_free` is false in that build and is not asserted here; what is relied on is
// only that an operation on one word ends, whatever any other task is doing.
//
// **One writer.** Two tasks writing would need a lock between them, and there is one: the main
// task, which is the only one that arms a wake or calls the modem's library.
//
// **A reader that is refused does not wait.** `read()` tries a few times and then answers false,
// and its caller goes on with the reading it had a second ago. A writer stopped for ever between
// its two additions - which no blocked task is, because the two are a handful of instructions
// apart with no call between them - would otherwise take the reader with it.
#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>

namespace core {

template <std::size_t N>
class Told {
 public:
  // The writer's side. `words` is all of them, every time.
  void tell(const std::uint32_t words[N]) {
    count_.fetch_add(1);
    for (std::size_t i = 0; i < N; ++i) words_[i].store(words[i]);
    count_.fetch_add(1);
  }

  // The writer's own look at what it last told: no count, because nobody else writes.
  bool isTold(const std::uint32_t words[N]) const {
    for (std::size_t i = 0; i < N; ++i) {
      if (words_[i].load() != words[i]) return false;
    }
    return true;
  }

  // The reader's side. False: no whole reading could be had in `kTries` tries, and `out` is
  // untouched.
  bool read(std::uint32_t out[N]) const {
    for (int attempt = 0; attempt < kTries; ++attempt) {
      const std::uint32_t before = count_.load();
      if ((before & 1u) != 0) continue;
      std::uint32_t got[N];
      for (std::size_t i = 0; i < N; ++i) got[i] = words_[i].load();
      if (count_.load() != before) continue;
      for (std::size_t i = 0; i < N; ++i) out[i] = got[i];
      return true;
    }
    return false;
  }

 private:
  static constexpr int kTries = 4;
  std::atomic<std::uint32_t> count_{0};
  std::atomic<std::uint32_t> words_[N] = {};
};

}  // namespace core
