// The chip's own watchdog, for the host (task p24-04, interfaces/chip_watchdog.h): it records
// what it was told and when, and it knows when it would have reset the chip.
//
// The rule it holds is `core::cycle::WakeGuard`'s: armed at the bound and a minute, told again
// only when the bound changes, off under a USB host, under `stay` and across the call that
// sleeps. A test reads `on`, `deadline_ms` and the log; a bench calls `passed()` as its clock
// moves, and by default **a watchdog that runs out fails the test that was running** - no wake
// of any test in this suite is meant to be ended by it, the month of wakes included. The one
// test that is about a wake nothing else ends turns `resets` on and catches `Reset`, which
// leaves the objects as a reset leaves them (as `FakeRestart::Restarted` does for a restart).
#pragma once

#include <doctest.h>

#include <cstdint>
#include <vector>

#include "interfaces/chip_watchdog.h"
#include "interfaces/clock.h"

namespace fakes {

class FakeChipWatchdog final : public interfaces::ChipWatchdog {
 public:
  // The clock is the world's, which does not start again at a boot: the chip's does not either.
  explicit FakeChipWatchdog(interfaces::Clock& clock) : clock_(clock) {}

  struct Told {
    std::uint64_t at_ms = 0;
    bool on = false;
    std::uint32_t timeout_ms = 0;  // 0 for `off()`
  };
  struct Reset {};

  bool on = false;
  std::uint64_t armed_at_ms = 0;
  std::uint32_t timeout_ms = 0;
  std::uint64_t deadline_ms = 0;
  int arms = 0;
  int offs = 0;
  int fired = 0;
  // The watchdog really resets the chip: `passed()` throws `Reset` at the deadline.
  bool resets = false;
  std::vector<Told> log;

  void armFor(std::uint32_t ms) override {
    on = true;
    armed_at_ms = clock_.nowMs();
    timeout_ms = ms;
    deadline_ms = armed_at_ms + ms;
    ++arms;
    log.push_back(Told{armed_at_ms, true, ms});
  }

  void off() override {
    on = false;
    ++offs;
    log.push_back(Told{clock_.nowMs(), false, 0});
  }

  // What the boot found when it tried it: nothing until a test says so, as a bench has no probe.
  interfaces::ChipWatchdogFound boot_found;
  const interfaces::ChipWatchdogFound& found() const override { return boot_found; }

  // What a boot finds: off, whatever it was (the bootloader re-initialises it and start-up
  // switches it off before `app_main`, core/cycle/chip_watchdog.h).
  void booted() { on = false; }

  // How long until it resets the chip, from now; 0 when it is off or has run out.
  std::uint64_t leftMs() const {
    const std::uint64_t now = clock_.nowMs();
    return on && deadline_ms > now ? deadline_ms - now : 0;
  }
  bool ranOut() const { return on && clock_.nowMs() >= deadline_ms; }

  // As the world's clock moves. Nothing when it is off or has time left.
  void passed() {
    if (!ranOut()) return;
    on = false;
    ++fired;
    if (resets) throw Reset{};
    FAIL_CHECK("the chip's watchdog ran out in a wake nothing was meant to end: armed for "
               << timeout_ms << " ms at " << armed_at_ms << " ms of the world's clock");
  }

 private:
  interfaces::Clock& clock_;
};

}  // namespace fakes
