#include "platform/chip_watchdog.h"

// ESP-IDF's own low-level headers are C written for C's warnings: `hal/mwdt_ll.h` (which
// `hal/wdt_hal.h` includes) has a function that names two parameters and uses neither, and this
// component is built with that as an error. The warning is put aside for their lines only.
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-parameter"
#include "esp_private/esp_clk.h"
#include "hal/efuse_ll.h"
#include "hal/wdt_hal.h"
#include "sdkconfig.h"
#include "soc/clk_tree_defs.h"
#include "soc/rtc.h"
#include "soc/rtc_cntl_struct.h"
#pragma GCC diagnostic pop

#include "core/cycle/chip_watchdog.h"
#include "core/cycle/wake_guard.h"

namespace platform {

namespace {

// **Start-up leaves this watchdog off** (`init_disable_rtc_wdt`, components/esp_system/
// startup_funcs.c at ESP-IDF v5.5.5) because this build does not set the option below. With it
// set, the bootloader's nine seconds would still be running in `app_main`, and a boot that found
// a USB host - where this firmware holds the watchdog off by not touching it - would be reset by
// it. So a build that sets it stops here.
#ifdef CONFIG_BOOTLOADER_WDT_DISABLE_IN_USER_CODE
#error "start-up must switch the RTC watchdog off before app_main: core/cycle/chip_watchdog.h"
#endif

// The figure core/ holds its static assertion with is the fastest nominal slow clock this chip
// has (components/soc/esp32s3/include/soc/clk_tree_defs.h, v5.5.5): the RC oscillator, the
// crystal and the fast RC oscillator divided by 256.
static_assert(SOC_CLK_RC_SLOW_FREQ_APPROX == core::cycle::kSlowClockNominalHz,
              "the slow clock's nominal frequency changed");
static_assert(SOC_CLK_XTAL32K_FREQ_APPROX <= core::cycle::kSlowClockNominalHz,
              "a slow clock faster than the one the range was checked with");
static_assert(SOC_CLK_RC_FAST_D256_FREQ_APPROX <= core::cycle::kSlowClockNominalHz,
              "a slow clock faster than the one the range was checked with");

std::uint32_t nominalHz() {
  // The nominal frequency of the source in use, which is what ESP-IDF itself counts this
  // watchdog's time-outs with (`rtc_clk_slow_freq_get_hz`, components/esp_hw_support/port/
  // esp32s3/rtc_clk.c). 0 for a source it does not know: the RC oscillator's figure then.
  const std::uint32_t hz = rtc_clk_slow_freq_get_hz();
  return hz != 0 ? hz : core::cycle::kSlowClockNominalHz;
}

std::uint32_t measuredHz() {
  // The slow clock's period as start-up measured it against the crystal, in microseconds as
  // Q13.19 (`esp_clk_slowclk_cal_get`, components/esp_hw_support/include/esp_private/esp_clk.h:
  // "the calibration value obtained using rtc_clk_cal, at startup time").
  return core::cycle::slowClockHz(esp_clk_slowclk_cal_get());
}

// What ESP-IDF's call is handed for stage 0, for `ms`.
//
// "The value of of RWDT stage 0 timeout register is special, in that an implicit multiplier is
// applied to that value to produce and effective timeout tick value. The multiplier is dependent
// on an EFuse value" - twice where the fuse is 0, then 4, 8 and 16 times - and
// `rwdt_ll_config_stage` writes `timeout_ticks >> 1`, which is right for a fuse of 0 and for no
// other (components/hal/esp32s3/include/hal/rwdt_ll.h, v5.5.5). So the ticks are shifted down by
// the fuse here, rounded up, and a chip whose fuse is not 0 waits as long as one whose fuse is.
std::uint32_t stage0Ticks(std::uint32_t ms, std::uint32_t hz, std::uint32_t fuse) {
  std::uint64_t ticks = core::cycle::chipTicks(ms, hz);
  if (ticks > core::cycle::kChipTicksMax) ticks = core::cycle::kChipTicksMax;
  const std::uint64_t unit = 1ull << fuse;
  std::uint64_t handed = (ticks + unit - 1) >> fuse;
  if (handed > core::cycle::kChipTicksMax) handed = core::cycle::kChipTicksMax;
  return static_cast<std::uint32_t>(handed);
}

std::uint32_t usedHz() { return core::cycle::slowClockHzToUse(measuredHz(), nominalHz()); }

// Arms it, and answers what stage 0 was handed.
std::uint32_t arm(std::uint32_t timeout_ms) {
  const std::uint32_t hz = usedHz();
  const std::uint32_t stage0 = stage0Ticks(timeout_ms, hz, efuse_ll_get_wdt_delay_sel());
  const std::uint64_t stage1 = core::cycle::chipTicks(core::cycle::kChipSecondStageMs, hz);
  wdt_hal_context_t ctx = RWDT_HAL_CONTEXT_DEFAULT();
  // `wdt_hal_init` unlocks it, switches it and all four stages off, sets *pause in sleep*, both
  // CPUs' reset and the reset signals' lengths, and locks it again (components/hal/
  // wdt_hal_iram.c). So whatever it was armed for is gone before the new figure is written, and
  // `wdt_hal_enable` feeds before it enables: the count begins at zero.
  wdt_hal_init(&ctx, WDT_RWDT, 0, false);
  wdt_hal_write_protect_disable(&ctx);
  // Two stages, as `esp_restart_noos` arms them (components/esp_system/port/soc/esp32s3/
  // system_internal.c): the system, and a second later the system and the RTC.
  wdt_hal_config_stage(&ctx, WDT_STAGE0, stage0, WDT_STAGE_ACTION_RESET_SYSTEM);
  wdt_hal_config_stage(&ctx, WDT_STAGE1, static_cast<std::uint32_t>(stage1),
                       WDT_STAGE_ACTION_RESET_RTC);
  wdt_hal_enable(&ctx);
  wdt_hal_write_protect_enable(&ctx);
  return stage0;
}

}  // namespace

void EspChipWatchdog::armFor(std::uint32_t timeout_ms) { (void)arm(timeout_ms); }

void EspChipWatchdog::off() {
  wdt_hal_context_t ctx = RWDT_HAL_CONTEXT_DEFAULT();
  wdt_hal_write_protect_disable(&ctx);
  wdt_hal_disable(&ctx);
  wdt_hal_write_protect_enable(&ctx);
}

void EspChipWatchdog::probe() {
  interfaces::ChipWatchdogFound& p = found_;
  p = interfaces::ChipWatchdogFound{};
  p.tried = true;
  p.nominal_hz = nominalHz();
  p.measured_hz = measuredHz();
  p.used_hz = usedHz();
  p.longest_s = core::cycle::kChipLongestMs / 1000u;
  p.fits = core::cycle::chipFits(core::cycle::kChipLongestMs, p.used_hz);
  const std::uint32_t handed = arm(core::cycle::kChipLongestMs);
  wdt_hal_context_t ctx = RWDT_HAL_CONTEXT_DEFAULT();
  // Read back: the enable bit, and stage 0's register, which holds half of what was handed
  // (`rwdt_ll_config_stage`). An emulator that models neither answers zeros.
  p.there = wdt_hal_is_enabled(&ctx) && RTCCNTL.wdt_config1 == (handed >> 1);
  off();
}

}  // namespace platform
