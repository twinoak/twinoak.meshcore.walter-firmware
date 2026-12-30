// The boot that only puts the modem down (task p25-03).
//
// -- why there is one ---------------------------------------------------------------------------
//
// A call into the modem's library that the library gave up on is the last one of its boot, and
// the modem is reset by its line there and then (task p24-01, core/uplink/modem_calls.h). That
// task's report said of the modem after the pulse: read, not measured. The unit in service
// measured it on 30 December 2026 - 25.3 mA over an hour with one ordinary wake in it, against
// 15.4 and 16.8 mA the same morning on the firmware before, whose wakes ended with a take-down
// the modem answered (tasks/phase-24/FOLLOWUPS.md, *Found on the board, 30 December*). **The
// pulse restarts the modem and leaves it awake**: about 8 mA for as long as the unit sleeps.
//
// The one take-down known to leave the modem asleep is the one every ordinary wake ends with:
// the library asked for minimum functionality, and answered. After a call that was not answered
// the library cannot be asked again in that boot. **In the next boot it can.**
//
// -- what happens -------------------------------------------------------------------------------
//
//   the wake     runs to its end as it always did: its record, its journal, the radio told, the
//                seconds of its sleep worked out and written down. Then, **instead of the call
//                that sleeps, a restart** (core/cycle/sleep.cpp) - with one word more in the
//                retained record: a boot is owed, and whether the radio's line was to arm the
//                sleep (core/cycle/wake_reason.h, `PutDown`).
//   that boot    takes the word as the first thing it does. It starts the library - which, in a
//                boot that is not a wake from deep sleep, pulses the reset line itself and waits
//                for the modem's start (WalterModem.cpp, `begin()`) - asks the take-down through
//                the door, writes one line in the journal, and sleeps **what was left** of the
//                sleep the wake had decided: those seconds less the seconds this boot took, so
//                the wake after it is on the beat (task p22-01).
//
// **It is no wake.** It calls no server and nothing of the radio, runs no step of the ten, and
// counts nothing: the wake's number, the list of ten wakes, the counters a heartbeat carries and
// the record of where a wake was are what the wake before it left
// (`WakeReason::beginPutDown`, and `WakeProgress` is not begun at all).
//
// -- never twice --------------------------------------------------------------------------------
//
// One such boot for one wake. The restart is taken only from a record that says *none owed*, and
// a boot gets back to that in one way: by being a wake from deep sleep. So there is a sleep
// between any two of them, and no order of failures makes a loop of restarts:
//
//   its own take-down is not answered   the door has the line pulsed, once, as in any boot; the
//                                       journal's line says which call; **the sleep follows**.
//                                       The modem is awake through that sleep, as it was before
//                                       this task, and the next wake starts it.
//   it does not reach its sleep         a crash, the bound, the second task, the chip's watchdog:
//                                       the boot after is an ordinary wake that finds the word
//                                       taken, says so in the journal, and takes no restart of
//                                       its own whatever its modem does.
//
// -- bounded and watched like any boot ----------------------------------------------------------
//
// It makes two calls into the library, and the second task ends either at its ceiling
// (core/uplink/call_in_hand.h): `begin`, three commands, 105 s; `setOpState`, one, 45 s. Its own
// bound is those two and half a minute for everything that is not a call - `kPutDownBoundMs`,
// three minutes, under an ordinary wake's five - asked by the main task and by the second one,
// with the chip's watchdog a minute behind it (core/cycle/wake_guard.h). A host test holds the
// figure to the two ceilings.
//
// -- the journal's line -------------------------------------------------------------------------
//
// kind::kModemPutDown, 16 bytes:
//
//    0  how       u8   a PutDownHow
//    1  call      u8   the call that was not answered, by its number (core/uplink/call_in_hand.h);
//                      0 where every call was
//    2  took_s    u16  how long the boot had lasted when it went to sleep, capped
//    4  wakes     u32  the wake's number, as `wake` counts them - for kLost, the number of the
//                      wake that writes the line
//    8  owed_s    u32  what the wake's sleep had asked its timer for
//   12  slept_s   u32  what this boot asked it for
//
// Logic: no ESP-IDF include, no heap.
#pragma once

#include <cstddef>
#include <cstdint>

#include "core/update/journal.h"
#include "core/uplink/call_in_hand.h"

namespace core {
namespace cycle {

// What a boot that only puts the modem down may take: the ceilings of the two calls it makes,
// and this much for the rest - the boot itself, the journal's line, the pads.
constexpr std::uint32_t kPutDownMarginMs = 30000;
// `begin` (three commands) and `setOpState` (one), each the library's command time-out a command
// and the call's margin, and the margin above. Held to core/uplink/call_in_hand.cpp's table by
// host_test/core/cycle/test_modem_put_down.cpp.
constexpr std::uint32_t kPutDownBoundMs =
    (3 * uplink::kLibraryCommandMs * uplink::kLibraryCommandAttempts + uplink::kCallMarginMs) +
    (1 * uplink::kLibraryCommandMs * uplink::kLibraryCommandAttempts + uplink::kCallMarginMs) +
    kPutDownMarginMs;

enum class PutDownHow : std::uint8_t {
  kUnsaid = 0,
  kAsked = 1,        // the library started and the take-down went through the door
  kNotAnswered = 2,  // one of the two calls was not answered: the line, and the sleep
  kLost = 3,         // that boot did not reach its sleep: written by the wake after it
};

constexpr std::size_t kPutDownPayloadBytes = 16;
static_assert(kPutDownPayloadBytes <= update::kPayloadMax,
              "the payload has to fit a journal entry");

struct PutDownPayload {
  PutDownHow how = PutDownHow::kUnsaid;
  std::uint8_t call = uplink::kCallNone;
  std::uint16_t took_s = 0;
  std::uint32_t wakes = 0;
  std::uint32_t owed_s = 0;
  std::uint32_t slept_s = 0;
};

void encodePutDown(const PutDownPayload& payload, std::uint8_t out[kPutDownPayloadBytes]);
// False unless the entry is one of these.
bool decodePutDown(const update::Entry& entry, PutDownPayload* out);

// The entry in words, for `journal`: two sentences, no newline, each inside a console line.
void describePutDown(const PutDownPayload& p, char* first, std::size_t first_cap, char* second,
                     std::size_t second_cap);

}  // namespace cycle
}  // namespace core
