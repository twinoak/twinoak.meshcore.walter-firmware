// The chip's own watchdog, as core/ sees it (task p24-04): a timer in the chip that resets it
// when it runs out, and that needs nothing of this firmware to be alive in order to do so - no
// task, no scheduler, no interrupt. **Nothing feeds it.** It is told how long from now, and told
// again only when that figure changes; the rule for both is `core::cycle::WakeGuard`'s
// (core/cycle/wake_guard.h, core/cycle/chip_watchdog.h), and the platform's part is the register
// calls and nothing else (components/platform/chip_watchdog.cpp).
//
// The host's fake records what it was told and when (host_test/fakes/fake_chip_watchdog.h),
// which is how a test holds the rule.
#pragma once

#include <cstdint>

namespace interfaces {

// What the boot found when it tried the watchdog once (task p24-04), for the boot's own line and,
// since task p25-04, for `reboots` and the report. `tried` is false until it has been.
struct ChipWatchdogFound {
  bool tried = false;
  bool there = false;             // armed, it read back as armed and for what it was armed for
  bool fits = false;              // the longest bound and the margin are inside its range
  std::uint32_t nominal_hz = 0;   // the slow clock, as ESP-IDF names the source in use
  std::uint32_t measured_hz = 0;  // ... as the boot's calibration measured it; 0 for none
  std::uint32_t used_hz = 0;      // ... as the time-out is counted (core::cycle::slowClockHzToUse)
  std::uint32_t longest_s = 0;    // what it was armed with: the longest bound and the margin
};

class ChipWatchdog {
 public:
  virtual ~ChipWatchdog() = default;

  // The chip is reset `timeout_ms` from now unless this is called again or `off()` is. Whatever
  // it was told before is replaced, and the count begins again at zero.
  virtual void armFor(std::uint32_t timeout_ms) = 0;

  // Nothing of it ends anything until it is armed again.
  virtual void off() = 0;

  // What this boot found when it tried it. Read, never asked of the chip again.
  virtual const ChipWatchdogFound& found() const = 0;
};

}  // namespace interfaces
