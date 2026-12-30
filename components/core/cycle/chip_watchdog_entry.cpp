#include "core/cycle/chip_watchdog_entry.h"

#include <cstdio>

namespace core {
namespace cycle {

namespace {

void put32(std::uint8_t* at, std::uint32_t value) {
  at[0] = static_cast<std::uint8_t>(value);
  at[1] = static_cast<std::uint8_t>(value >> 8);
  at[2] = static_cast<std::uint8_t>(value >> 16);
  at[3] = static_cast<std::uint8_t>(value >> 24);
}

std::uint32_t get32(const std::uint8_t* at) {
  return static_cast<std::uint32_t>(at[0]) | (static_cast<std::uint32_t>(at[1]) << 8) |
         (static_cast<std::uint32_t>(at[2]) << 16) | (static_cast<std::uint32_t>(at[3]) << 24);
}

}  // namespace

void encodeChipWatchdog(std::uint8_t step, std::uint32_t wakes, std::uint32_t at_epoch,
                        std::uint8_t out[kChipWatchdogPayloadBytes]) {
  for (std::size_t i = 0; i < kChipWatchdogPayloadBytes; ++i) out[i] = 0;
  out[0] = step;
  put32(out + 4, wakes);
  put32(out + 8, at_epoch);
}

bool decodeChipWatchdog(const update::Entry& entry, ChipWatchdogPayload* out) {
  if (out == nullptr || entry.kind != update::kind::kChipWatchdog) return false;
  if (entry.size != kChipWatchdogPayloadBytes) return false;
  *out = ChipWatchdogPayload{};
  out->step = entry.payload[0];
  out->wakes = get32(entry.payload + 4);
  out->at_epoch = get32(entry.payload + 8);
  return true;
}

void describeChipWatchdog(const ChipWatchdogPayload& p, char* first, std::size_t first_cap,
                          char* second, std::size_t second_cap) {
  if (first != nullptr && first_cap != 0) {
    std::snprintf(first, first_cap, "the wake before wake %lu was ended by the chip's watchdog",
                  static_cast<unsigned long>(p.wakes));
  }
  if (second != nullptr && second_cap != 0) {
    if (p.step != 0) {
      std::snprintf(second, second_cap,
                    "nothing of this firmware answered: no task ended it at its bound; in step %u",
                    static_cast<unsigned>(p.step));
    } else {
      std::snprintf(second, second_cap,
                    "nothing of this firmware answered: no task ended it at its bound");
    }
  }
}

void describeChipFound(const interfaces::ChipWatchdogFound& found, char* out, std::size_t cap) {
  if (out == nullptr || cap == 0) return;
  if (!found.tried) {
    std::snprintf(out, cap, "the chip's watchdog: not tried in this boot");
  } else if (found.there && found.fits) {
    std::snprintf(out, cap,
                  "the chip's watchdog: there; %lu s (the longest bound and a minute) fits it at "
                  "%lu Hz (slow clock measured %lu Hz, nominal %lu)",
                  static_cast<unsigned long>(found.longest_s),
                  static_cast<unsigned long>(found.used_hz),
                  static_cast<unsigned long>(found.measured_hz),
                  static_cast<unsigned long>(found.nominal_hz));
  } else if (found.there) {
    std::snprintf(out, cap,
                  "WARNING: the chip's watchdog cannot count %lu s at %lu Hz: it is armed for the "
                  "longest it can and speaks early in a wake raised that far",
                  static_cast<unsigned long>(found.longest_s),
                  static_cast<unsigned long>(found.used_hz));
  } else {
    std::snprintf(out, cap,
                  "the chip's watchdog: not there (armed, it did not read back as armed): an "
                  "emulator. Only this firmware's own two askers end a wake here");
  }
}

}  // namespace cycle
}  // namespace core
