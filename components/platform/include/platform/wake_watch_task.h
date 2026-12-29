// The second task (task p24-02): the one that asks, once a second, whether the wake has to be
// ended from outside the task it runs in. What it asks is core/cycle/wake_watch.h; this is the
// task, its stack and its way of restarting the board, and nothing else.
#pragma once

#include <cstdint>

#include "core/cycle/wake_watch.h"
#include "interfaces/restart.h"

namespace platform {

// The task's stack, in bytes: static storage, so it is in no heap figure. What the asking needs
// is small - a few words read, the port asked, a CRC over one retained slot - and the deepest
// thing it ever calls is `esp_restart()`. `heap` prints how much of it has never been used.
constexpr std::uint32_t kWakeWatchStackBytes = 3072;

// How often it asks.
constexpr std::uint32_t kWakeWatchPeriodMs = 1000;

// The restart this task asks for: `esp_restart()` and nothing before it. The main task's
// (platform/boot.h, `EspRestart`) flushes the console and waits a tenth of a second first, and
// both are wrong here - a blocked main task may hold the console's lock, and in a tenth of a
// second a main task that is half-way through writing a retained record could finish it over
// the one this task has just written.
class EspRestartAtOnce final : public interfaces::Restart {
 public:
  void restart() override;
};

// Start it. Once, from app_main, before the wake is armed and before the first call into the
// modem's library. False: FreeRTOS would not create it, which with static storage it has no
// reason to.
bool startWakeWatch(core::cycle::WakeWatch& watch);

// The least of the stack that has ever been unused, in bytes; 0 before the task was started.
std::uint32_t wakeWatchStackUnused();

}  // namespace platform
