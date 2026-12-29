// A call the modem's library timed out is the last one of its boot (task p24-01).
//
// -- what happened on 27 December 2026 ---------------------------------------------------------
//
// The unit in service dialled the server in wake 722 and got no answer for thirty seconds. The
// wake wrote its record, told the radio it was going to sleep and asked the modem to go down.
// That call never returned, and the unit stayed awake for forty-six hours on a mast
// (tasks/phase-24/README.md has the journal and the readings). Read in the library at 1.5.0:
//
//   1. the modem's own bound on a dial and the library's command time-out were both 30 s, and the
//      library's starts first - so the library gave up first and the modem's `ERROR` came a
//      moment later;
//   2. on its time-out the library marks the command *notified*; the caller wakes, marks it
//      *complete* and leaves, and the command stays the current one until the library's task
//      turns again;
//   3. the modem's late answer is the next thing that task reads. It is handed to the current
//      command before the switch that would have given it up, and an error line finishes it a
//      second time: *notified* again, with no caller left to complete it;
//   4. the switch's case for that state waits for the other thread. The current command is never
//      given up, every later command is queued behind it and never sent, and its caller waits on
//      a condition variable that has no time-out.
//
// And in the wake of 29 December the first dial timed out and the next call was answered with
// another command's answer. **After one time-out nothing the library says can be trusted, and a
// call into it may never come back.**
//
// -- the rule ----------------------------------------------------------------------------------
//
// So: from the first call that was **not answered** until the next boot, no call into the library
// is made at all, and at that moment the modem is put down by the one thing that needs no answer,
// its reset line (interfaces/modem_reset.h) - so that nothing it still had to say arrives late.
// *Not answered* is the library's own time-out for a command, and a start of the library that
// came back false, which has no response to read. A call the modem answered with an error is
// *refused* and is an answer like any other: the next call is made.
//
// This class is that rule and nothing else. It is held by the one door every call into the
// library goes through (components/modem/include/modem/walter_door.h, rail R26) and by the host
// tests' modem (host_test/sim/modem_library.h), which goes through the same two methods - so the
// thing a test holds is the thing the board runs.
//
// It also decides **how the modem is put down on the way into a sleep** (core/cycle/sleep.cpp,
// step 4), because that is the call that hung:
//
//   the library was started and may be asked   by the modem's own answer to the take-down - and
//                                              by the line if that call is not answered either
//   a call was not answered in this boot       by nothing more: the line was pulsed then, and it
//                                              is pulsed once
//   the library was never started, and this    by the line: the modem is not reset with the chip,
//   boot is not a wake from deep sleep         and what it was left doing by the boot before - a
//                                              crash, a watchdog, the bound - is not known
//   the library was never started, and this    by nothing, as before: the sleep before this wake
//   boot is a wake from deep sleep             left it down
//
// The boot is the unit of all of it: the library's state is RAM, a wake from deep sleep is a
// boot, and an object of this class lives for one.
#pragma once

#include <cstddef>
#include <cstdint>

#include "core/uplink/call_in_hand.h"
#include "interfaces/clock.h"
#include "interfaces/modem_reset.h"

