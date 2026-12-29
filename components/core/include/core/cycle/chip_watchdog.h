// The chip's own watchdog under the bound (task p24-04): the figures, and the arithmetic that
// turns milliseconds into what the chip counts.
//
// Three things end a wake that does not end itself, and each speaks only after the one before it
// had its turn and said nothing (docs/cycle.md, *Three layers*):
//
//   `WakeGuard::tick()`   the main task, as its loop turns          at the bound
//   `WakeWatch::ask()`    a second task, once a second              at the bound
//   this                  the chip, with nothing of FreeRTOS alive  at the bound and a minute
//
// On 27 December 2026 the first was the only one there was, and the task that asks it was the one
// that had stopped (core/cycle/wake_watch.h). Task p24-02 added the second. This is for the day
// the second is dead with the first: the scheduler stopped, interrupts left masked, a restart
// that does not restart.
//
// -- which watchdog, read in ESP-IDF v5.5.5 and not from memory ---------------------------------
//
// The ESP32-S3 has three: two in the timer groups (MWDT0 is the task watchdog's, MWDT1 the
// interrupt watchdog's; both are kept quiet by this firmware's own tasks and interrupts, and a
// task that blocks starves neither) and one in the RTC domain, the **RWDT**, which is the one
// used here.
//
//   * **It runs with no task and no interrupt alive.** "RWDT does not have a prescaler. Its tick
//     rate is equal to the frequency of its source clock (RTC slow clock)"
//     (components/hal/include/hal/wdt_hal.h). The counter and its four stages are in the RTC
//     controller; a stage's action is taken by hardware.
//   * **Its range.** Stage 0's time-out is a 32-bit register and "an implicit multiplier is
//     applied to that value ... dependent on an EFuse value": twice the register where the fuse
//     is 0, up to sixteen times (components/hal/esp32s3/include/hal/rwdt_ll.h,
//     `rwdt_ll_config_stage`). ESP-IDF's own call takes the ticks in a `uint32_t` and halves them
//     into the register, so what is counted on here is 2^32 - 1 ticks and no more: **8 h 46 min**
//     at this build's slow clock, the internal RC oscillator at a nominal 136 kHz
//     (`SOC_CLK_RC_SLOW_FREQ_APPROX`, components/soc/esp32s3/include/soc/clk_tree_defs.h). The
//     longest bound there is and the margin are 71 minutes.
//   * **What the bootloader and start-up leave it as: off.** The bootloader arms it for
//     `CONFIG_BOOTLOADER_WDT_TIME_MS` (9 s) to guard the boot
//     (components/bootloader_support/src/bootloader_init.c), and start-up switches it off again
//     immediately before `app_main` (`init_disable_rtc_wdt`, components/esp_system/startup_funcs.c),
//     because this build leaves `CONFIG_BOOTLOADER_WDT_DISABLE_IN_USER_CODE` unset. That is so
//     after every reset and after every wake from deep sleep alike: the bootloader runs in both.
//   * **A restart takes it over.** `esp_restart_noos()` re-initialises it - which switches off
//     whatever it was armed for - and arms it for one second of *reset the system* and one more
//     of *reset the system and the RTC*, to guard the restart itself
//     (components/esp_system/port/soc/esp32s3/system_internal.c). So a restart that was asked for
//     is a software reset to the chip, and where the software reset did not happen and that one
//     second ended it instead, the record of who asked is still there (core/health/health.h).
//   * **So does a panic.** The panic handler re-initialises it for ten seconds of *reset the
//     system and the RTC* on its way in (components/esp_system/port/panic_handler.c), feeds it
//     before the registers are printed and before the core dump is written
//     (components/esp_system/panic.c, `esp_panic_handler_feed_wdts`), and ends in the same
//     restart. A panic handler that hangs for ten seconds - a core dump that cannot be written -
//     is ended by it, and the boot after reads the same reset as this watchdog's.
//   * **Across a deep sleep.** `esp_deep_sleep_start()` does not touch it
//     (components/esp_hw_support/sleep_modes.c: the only use of it there is light sleep's safety
//     net). `wdt_hal_init()` writes *pause in sleep*, which is also the register's reset value
//     (`RTC_CNTL_WDT_PAUSE_IN_SLP`, default 1), so one left armed would stop counting while the
//     chip slept; and the bootloader of the boot after re-initialises it whatever it was. This
//     firmware relies on neither: it is **switched off as the last thing before the call that
//     sleeps** (core/cycle/sleep.cpp), because *it never ends a sleep* is not a thing to leave to
//     one bit nobody here has seen at work.
//
// -- two stages -----------------------------------------------------------------------------------
//
// As ESP-IDF's own restart arms it: stage 0 *resets the system* - the CPUs and every digital
// peripheral, what `esp_restart()` comes to, with RTC memory and so every retained record as it
// was - and stage 1, a second later, *resets the system and the RTC*, for a chip the first did
// not bring back (a CPU left stalled is stalled by an RTC register, which is why the panic
// handler asks for the second kind). The bootloader of the boot after stage 0 switches the whole
// watchdog off long before stage 1's second has passed.
//
// Logic and figures only: no ESP-IDF include, no heap.
#pragma once

