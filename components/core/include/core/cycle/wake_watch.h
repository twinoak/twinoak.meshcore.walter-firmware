// A wake is ended from outside its own task (task p24-02).
//
// On 27 December 2026 the unit in service was awake for forty-six hours. Its main task was inside
// a call into the modem's library that never returned (core/uplink/modem_calls.h), and nothing in
// this firmware could end that wake: the task watchdog watches the idle tasks, which a blocked
// task leaves running, and the bound on a wake (core/cycle/wake_guard.h) is asked by the main
// task as its loop turns - by the one task that was not turning.
//
// So the two questions are asked a second time, **once a second, by a task that is not the one
// being guarded** (components/platform/wake_watch_task.cpp is that task; this is what it asks):
//
//   has the modem call in hand outlasted its ceiling    core/uplink/call_in_hand.h: the library's
//                                                       time-out for each command the call can
//                                                       send, and fifteen seconds
//   has this wake outlasted its bound                   by the rule of `WakeGuard::tick()`, and
//                                                       with the guard's own figures
//
// and where the answer is yes it writes who asked into retained memory and restarts the board.
// Nothing else: no journal, no flash, no line on the console - the task this one stands in for
// may hold any lock there is.
//
// -- what each asker can see, and what it cannot ------------------------------------------------
//
//   `WakeGuard::tick()`   is the main task. It sees everything it knows at the moment it asks,
//                         and asks ten times a second while the loop turns. It cannot ask at all
//                         from inside a call that does not return, a loop that does not end, or a
//                         lock nobody gives back.
//   this                  runs whatever the main task is doing. It sees **what the main task told
//                         it** - the bound, when the wake was armed, `stay`, the call in hand -
//                         through words that cannot be read torn (core/told.h), and it asks the
//                         port about a USB host **itself**: a main task that blocked with a cable
//                         in would otherwise have left *a person is here* behind for ever. It
//                         cannot see a bound the main task was about to raise and had not yet
//                         told - which is a main task that is still turning, and its own tick is
//                         as near.
//
// Whichever asks first ends the wake; the other finds it ended.
//
// -- what holds it off --------------------------------------------------------------------------
//
// **The bound**: exactly what holds `tick()` off - a disarmed guard, a USB host and the minute
// after one goes, `stay` for its twelve hours. A raised bound is the bound.
//
// **A modem call past its ceiling: nothing.** With a cable in and with `stay`, a main task inside
// a call that will not return is a console that answers nothing, and the person at it is helped
// by a restart and by nothing else.
//
// -- the boot after -----------------------------------------------------------------------------
//
// `core::health::Restart::kModemCallStuck` with the call's number, or `kWakeOverrun` - the one
// the guard writes. Both are read as a watchdog (core/cycle/wake_reason.cpp), and the wake's
// progress record already says which step it was in (core/cycle/wake_progress.h).
//
// Logic: no ESP-IDF include, no heap. The restart, the clock and the port are interfaces, so a
// host test asks this object by hand and watches what it does.
#pragma once

#include <atomic>
#include <cstdint>

#include "core/health/health.h"
#include "core/told.h"
#include "core/uplink/call_in_hand.h"
#include "interfaces/clock.h"
#include "interfaces/restart.h"
#include "interfaces/sleeper.h"

namespace core {
namespace cycle {

// What the guard knows that decides whether its bound has passed, as it tells it.
struct BoundState {
  bool armed = false;
  bool staying = false;
  bool ended = false;  // the guard's own tick has asked for the restart already
  std::uint32_t bound_ms = 0;
  std::uint64_t armed_at_ms = 0;
  std::uint64_t staying_since_ms = 0;

  bool operator==(const BoundState& o) const {
    return armed == o.armed && staying == o.staying && ended == o.ended &&
           bound_ms == o.bound_ms && armed_at_ms == o.armed_at_ms &&
           staying_since_ms == o.staying_since_ms;
  }
};

// The same, as words another task reads whole (core/told.h). Written by `WakeGuard` whenever one
// of them changes, and by nothing else.
class BoundTold {
 public:
  void tell(const BoundState& s) {
    std::uint32_t words[kWords];
    pack(s, words);
    if (!told_.isTold(words)) told_.tell(words);
  }
  bool read(BoundState* out) const {
    std::uint32_t words[kWords];
    if (!told_.read(words)) return false;
    out->armed = (words[0] & 1u) != 0;
    out->staying = (words[0] & 2u) != 0;
    out->ended = (words[0] & 4u) != 0;
    out->bound_ms = words[1];
    out->armed_at_ms = words[2] | (static_cast<std::uint64_t>(words[3]) << 32);
    out->staying_since_ms = words[4] | (static_cast<std::uint64_t>(words[5]) << 32);
    return true;
  }

