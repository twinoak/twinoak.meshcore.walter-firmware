// The journal's entry for a modem call that was not answered (task p24-01): which call, in which
// wake, and that the modem was reset by its line. The rule itself is core/uplink/modem_calls.h;
// this is what it leaves in flash, so that a unit read weeks later says it happened - the unit of
// 27 December 2026 could only be read at all because its journal is in flash.
//
// Written by the sleep (core/cycle/sleep.cpp, step 4), once a boot, after the modem is down: that
// is the one place every such wake passes, whether the call that went unanswered was a dial in
// the middle of the wake or the take-down itself. A wake that never reaches its sleep is ended
// from outside and says so in its own words at the next boot (core/cycle/wake_progress.h).
//
// kind::kModemUnanswered, 40 bytes:
//
//    0  flags     u8   bit 0: the line took the pulse; bit 1: this boot was a wake from deep sleep;
//                      bit 2 (task p25-03): the bench made it so, with `stall unanswered`
//    1  spare     u8   0
//    2  at_s      u16  seconds into the boot when the call came back, capped
//    4  took_ms   u32  how long the call had been out
//    8  wakes     u32  the wake's number, as `wake` counts them
//   12  at_epoch  u32  the time of day when the entry was written, 0 when the unit had none
//   16  call[24]       the library's function and a 0: the longest name the door is given
//                      (`setNetworkSelectionMode`) is twenty-three characters
#pragma once

#include <cstddef>
#include <cstdint>

#include "core/update/journal.h"
#include "core/uplink/modem_calls.h"

namespace core {
namespace cycle {

constexpr std::size_t kUnansweredCallBytes = 24;
constexpr std::size_t kUnansweredPayloadBytes = 16 + kUnansweredCallBytes;
static_assert(kUnansweredPayloadBytes <= update::kPayloadMax,
              "the payload has to fit a journal entry");

constexpr std::uint8_t kUnansweredLinePulsed = 0x01;
constexpr std::uint8_t kUnansweredWokeFromSleep = 0x02;
constexpr std::uint8_t kUnansweredOnPurpose = 0x04;

struct UnansweredPayload {
  bool line_pulsed = false;
  bool woke_from_sleep = false;
  bool on_purpose = false;
  std::uint16_t at_s = 0;
  std::uint32_t took_ms = 0;
  std::uint32_t wakes = 0;
  std::uint32_t at_epoch = 0;
  char call[kUnansweredCallBytes] = {};
};

void encodeUnanswered(const uplink::Unanswered& what, bool woke_from_sleep, std::uint32_t wakes,
                      std::uint32_t at_epoch, std::uint8_t out[kUnansweredPayloadBytes]);
// False unless the entry is one of these.
bool decodeUnanswered(const update::Entry& entry, UnansweredPayload* out);

// The entry in words, for `journal`: two sentences in `first` and `second`, no newline, each well
// inside a console line.
// The same of the boot that is running, for `lte`: which call and when, one clause, no newline.
// Returns what it wrote. What was done about it is `line_pulsed`, which the console says on a
// line of its own.
std::size_t describeNow(const uplink::Unanswered& what, char* out, std::size_t cap);

void describeUnanswered(const UnansweredPayload& p, char* first, std::size_t first_cap,
                        char* second, std::size_t second_cap);

}  // namespace cycle
}  // namespace core
