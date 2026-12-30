// The bench can stall a wake on purpose (task p24-05).
//
// The bound on a wake was in this firmware from phase 3, and nobody ever saw it end a blocked
// wake on a board, because nothing could block one on purpose. On 27 December 2026 a real wake
// blocked - in a call into the modem's library that never returned - and the bound was not
// placed to see it (tasks/phase-24/README.md). Three things now stand between a stuck wake and a
// flat battery:
//
//   the door's rule and the second task's ceiling on a call   core/uplink/modem_calls.h,
//                                                             core/uplink/call_in_hand.h
//   the wake's bound, asked by a second task                  core/cycle/wake_watch.h
//   the chip's own watchdog, at the bound and a minute        core/cycle/chip_watchdog.h
//
// and a unit goes up a mast only after each has been **seen** to work on a board. This is the
// fault each of them is for, made on purpose:
//
//   `stall modem`   the next call through the door does not return. The door has said which
//                   call is out and since when, as it does for every call, and then nothing
//                   comes back: the second task ends the wake at that call's ceiling.
//   `stall main`    the main task blocks at the start of step 5, outside any modem call. The
//                   second task ends the wake at its bound.
//   `stall all`     as `main`, and the second task is stood down too. Nothing of this firmware
//                   is left that answers, and the chip's watchdog ends the wake a minute after
//                   the bound.
//
// And since task p25-03 a fourth, which is no stall of the wake at all and is kept here because
// everything else about it is the same - one, for one wake, by a person at a cable:
//
//   `stall unanswered`  the next call through the door is **not answered**: the library is not
//                   entered, thirty seconds pass - its own time-out for a command - and the door
//                   ends the call as one the library gave up on. The modem is reset by its line,
//                   nothing more is asked in that boot, the wake goes on to its end, restarts
//                   once, and the boot after puts the modem down by a call and sleeps
//                   (core/cycle/modem_put_down.h). It is the one way a desk has to see that boot
//                   and to measure the sleep after it: a healthy modem leaves no call unanswered
//                   for the asking. Nothing ends the wake from outside; it ends itself.
//
// -- the rules of a fault on purpose ------------------------------------------------------------
//
// **One, for one wake.** A stall is armed by a person at the console, one at a time, and it is
// taken off by the stall itself **before it stalls** - in the same write that says this wake was
// stalled on purpose - so that the boot after it is an ordinary one and says what the wake
// before was.
//
// **For the next wake that runs with no USB host on the port.** A stall does nothing in a boot
// that found a host, nothing while one is there now, and nothing under `stay`: those are a
// person's wakes, and under a host neither the bound nor the chip's watchdog applies, so a
// stalled wake there would be ended by nobody (core/cycle/wake_guard.h). So `cycle now` at a
// cable runs as it always did and leaves the stall armed, and so does `lte up`. `main` and
// `all` wait for a wake that reaches step 5; `modem` waits for a wake that calls the modem - a
// wake the uplink's backoff keeps from it leaves the stall armed for the next.
//
// **Kept where a power cut takes it.** Three bits of the retained record of where a wake is
// (core/cycle/wake_progress.h says why there). A reset and a deep sleep leave them; switching
// the unit off and on is the other way to take a stall off.
//
// **Nothing but a person at a cable reaches it.** `armAtTheConsole()` is called by the console's
// `stall` command and by nothing else, and the console is fed by the USB port and by nothing
// else: no job type, no answer of the server's, no setting and no line over the radio's link
// arms one. Rail R27 of tools/check_rails.py holds both halves of that sentence.
//
// **It blocks as a blocked task does.** A second of the clock's delay at a time, for ever: the
// idle tasks run, so the task watchdog has nothing to say, and nothing here turns the main
// task's loop - no pump, no tick of the guard - which is the state 27 December's wake was in.
//
// Logic: no ESP-IDF include, no heap.
#pragma once

#include <cstdint>

#include "core/cycle/wake_guard.h"
#include "core/cycle/wake_progress.h"
#include "core/cycle/wake_reason.h"
#include "core/uplink/modem_calls.h"
#include "interfaces/clock.h"
#include "interfaces/sleeper.h"

namespace core {
namespace cycle {

// Which stall. The numbers are the bits of the retained record.
enum class StallKind : std::uint8_t {
  kNone = 0,
  kModem = 1,
  kMain = 2,
  kAll = 3,
  kUnanswered = 4,  // task p25-03
};

// How long a call that `stall unanswered` leaves unanswered is out: the library's own time-out
// for one command, which is what the shortest real one costs.
constexpr std::uint32_t kStallUnansweredMs = uplink::kLibraryCommandMs;

// The word a person types after `stall`: `modem`, `main`, `all`, `unanswered`; `off` for none.
const char* name(StallKind kind);
// The whole line, which is what the wake's record carries: `stall modem`. Empty for none.
const char* line(StallKind kind);
// What the wake an armed stall is for will do, and what ends it: a clause each.
const char* does(StallKind kind);
const char* endedBy(StallKind kind);

// The step `main` and `all` block at the start of: the fifth, the band - the last one before the
// modem is touched, so the main task is blocked outside any modem call.
constexpr std::uint8_t kStallStep = 5;

class Stall final : public uplink::CallStall {
 public:
  Stall(WakeProgress& progress, WakeGuard& guard, const WakeReason& reason,
        interfaces::Sleeper& port, interfaces::Clock& clock);

  // What is armed, read out of the retained record. kNone after a power cut.
  StallKind armed() const;

  // **The console's `stall` command, and nothing else** (rail R27). `kNone` takes the armed one
  // off. False when the record would not take it - a duty cycle that was never begun.
  bool armAtTheConsole(StallKind kind);

  // Whether an armed stall would stall here and now: this boot found no USB host, there is none
  // now, and `stay` is not on.
  bool wouldStallNow() const;

  // The wake cycle, as each step is begun (1 to 10). **Does not return** where `main` or `all`
  // is armed, the step is the fifth and the wake is nobody's.
  void atStep(std::uint8_t step);

  // The door, after it has said which call is out and before the library is entered
  // (uplink::CallStall). **Does not return** where `modem` is armed and the wake is nobody's.
  // True where `unanswered` is, thirty seconds later: the door ends the call as not answered.
  // False for every call of every wake nobody armed anything for.
  bool aCallBegins() override;

 private:
  // For ever, a second at a time.
  void block();

  WakeProgress& progress_;
  WakeGuard& guard_;
  const WakeReason& reason_;
  interfaces::Sleeper& port_;
  interfaces::Clock& clock_;
};

}  // namespace cycle
}  // namespace core
