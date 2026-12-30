// What the boot after says of a wake the chip's own watchdog ended (task p24-04,
// core/cycle/chip_watchdog.h).
//
// That wake wrote nothing: neither its own task nor the second one was there to. The chip reset
// it a minute after its bound, and what crosses is the chip's reset reason and no word from
// anybody - which is exactly how it is told from a restart that was asked for
// (core/health/health.h, `byChipWatchdog`). **This boot's main task** puts it in the journal, at
// step 1, beside the line about where that wake was (core/cycle/wake_progress.h) when the record
// has one.
//
// kind::kChipWatchdog, 16 bytes:
//
//    0  step      u8   the step that wake's record says it was in, 1 to 10; 0 where the record
//                      names none (no record, or a wake that had not reached step 1)
//    1  spare     u8   0
//    2  spare     u16  0
//    4  wakes     u32  this boot's wake number, as `wake` counts them: the wake that was ended is
//                      the one before it
//    8  at_epoch  u32  the time of day when the entry was written, 0 when the unit had none
//   12  spare     u32  0
#pragma once

#include <cstddef>
#include <cstdint>

#include "core/update/journal.h"
#include "interfaces/chip_watchdog.h"

namespace core {
namespace cycle {

constexpr std::size_t kChipWatchdogPayloadBytes = 16;
static_assert(kChipWatchdogPayloadBytes <= update::kPayloadMax,
              "the payload has to fit a journal entry");

struct ChipWatchdogPayload {
  std::uint8_t step = 0;
  std::uint32_t wakes = 0;
  std::uint32_t at_epoch = 0;
};

void encodeChipWatchdog(std::uint8_t step, std::uint32_t wakes, std::uint32_t at_epoch,
                        std::uint8_t out[kChipWatchdogPayloadBytes]);
// False unless the entry is one of these.
bool decodeChipWatchdog(const update::Entry& entry, ChipWatchdogPayload* out);

// The entry in words, for `journal`: two sentences, no newline, each inside a console line.
void describeChipWatchdog(const ChipWatchdogPayload& p, char* first, std::size_t first_cap,
                          char* second, std::size_t second_cap);

// What the boot found when it tried the chip's watchdog, in one line and no newline: what it was
// armed with, and the clock it is counted by. **One sentence, two readers** (task p25-04): the
// boot prints it (main/main.cpp), and `reboots` again, so that a report of the `restarts` section
// carries it off a unit nobody has a cable to. kChipFoundLineMax holds the longest with its NUL,
// inside the 200 bytes a console line is printed into.
constexpr std::size_t kChipFoundLineMax = 192;
void describeChipFound(const interfaces::ChipWatchdogFound& found, char* out, std::size_t cap);

}  // namespace cycle
}  // namespace core
