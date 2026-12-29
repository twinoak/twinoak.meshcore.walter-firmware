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

class ChipWatchdog {
 public:
  virtual ~ChipWatchdog() = default;

  // The chip is reset `timeout_ms` from now unless this is called again or `off()` is. Whatever
  // it was told before is replaced, and the count begins again at zero.
  virtual void armFor(std::uint32_t timeout_ms) = 0;

  // Nothing of it ends anything until it is armed again.
  virtual void off() = 0;
};

}  // namespace interfaces
