// The chip's own watchdog on the ESP32-S3 (task p24-04): the RTC watchdog, behind
// interfaces::ChipWatchdog. The rule - what it is armed for, when it is told again, where it is
// off - is core/cycle/wake_guard.h's and is tested on the host; what ESP-IDF's bootloader, its
// start-up, its restart, its panic handler and its deep sleep do with the same watchdog is read
// and written down in core/cycle/chip_watchdog.h. This is the register calls and nothing else.
#pragma once

#include <cstdint>

#include "interfaces/chip_watchdog.h"

namespace platform {

class EspChipWatchdog final : public interfaces::ChipWatchdog {
 public:
  // **Once, at boot, before the wake is armed**: arms it for the longest time-out this firmware
  // ever asks for, reads the registers back, and switches it off again. An emulator with no such
  // watchdog answers `there == false` and the boot goes on. What it found is kept (`found()`).
  void probe();

  void armFor(std::uint32_t timeout_ms) override;
  void off() override;
  const interfaces::ChipWatchdogFound& found() const override { return found_; }

 private:
  interfaces::ChipWatchdogFound found_;
};

}  // namespace platform
