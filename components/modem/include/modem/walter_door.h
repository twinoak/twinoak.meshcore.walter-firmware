// The one door into `walter-modem` (task p24-01). Every call this firmware makes into the library
// is made by `ask()` below and by nothing else: rail R26 of tools/check_rails.py fails the build
// on a `WalterModem::` call written anywhere outside the argument of one.
//
// What the door does is small, and it is the whole point that it is in one place:
//
//   * it **knows the call's name** - the library's function, as a literal - so that the journal,
//     `lte` and the wake after can say which call it was;
//   * it **hands the library a response structure**, always. Most of the library's calls take one
//     as an optional argument and this firmware used to leave it out wherever it only wanted the
//     boolean - which is how a command the library had timed out came back as a plain *false* and
//     was read as a refusal. On 27 December 2026 a dial that got no answer in thirty seconds was
//     journalled as *the modem refused the connection* (core/uplink/modem_calls.h has the rest);
//   * it **reads how the call ended**: answered; refused (the modem said `ERROR`, or the library
//     said no before asking); or **not answered** - `WALTER_MODEM_STATE_TIMEOUT` in the response,
//     which is what the library's command task writes when it gives up on a command
//     (WalterModem.cpp, `_processModemCMD`) - and tells core/uplink/modem_calls.h, which is the
//     rule: after one call that was not answered the line is pulsed and **the library is not
//     called again in this boot**. From then on `ask()` returns kNotAsked without running the call
//     it was given.
//
// Two of the library's calls have no response to read. `begin()` takes none: a false from it is
// read as not answered, because both ways it can fail are a command of its own that got no answer
// (`reset()` waiting for `+SYSSTART`, and the two report configurations after it) and because a
// second `begin()` would create the library's queues and tasks a second time over the first.
// `tlsWriteCredential()` passes NULL to its own command: a false from it is read by the clock -
// not answered when it took the library's whole command time-out, refused when it came back
// sooner. `askWithout()` is the door for those two, for the two event handlers, which send no
// command at all, and for `getNetworkRegState()`, which has no response to read - so that the
// rule and the rail have no exception.
//
// -- and a call that never comes back at all (task p24-02) ---------------------------------------
//
// Everything above is about a call that **returns** and says how it ended. The library's caller
// waits on a condition variable with no time-out of its own, and on 27 December 2026 the call
// that hung simply did not return. So `ask()` and `askWithout()` also say **which call is out and
// since when** before they enter the library, and take it back when it returns - through
// `ModemCalls::begin` and `end`, which they already call - and a second task asks once a second
// whether that call has outlasted its ceiling (core/cycle/wake_watch.h). The ceiling is the
// library's command time-out for each command the call can send, and fifteen seconds:
//
//   **the table is core/uplink/call_in_hand.cpp** - every name this door is handed, with the
//   commands that call can send, read in the library at 1.5.0. It is in core/ and not in this
//   directory because the boot after has to turn the number back into the name, and because the
//   host tests' modem goes through the same `begin` and `end`; a host test reads this component's
//   sources and fails on a name the table does not have. What is held **here** is the two Kconfig
//   figures the ceilings are worked out from, by the static assertions below.
//
// (`getNetworkRegState()` was described in this header as reading a buffer. At 1.5.0 it queues
// `AT+CEREG?` and waits for it without a time-out of its own - WalterModem.cpp - so it is one
// command like the rest, and it is exactly the kind of call the second task is for.)
#pragma once

#include <cstdint>

#include "sdkconfig.h"

#include "core/uplink/modem_calls.h"
#include "interfaces/clock.h"

