// The chip's own watchdog on the ESP32-S3 (task p24-04): the RTC watchdog, behind
// interfaces::ChipWatchdog. The rule - what it is armed for, when it is told again, where it is
// off - is core/cycle/wake_guard.h's and is tested on the host; what ESP-IDF's bootloader, its
// start-up, its restart, its panic handler and its deep sleep do with the same watchdog is read
// and written down in core/cycle/chip_watchdog.h. This is the register calls and nothing else.
#pragma once

#include <cstdint>

#include "interfaces/chip_watchdog.h"

namespace platform {

// What the boot found when it tried the watchdog once, for the boot's own line (main/main.cpp).
struct ChipWatchdogProbe {
  bool there = false;             // armed, it read back as armed and for what it was armed for
  bool fits = false;              // the longest bound and the margin are inside its range
  std::uint32_t nominal_hz = 0;   // the slow clock, as ESP-IDF names the source in use
  std::uint32_t measured_hz = 0;  // ... as the boot's calibration measured it; 0 for none
  std::uint32_t used_hz = 0;      // ... as the time-out is counted (core::cycle::slowClockHzToUse)
  std::uint32_t multiplier_fuse = 0;  // EFUSE_WDT_DELAY_SEL: stage 0 counts 2 << this per unit
  std::uint32_t longest_s = 0;    // what it was tried with: the longest bound and the margin
};

class EspChipWatchdog final : public interfaces::ChipWatchdog {
 public:
  // **Once, at boot, before the wake is armed**: arms it for the longest time-out this firmware
  // ever asks for, reads the registers back, and switches it off again. An emulator with no such
  // watchdog answers `there == false` and the boot goes on.
  ChipWatchdogProbe probe();

  void armFor(std::uint32_t timeout_ms) override;
  void off() override;
};

}  // namespace platform