#include <cstdint>

namespace core {
namespace cycle {

// How long after the bound the chip speaks. A minute: `tick()` asks ten times a second and the
// second task once a second, so both have had sixty turns by then; and the main task's own
// restart drains the console for a tenth of a second first (platform/boot.cpp). A wake nothing
// else ended is awake for one minute more than its bound.
constexpr std::uint32_t kChipMarginMs = 60u * 1000;

// Stage 1 after stage 0: ESP-IDF's own figure for the same two stages (`esp_restart_noos`).
constexpr std::uint32_t kChipSecondStageMs = 1000;

// The fastest nominal slow clock this chip has: the internal RC oscillator. The platform holds
// it against ESP-IDF's constant.
constexpr std::uint32_t kSlowClockNominalHz = 136000;

// What ESP-IDF's call takes for a stage's time-out: ticks of the slow clock in 32 bits.
constexpr std::uint64_t kChipTicksMax = 0xFFFFFFFFull;

// Ticks of a slow clock at `hz` for `ms`, rounded up: never sooner than asked.
constexpr std::uint64_t chipTicks(std::uint32_t ms, std::uint32_t hz) {
  return (static_cast<std::uint64_t>(ms) * hz + 999u) / 1000u;
}

constexpr bool chipFits(std::uint32_t ms, std::uint32_t hz) {
  return hz != 0 && chipTicks(ms, hz) <= kChipTicksMax;
}

// The slow clock's frequency out of ESP-IDF's calibration of it: the clock's period in
// microseconds as a Q13.19 fixed-point number, measured against the crystal at every boot
// (`esp_clk_slowclk_cal_get`, components/esp_hw_support/include/esp_private/esp_clk.h). 0 where
// there is none.
constexpr std::uint32_t slowClockHz(std::uint32_t period_q19) {
  return period_q19 == 0
             ? 0u
             : static_cast<std::uint32_t>((1000000ull << 19) / period_q19);
}

// **The frequency the time-out is counted with**: the measured one where it is between the
// nominal one and twice that, and the nominal one otherwise.
//
// ESP-IDF counts its own time-outs with the nominal figure. An RC oscillator is not its nominal
// figure, and a clock that runs fast is a watchdog that speaks early: at seventy minutes a
// minute's margin is 1.4 %. So the measurement is used - but only upwards. A measured clock
// slower than nominal would shorten the count, and a measurement that is wrong in that direction
// (an emulator's, a calibration that failed) would end healthy wakes; the nominal figure there
// makes the watchdog late by what the clock is slow, which costs minutes on a day nothing else
// worked. And a measurement of more than twice nominal is not this oscillator.
constexpr std::uint32_t slowClockHzToUse(std::uint32_t measured_hz, std::uint32_t nominal_hz) {
  return measured_hz >= nominal_hz && measured_hz <= 2u * nominal_hz ? measured_hz : nominal_hz;
}

}  // namespace cycle
}  // namespace core
