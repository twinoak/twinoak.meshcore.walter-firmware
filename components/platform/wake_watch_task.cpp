#include "platform/wake_watch_task.h"

#include "esp_system.h"
#include "esp_task.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"

namespace platform {

namespace {

// **Static, both of them**: the stack and the task's control block are storage the linker
// placed, so starting the task allocates nothing, cannot fail for want of a free block, and
// nothing is allocated after it starts (`xTaskCreateStaticPinnedToCore`,
// freertos/FreeRTOS-Kernel/include/freertos/task.h and esp_additions/include/freertos/idf_additions.h,
// ESP-IDF v5.5.5: "the memory for the task's stack and TCB is supplied by the application").
// On Xtensa a StackType_t is a byte (portable/xtensa/include/freertos/portmacro.h), so the depth
// is in bytes.
StackType_t g_stack[kWakeWatchStackBytes];
StaticTask_t g_task;
TaskHandle_t g_handle = nullptr;

// **Above everything of this firmware and of the modem's library, below ESP-IDF's own.** The main
// task is priority 1 (ESP_TASK_MAIN_PRIO) and the library's three are 2, 3 and 4
// (WalterModem.cpp, `begin()`), so a main task or a library task that spins cannot keep this one
// from its second; ESP-IDF's timer task (ESP_TASK_TIMER_PRIO, 22) and its inter-processor calls
// stay above it. Its own work is microseconds once a second.
constexpr UBaseType_t kPriority = ESP_TASK_PRIO_MAX - 6;
static_assert(kPriority > ESP_TASK_MAIN_PRIO + 3, "above the main task and the library's three");
static_assert(kPriority < ESP_TASK_TIMER_PRIO, "below ESP-IDF's timer task");

// **On the main task's core.** While this task runs the main task does not, so what this one
// stores in retained memory and the restart that follows cannot be interleaved with a store the
// main task was in the middle of: that store is either finished or will never be
// (core/health/health.h, `noteRestartFromOutside`). The main task's core is a build setting, and
// one that says *any core* fails the build here rather than making that sentence untrue.
#if CONFIG_ESP_MAIN_TASK_AFFINITY_CPU0
constexpr BaseType_t kCore = 0;
#elif CONFIG_ESP_MAIN_TASK_AFFINITY_CPU1
constexpr BaseType_t kCore = 1;
#else
#error "the second task runs on the main task's core, and the main task has none of its own"
#endif

void run(void* arg) {
  core::cycle::WakeWatch* watch = static_cast<core::cycle::WakeWatch*>(arg);
  TickType_t last = xTaskGetTickCount();
  for (;;) {
    // A fixed period and not a delay after the work, so that a second is a second whatever the
    // asking took.
    vTaskDelayUntil(&last, pdMS_TO_TICKS(kWakeWatchPeriodMs));
    (void)watch->ask();
  }
}

}  // namespace

void EspRestartAtOnce::restart() {
  // No flush, no delay, no line: see the header. `esp_restart()` runs the registered shutdown
  // handlers, stops the scheduler and resets the chip (components/esp_system/esp_system.c and
  // port/soc/esp32s3/system_internal.c, v5.5.5); it takes no lock and writes no flash.
  esp_restart();
}

bool startWakeWatch(core::cycle::WakeWatch& watch) {
  if (g_handle != nullptr) return true;
  g_handle = xTaskCreateStaticPinnedToCore(run, "wake_watch", kWakeWatchStackBytes, &watch,
                                           kPriority, g_stack, &g_task, kCore);
  return g_handle != nullptr;
}

std::uint32_t wakeWatchStackUnused() {
  if (g_handle == nullptr) return 0;
  return static_cast<std::uint32_t>(uxTaskGetStackHighWaterMark(g_handle));
}

}  // namespace platform