namespace core {
namespace uplink {

// How one call into the library ended.
enum class CallEnd : std::uint8_t {
  kAnswered = 0,     // the modem answered, and the answer was the one hoped for
  kRefused = 1,      // the modem answered with an error, or the library refused before asking
  kNotAnswered = 2,  // the library's own time-out, or a start that came back false
  kNotAsked = 3,     // the rule above: an earlier call of this boot was not answered
};

const char* describe(CallEnd end);

// How the modem goes down on the way into a sleep.
enum class WayDown : std::uint8_t {
  kAsk = 0,          // ask the library, through the door
  kByLine = 1,       // the line was pulsed by this very question
  kLineAlready = 2,  // the line was pulsed earlier in this boot: nothing more
  kNothing = 3,      // nothing to do: never started, and the sleep before left it down
};

const char* describe(WayDown way);

// The one call of this boot that was not answered.
struct Unanswered {
  bool happened = false;
  // The door's own name for the call: a string literal, the library's function. Never nullptr.
  const char* call = "";
  std::uint32_t at_ms = 0;    // when it came back, on this boot's clock
  std::uint32_t took_ms = 0;  // how long it had been out
  bool line_pulsed = false;   // the line took the pulse (false: the driver refused a step of it)
};

// **A call that is made not to return, on purpose** (task p24-05, core/cycle/stall.h): the
// bench's `stall modem`. Asked at every call, after the second task has been told which call is
// out and before the library is entered; the one implementation there is returns at once unless
// a person armed it at the console, and then does not return at all. An interface because this
// directory knows nothing of the duty cycle the stall is kept by.
class CallStall {
 public:
  virtual void aCallBegins() = 0;

 protected:
  ~CallStall() = default;
};

// (The words for it are core/cycle/modem_unanswered.h's `describeNow`: nothing under
// core/uplink/ formats text, which host_test/core/uplink/test_uplink_no_allocation.cpp holds.)

class ModemCalls {
 public:
  // `woke_from_sleep`: whether this boot is a wake from deep sleep, which is also what decides
  // whether the library pulses the line itself when it is started (WalterModem.cpp, `begin()`).
  ModemCalls(interfaces::ModemResetLine& line, interfaces::Clock& clock, bool woke_from_sleep)
      : line_(line), clock_(clock), woke_from_sleep_(woke_from_sleep) {}

  // May the library be asked anything at all. False from the first call that was not answered.
  bool mayAsk() const { return !unanswered_.happened; }

  // A call named `name` is about to be made. False: it must not be, and the caller answers
  // CallEnd::kNotAsked without touching the library. `name` has to outlive this object - the
  // door hands a literal.
  bool begin(const char* name);

  // The call begin() allowed has come back. `ok` is what the library returned and `not_answered`
  // whether a false was its own time-out (or a start with no response to read). On the first one
  // not answered the line is pulsed, here, before this returns.
  CallEnd end(bool ok, bool not_answered);

  // The way into a sleep (the table above). `library_started`: whether the library is running in
  // this boot. Pulses the line itself where the answer is kByLine; where it is kAsk the caller
  // makes the take-down's call through the door, and end() does the rest if that goes unanswered.
  WayDown wayDown(bool library_started);

  const Unanswered& unanswered() const { return unanswered_; }
  bool wokeFromSleep() const { return woke_from_sleep_; }

  // **Which call is out, told to the task that ends one that never returns** (task p24-02,
  // core/uplink/call_in_hand.h): begin() says which and since when before the library is
  // entered, end() takes it back. nullptr - the default - tells nobody. Called once, before the
  // first call.
  void tellOutside(CallInHand* told) { told_ = told; }

  // The bench's stall of a call (above). nullptr - the default - is a door with none. Called
  // once, before the first call.
  void stallWith(CallStall* stall) { stall_ = stall; }

  // What was counted in this boot: calls that reached the library, calls the rule kept from it,
  // and pulses of the line (0 or 1).
  std::uint32_t asked() const { return asked_; }
  std::uint32_t notAsked() const { return not_asked_; }
  std::uint32_t linePulses() const { return line_pulses_; }

 private:
  // The line, once a boot.
  bool pulseOnce();

  interfaces::ModemResetLine& line_;
  interfaces::Clock& clock_;
  Unanswered unanswered_{};
  CallInHand* told_ = nullptr;
  CallStall* stall_ = nullptr;
  const char* in_hand_ = nullptr;
  std::uint64_t began_ms_ = 0;
  std::uint32_t asked_ = 0;
  std::uint32_t not_asked_ = 0;
  std::uint8_t line_pulses_ = 0;
  bool line_ok_ = false;
  bool woke_from_sleep_;
};

}  // namespace uplink
}  // namespace core