  // The other direction, one word: the second asker has ended this wake. The guard reads it at
  // its next tick and asks for nothing more - on a board there is no next tick.
  void endedOutside() { ended_outside_.store(1); }
  bool wasEndedOutside() const { return ended_outside_.load() != 0; }

  // **The second asker stood down, on purpose** (task p24-05, core/cycle/stall.h): the bench's
  // `stall all`, which leaves a wake to the chip's own watchdog and to nothing else. One word,
  // written by the guard for the stall and by nothing else (rail R27), and never taken back: the
  // wake it is said in ends in a reset.
  void standDown() { stood_down_.store(1); }
  bool stoodDown() const { return stood_down_.load() != 0; }

 private:
  static constexpr std::size_t kWords = 6;
  static void pack(const BoundState& s, std::uint32_t words[kWords]) {
    words[0] = (s.armed ? 1u : 0u) | (s.staying ? 2u : 0u) | (s.ended ? 4u : 0u);
    words[1] = s.bound_ms;
    words[2] = static_cast<std::uint32_t>(s.armed_at_ms);
    words[3] = static_cast<std::uint32_t>(s.armed_at_ms >> 32);
    words[4] = static_cast<std::uint32_t>(s.staying_since_ms);
    words[5] = static_cast<std::uint32_t>(s.staying_since_ms >> 32);
  }
  Told<kWords> told_;
  std::atomic<std::uint32_t> ended_outside_{0};
  std::atomic<std::uint32_t> stood_down_{0};
};

// What one asking came to.
enum class Asked : std::uint8_t {
  kNothing = 0,    // nothing has outlasted anything
  kModemCall = 1,  // the modem call in hand is past its ceiling: the restart was asked for
  kBound = 2,      // the wake is past its bound: the restart was asked for
  kEnded = 3,      // this object ended the wake at an earlier asking and asks no more
  kStoodDown = 4,  // the bench's `stall all` stood it down: it asks nothing, of either question
};

class WakeWatch {
 public:
  // `restart` is this task's own way to restart the board: on a board one that does nothing
  // first, because the main task's flushes the console and waits a tenth of a second, and a
  // blocked main task may hold the console (components/platform/wake_watch_task.cpp).
  WakeWatch(interfaces::Clock& clock, interfaces::Restart& restart, health::Health& health,
            interfaces::Sleeper& port);

  // The two things the main task tells, handed to the two that tell them
  // (`WakeGuard::tellOutside`, `uplink::ModemCalls::tellOutside`).
  BoundTold& bound() { return bound_; }
  uplink::CallInHand& call() { return call_; }

  // **Once a second, from the second task - and from nowhere else.** Asks both questions and
  // answers what it did.
  Asked ask();

  // What it did, for a test: which call it ended a wake in, and how long that call had been out.
  std::uint8_t endedInCall() const { return ended_call_; }
  std::uint32_t endedAfterMs() const { return ended_after_ms_; }
  bool ended() const { return ended_; }

 private:
  Asked end(health::Restart who, std::uint8_t detail, Asked how);

  interfaces::Clock& clock_;
  interfaces::Restart& restart_;
  health::Health& health_;
  interfaces::Sleeper& port_;
  BoundTold bound_;
  uplink::CallInHand call_;
  // The last whole reading of each, which is what a second with no whole reading is judged by.
  BoundState last_bound_{};
  uplink::InHand last_call_{};
  // The cable, as this task itself has seen it: `WakeGuard::usbHostIs`'s rule, counted here.
  std::uint64_t usb_gone_at_ms_ = 0;
  std::uint32_t ended_after_ms_ = 0;
  bool usb_host_ = false;
  bool usb_gone_known_ = false;
  bool ended_ = false;
  std::uint8_t ended_call_ = uplink::kCallNone;
};

}  // namespace cycle
}  // namespace core
