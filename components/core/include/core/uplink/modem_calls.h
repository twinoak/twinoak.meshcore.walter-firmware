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
// step 4), because that is the call that hung.
//
// -- the ways down (task p25-03) -----------------------------------------------------------------
//
// Task p24-01 put the modem down by its reset line wherever it could not be asked, and asked
// nothing of it afterwards. Its report said of that: read, not measured. The unit in service
// measured it on 30 December 2026: 25.3 mA over an hour with one ordinary wake in it, against
// 15.4 and 16.8 mA the same morning on the firmware before (tasks/phase-24/FOLLOWUPS.md). **The
// pulse restarts the modem and leaves it awake**, about 8 mA for as long as the unit sleeps. The
// one take-down known to leave the modem asleep is the one every ordinary wake ends with: the
// library asked for minimum functionality, and answered.
//
// So the line is a way to stop the modem talking and never a way to put it down, and **wherever
// the modem can be asked, it is asked**. Every row, and why:
//
//   1  the library was started and may be     `kAsk`: by the modem's own answer to the take-down.
//      asked                                  Every ordinary wake.
//   2  the library was never started, and     `kNothing`: the sleep before this wake left the
//      this boot is a wake from deep sleep    modem down, and nothing has touched it since. **True
//                                             because row 7 takes the one case where it was not.**
//   3  the library was never started, and     `kStartAndAsk`: the modem is not reset with the
//      this boot is not a wake from deep      chip, and what the boot before left it doing - a
//      sleep                                  crash, a watchdog, the bound, a person's reset - is
//                                             not known. Until p25-03 this was the line. No call
//                                             of this boot went unanswered, so the library can be
//                                             asked: it is started - which pulses the line itself
//                                             and waits for the modem's start, WalterModem.cpp,
//                                             `begin()` - and then asked the take-down.
//   4  a call of this boot was not answered   `kLineAlready`: nothing more in this boot. The line
//                                             was pulsed at that call and is pulsed once; the
//                                             library may not be asked again before a boot (the
//                                             rule above). **In the next boot it can be**, so the
//                                             sleep is put off by one restart: the wake writes its
//                                             record and tells the radio as it always did, and the
//                                             boot after it is row 3 and nothing else - the start,
//                                             the take-down, and what was left of the sleep
//                                             (core/cycle/modem_put_down.h). The take-down of rows
//                                             1 and 3 going unanswered is this row too.
//   5  row 4, in the boot that only puts the  `kLineAlready`, and the sleep: **asking was tried
//      modem down - or in the boot after      in this boot and failed**, and one such boot for one
//      one that did not reach its sleep       wake is all there is. The modem sleeps awake until
//                                             the next wake starts it. Never a second restart.
//   6  the library was never started, this    `kByLine`: **it must not be asked.** Two boots in a
//      boot is not a wake from deep sleep,    row were ended from outside inside a call into the
//      and the wake said it must not be       library that never returned (core/cycle/wake_watch.h,
//      asked (`mustNotAsk()`)                 task p24-02), and this boot exists to reach a sleep
//                                             without a third. A take-down is two calls into that
//                                             same library. The line, and the wake from that sleep
//                                             is an ordinary one that starts the modem again.
//   7  the library was never started, this    `kStartAndAsk` (task p26-03): rows 5 and 6 went to
//      boot is a wake from deep sleep, and    sleep with the modem awake, about 8 mA for as long
//      **the sleep before left the modem      as the unit sleeps, and what keeps a wake from the
//      awake by its line** (`leftAwake()`)    modem - the battery's band, the uplink's backoff -
//                                             is what a unit with little left is kept by. Until
//                                             p26-03 such a wake was row 2, and the modem stayed
//                                             awake for another interval, and the next. So the
//                                             library is started for the take-down alone - in a
//                                             wake from deep sleep its start resets nothing: `AT`,
//                                             and the two reports (WalterModem.cpp, `begin()` and
//                                             `_sleepWakeup()`) - and asked. No server is called
//                                             for it and nothing of the wake's steps moves. Not
//                                             answered is row 4, and then 5. Row 6 comes first: a
//                                             boot that must not ask does not ask for this.
//
// The line alone is left in rows 5 and 6, and nowhere else.
//
// **What a sleep after row 5 or 6 is remembered by** is one bit of the retained wake record
// (core/cycle/wake_reason.h, `modemLeftAwake()`), written by the sleep and taken back by the one
// thing that ends it: a take-down the modem answered - `downAnswered()` below, which is this
// class's word for *the last way down was by asking, and the answer came*.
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
  kByLine = 1,       // the line was pulsed by this very question: it must not be asked
  kLineAlready = 2,  // the line was pulsed earlier in this boot: nothing more
  kNothing = 3,      // nothing to do: never started, and the sleep before left it down
  kStartAndAsk = 4,  // never started in a boot that is not a wake from deep sleep, or in a wake
                     // whose sleep left the modem awake by its line: start the library through
                     // the door, then ask (tasks p25-03 and p26-03)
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
  // The bench made it so (`stall unanswered`, core/cycle/stall.h): the library was never entered.
  bool on_purpose = false;
};

