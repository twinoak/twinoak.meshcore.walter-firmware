# 04 — The chip's own watchdog under the bound

**Depends on:** 02.
**Spec:** this pile's `README.md`; `components/core/include/core/cycle/wake_guard.h` (the bound, `kRaisedBoundMax`, what holds it off) and task 02's second asker; `components/platform/sleeper.cpp` (~L87–138), `boot.cpp`, `own_update.cpp` (~L127); `components/core/include/core/health/health.h` (the reset reasons ~L20–33 and ~L60–63) and `core/cycle/wake_reason.cpp` (~L133–165); `sdkconfig.defaults` (~L124–141); `tools/idf-image.txt` and, in that image, **read there and not from memory**: the RTC watchdog's own header (`rtc_wdt.h` or `hal/wdt_hal.h`, whichever this version has for the ESP32-S3), `docs/en/api-reference/system/wdts.rst`, the bootloader's use of it (`CONFIG_BOOTLOADER_WDT_*`), what start-up leaves it as, what the panic handler does with it, and `sleep_modes.c` for what happens to it across a deep sleep; `docs/cycle.md` (*The budget*, ~L406); the QEMU boot in `tools/verify.sh`.
**Size:** one session.
**Model:** claude-fable-5-2

## Goal

Tasks 01 and 02 end a wake that the firmware can still see is stuck. This one is for the
day it cannot: the second task dead with the first, the scheduler stopped, a restart that
does not restart. The chip has a watchdog that needs nothing of FreeRTOS to run. It is
armed with each wake's bound and a margin, so that it only ever speaks after everything
else had its turn and said nothing.

## Deliverables

1. **Read first, and written down** in the report and beside the code that arms it:
   which of the chip's watchdogs runs with no task and no FreeRTOS interrupt alive; its
   longest time-out at this build's slow clock; what the bootloader and start-up leave
   it as; what a panic and a core dump do with it; what it does across a deep sleep.
2. **Armed with the wake.** Where the bound is armed: the bound and a margin of a
   minute, so that `tick()` and task 02's asker always come first. Set again wherever
   the bound itself changes (`allow()`, `raiseFor()`, `putBack()`), and **nowhere on a
   timer**: nothing feeds it.
3. **It fits.** The longest bound there is (`kRaisedBoundMax`, seventy minutes) and the
   margin are inside the watchdog's range, held by a static assertion where the figures
   allow one and by a check at boot that says so in the log where they do not.
4. **Held off where the bound is**, and only there: a USB host with its grace, and
   `stay`; in force again when they end. The report says what is left when everything is
   dead with a cable in.
5. **It never ends a sleep.** Whatever deliverable 1 found is needed for that, done as
   the last thing before the call that sleeps; armed again by the boot that follows a
   wake from sleep.
6. **A restart that was asked for is not taken for it** (`reboot`, the Walter's own
   update switching or rolling back, the bound's own restart). A reset by this watchdog
   reads as `Wake::kWatchdog` with words of its own (*the chip's watchdog: nothing of
   this firmware answered*), is journalled by the boot after and counted in
   `wakesMidway`.
7. **A seam**, so that the host tests watch what it is set to and when: the rule is
   logic in `core/`, the platform's part is the register calls and nothing else.
8. **The QEMU boot passes.** Where the emulator has no such watchdog, arming it says so
   and the boot goes on; the report says what QEMU did.
9. **`docs/cycle.md`** gets the three layers in one table: who asks, what it can see,
   when it speaks, what the boot after reads.

## Acceptance criteria

- [ ] Through the seam: armed at the bound and a minute; raised and put back with the bound; off under a USB host and under `stay` and on again after; off before the sleep (the tests' names).
- [ ] At no second of any sequence `test_wake_guard` runs is the watchdog's time-out sooner than the bound and the margin (the test's name).
- [ ] Seventy minutes and the margin fit (the assertion, or the boot's line and the test of it).
- [ ] A boot whose reset reason is this watchdog's is `Wake::kWatchdog`, journalled with its own words, `wakesMidway` one more; a `reboot` is not (the tests' names).
- [ ] The month of wakes is what it was.
- [ ] `tools\verify.ps1` green (rails, host tests, the QEMU boot). CI green.

## What only a board can show

Task 05's `stall all`. And a unit that sleeps its hour for a day wakes every time by its
timer: no watchdog boot in its journal.

## Out of scope

The task watchdog and the interrupt watchdog, which stay as they are. Feeding from a
timer or an idle hook. The bound's own figures.