namespace modem {

// The library's time-out for one command, which is also how long a call with no response to read
// has to have taken to be read as not answered. CONFIG_INT in WalterModem.cpp falls back to
// 180000 when the Kconfig symbol is missing; this firmware's build always has it (30000, the
// library's Kconfig default, sdkconfig.defaults).
#ifdef CONFIG_WALTER_MODEM_CMD_TIMEOUT_MS
constexpr std::uint32_t kLibraryCommandTimeoutMs = CONFIG_WALTER_MODEM_CMD_TIMEOUT_MS;
#else
constexpr std::uint32_t kLibraryCommandTimeoutMs = 180000;
#endif

// The ceilings of core/uplink/call_in_hand.h are worked out from these two, as that file has
// them: one command is given up on after 30 s, and is sent once.
static_assert(kLibraryCommandTimeoutMs == core::uplink::kLibraryCommandMs,
              "a modem call's ceiling is worked out from the library's command time-out: "
              "CONFIG_WALTER_MODEM_CMD_TIMEOUT_MS and core/uplink/call_in_hand.h must agree");
#ifdef CONFIG_WALTER_MODEM_DEFAULT_CMD_ATTEMPTS
static_assert(CONFIG_WALTER_MODEM_DEFAULT_CMD_ATTEMPTS == core::uplink::kLibraryCommandAttempts,
              "a modem call's ceiling counts each command once: "
              "CONFIG_WALTER_MODEM_DEFAULT_CMD_ATTEMPTS and core/uplink/call_in_hand.h must agree");
#else
#error "CONFIG_WALTER_MODEM_DEFAULT_CMD_ATTEMPTS is not set: a modem call's ceiling cannot be held to it"
#endif

// The library's word for *I gave up on this command* in a response's `result`:
// WALTER_MODEM_STATE_TIMEOUT. By its number, because this header is included by main/ - which
// builds the door - and main/ may not see the library's own header (the library is a private
// requirement of this component, so that nothing outside it can name a WalterModem symbol).
// components/modem/walter_uplink.cpp holds the number to the library's enumerator.
constexpr int kLibraryStateTimeout = 2;

// The library counts its time-out in ticks from the moment its own task takes the command, so a
// call that timed out can read a little under the figure on this firmware's clock. A second of
// slack: a write of a certificate that was refused comes back in milliseconds.
constexpr std::uint32_t kClockSlackMs = 1000;

// How a call with no response to read is judged when it comes back false.
enum class NoResponse : std::uint8_t {
  kFalseIsNotAnswered,  // `begin()`
  kByTheClock,          // `tlsWriteCredential()`: not answered when it took the whole time-out
  kNeverUnanswered,     // sends no command: a handler, the buffered registration state
};

class WalterDoor {
 public:
  WalterDoor(core::uplink::ModemCalls& calls, interfaces::Clock& clock)
      : calls_(calls), clock_(clock) {}

  // One call into the library. `call` is given the response structure and returns what the
  // library returned. `rsp` is the caller's, so that it can read the answer afterwards; it is
  // cleared first, and left cleared when the call was not made. `Rsp` is the library's
  // WalterModemRsp and nothing else; it is a parameter only so that this header need not name it.
  template <typename Rsp, typename Call>
  core::uplink::CallEnd ask(const char* name, Rsp* rsp, Call&& call) {
    *rsp = {};
    if (!calls_.begin(name)) return core::uplink::CallEnd::kNotAsked;
    const bool ok = call(rsp);
    return calls_.end(ok, !ok && static_cast<int>(rsp->result) == kLibraryStateTimeout);
  }

  // The same for a call that takes no response structure (the header says which and why).
  template <typename Call>
  core::uplink::CallEnd askWithout(const char* name, NoResponse how, Call&& call) {
    if (!calls_.begin(name)) return core::uplink::CallEnd::kNotAsked;
    const std::uint64_t began = clock_.nowMs();
    const bool ok = call();
    bool not_answered = false;
    if (!ok && how == NoResponse::kFalseIsNotAnswered) not_answered = true;
    if (!ok && how == NoResponse::kByTheClock) {
      not_answered = clock_.nowMs() - began + kClockSlackMs >= kLibraryCommandTimeoutMs;
    }
    return calls_.end(ok, not_answered);
  }

  // Whether a call may still be made: false from the first one that was not answered.
  bool open() const { return calls_.mayAsk(); }

  core::uplink::ModemCalls& calls() { return calls_; }
  const core::uplink::ModemCalls& calls() const { return calls_; }

 private:
  core::uplink::ModemCalls& calls_;
  interfaces::Clock& clock_;
};

// True for the one end that is a yes.
inline bool answered(core::uplink::CallEnd end) { return end == core::uplink::CallEnd::kAnswered; }

}  // namespace modem