// **A call that is made not to return, on purpose** (task p24-05, core/cycle/stall.h): the
// bench's `stall modem`. Asked at every call, after the second task has been told which call is
// out and before the library is entered; the one implementation there is returns at once unless
// a person armed it at the console, and then does not return at all. An interface because this
// directory knows nothing of the duty cycle the stall is kept by.
//
// **And a call that is made not to be answered, on purpose** (task p25-03): the bench's
// `stall unanswered`, which is the one way a desk has to see what follows such a call - a healthy
// modem will not leave one unanswered for the asking. True from `aCallBegins()` is that: the
// library is not entered, and the call ends as one the library gave up on does - the line pulsed,
// nothing more asked in this boot - after the time the library would have taken to give up.
class CallStall {
 public:
  virtual bool aCallBegins() = 0;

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
      : line_(line),
        clock_(clock),
        line_ok_(false),
        must_not_ask_(false),
        woke_from_sleep_(woke_from_sleep),
        left_awake_(false),
        awaiting_down_(false),
        down_answered_(false) {}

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
  // makes the take-down's call through the door, and where it is kStartAndAsk the library's start
  // before it - and end() does the rest if either goes unanswered.
  WayDown wayDown(bool library_started);

  // **The sleep before this boot left the modem awake by its line** (the table's row 7, task
  // p26-03): said by the sleep, from the retained record, before it asks for the way down. It
  // changes one answer of wayDown() - a wake from deep sleep that never started the library -
  // and nothing else.
  void leftAwake() { left_awake_ = true; }
  bool wasLeftAwake() const { return left_awake_; }
  // **The modem is down by its own answer**: the last wayDown() said to ask, and the take-down
  // that followed it - `setOpState`, the one call both of the door's users make there - came
  // back answered. False from the next wayDown() until that one's answer, and false for ever
  // where the way was the line. It is what takes the retained word back.
  bool downAnswered() const { return down_answered_; }
  // The answer of the last wayDown(), for the journal's line.
  WayDown lastWayDown() const { return static_cast<WayDown>(last_way_); }

  // **The library must not be asked in this boot, and has not been** (the table's row 6): said by
  // the wake that follows two ended from outside inside a call that never returned
  // (core/cycle/wake_cycle.cpp, step 6). It changes one answer of wayDown() and nothing else.
  void mustNotAsk() { must_not_ask_ = true; }
  bool mustNotBeAsked() const { return must_not_ask_; }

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
  // The table, and nothing kept of the answer.
  WayDown decideWayDown(bool library_started);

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
  std::uint8_t last_way_ = static_cast<std::uint8_t>(WayDown::kNothing);
  // One byte of bits and not six bools: this object is in main/'s static storage, and every byte
  // of that moves the heap the 20 kB kept scratch comes out of (tools/heap_at_start.py). With the
  // two bytes above it the word these four share is the one the four bools had.
  bool line_ok_ : 1;
  bool must_not_ask_ : 1;
  bool woke_from_sleep_ : 1;
  bool left_awake_ : 1;
  bool awaiting_down_ : 1;   // wayDown() said to ask, and the take-down has not come back yet
  bool down_answered_ : 1;
};

}  // namespace uplink
}  // namespace core
