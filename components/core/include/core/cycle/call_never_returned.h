// What the boot after says of a wake that was ended in a modem call (task p24-02).
//
// A call into the modem's library that does not return is ended from outside the task it blocks
// (core/cycle/wake_watch.h), by a restart, with nothing written but one byte of retained memory:
// which call. **This boot's main task** is the one that can write flash, so it is the one that
// puts it in the journal - at step 1, beside the line about where that wake was
// (core/cycle/wake_progress.h) - and the one that counts it against the uplink.
//
// kind::kCallNeverReturned, 40 bytes:
//
//    0  number    u8   the call's number in core/uplink/call_in_hand.h's table
//    1  flags     u8   bit 0: the wake before that one was ended the same way, so the modem is
//                      not started in this boot
//    2  ceiling_s u16  how long that call was allowed to be out: it was ended in the second after
//    4  wakes     u32  this boot's wake number, as `wake` counts them: the wake that was ended is
//                      the one before it
//    8  at_epoch  u32  the time of day when the entry was written, 0 when the unit had none
//   12  spare     u32  0
//   16  call[24]       the library's function and a 0, as this firmware named that number when
//                      it wrote the entry - so the line still reads after a table has grown
//
// The seconds are the ceiling and not a measurement: the second task asks once a second, so the
// call had been out for its ceiling and less than a second more, and one byte is what crosses the
// restart.
#pragma once

#include <cstddef>
#include <cstdint>

#include "core/update/journal.h"

namespace core {
namespace cycle {

constexpr std::size_t kNeverReturnedCallBytes = 24;
constexpr std::size_t kNeverReturnedPayloadBytes = 16 + kNeverReturnedCallBytes;
static_assert(kNeverReturnedPayloadBytes <= update::kPayloadMax,
              "the payload has to fit a journal entry");

constexpr std::uint8_t kNeverReturnedAgain = 0x01;

struct NeverReturnedPayload {
  std::uint8_t number = 0;
  bool again = false;  // the second in a row: the modem is left down in this boot
  std::uint16_t ceiling_s = 0;
  std::uint32_t wakes = 0;
  std::uint32_t at_epoch = 0;
  char call[kNeverReturnedCallBytes] = {};
};

void encodeNeverReturned(std::uint8_t number, bool again, std::uint32_t wakes,
                         std::uint32_t at_epoch, std::uint8_t out[kNeverReturnedPayloadBytes]);
// False unless the entry is one of these.
bool decodeNeverReturned(const update::Entry& entry, NeverReturnedPayload* out);

// **The one clause every place says it with**: "`setOpState` did not return in 45 s". For
// `wake`, `reboots` and the journal alike, from the number a boot record carries. Returns what
// it wrote.
std::size_t describeNeverReturned(std::uint8_t number, char* out, std::size_t cap);

// The entry in words, for `journal`: two sentences, no newline, each inside a console line.
void describeNeverReturned(const NeverReturnedPayload& p, char* first, std::size_t first_cap,
                           char* second, std::size_t second_cap);

}  // namespace cycle
}  // namespace core
