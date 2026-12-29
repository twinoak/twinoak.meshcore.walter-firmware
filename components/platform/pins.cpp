#include "platform/pins.h"

#include "driver/gpio.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"

namespace platform {

using interfaces::PinMode;

// gpio_config() (components/esp_driver_gpio/src/gpio.c, v5.5.5) sets the direction, both pulls,
// disables the interrupt, and selects the pad's GPIO function in the IO MUX - so a pin a
// peripheral once owned comes back to us. The output modes are the "input + output" variants
// so that gpio_get_level() reads the pad, which is what `pins` prints and what lets us see the
// line nRESET actually sits at while we pull it low.
bool EspPins::setMode(std::uint8_t gpio, PinMode mode) {
  gpio_config_t config = {};
  config.pin_bit_mask = 1ULL << gpio;
  config.intr_type = GPIO_INTR_DISABLE;
  config.pull_down_en = GPIO_PULLDOWN_DISABLE;
  config.pull_up_en = GPIO_PULLUP_DISABLE;
  switch (mode) {
    case PinMode::kInput: config.mode = GPIO_MODE_INPUT; break;
    case PinMode::kInputPullUp:
      config.mode = GPIO_MODE_INPUT;
      config.pull_up_en = GPIO_PULLUP_ENABLE;
      break;
    case PinMode::kOutput: config.mode = GPIO_MODE_INPUT_OUTPUT; break;
    case PinMode::kOpenDrain: config.mode = GPIO_MODE_INPUT_OUTPUT_OD; break;
  }
  return gpio_config(&config) == ESP_OK;
}

bool EspPins::write(std::uint8_t gpio, bool high) {
  return gpio_set_level(static_cast<gpio_num_t>(gpio), high ? 1 : 0) == ESP_OK;
}

bool EspPins::read(std::uint8_t gpio) { return gpio_get_level(static_cast<gpio_num_t>(gpio)) != 0; }

// gpio_hold_en() freezes the pad (driver/gpio.h: "the GPIO's output level and direction are
// latched"); gpio_deep_sleep_hold_en() keeps those holds through deep sleep ("if you want to hold
// the state of a digital GPIO during Deep-sleep, please call gpio_deep_sleep_hold_en"). Off: the
// reverse, in the reverse order. The caller has configured the pads to the wanted state before
// either (interfaces/pins.h).
bool EspPins::holdThroughSleep(const std::uint8_t* gpios, std::size_t count, bool on) {
  bool ok = true;
  if (on) {
    for (std::size_t i = 0; i < count; ++i) {
      ok = gpio_hold_en(static_cast<gpio_num_t>(gpios[i])) == ESP_OK && ok;
    }
    gpio_deep_sleep_hold_en();
  } else {
    gpio_deep_sleep_hold_dis();
    for (std::size_t i = 0; i < count; ++i) {
      ok = gpio_hold_dis(static_cast<gpio_num_t>(gpios[i])) == ESP_OK && ok;
    }
  }
  return ok;
}

// -- the modem's reset line (task p24-01) --------------------------------------------------------

// The library and this file must mean the same pad: a build that moved it in Kconfig would
// otherwise have this firmware pulse a pad the modem is not on.
#ifdef CONFIG_WALTER_MODEM_PIN_RESET
static_assert(CONFIG_WALTER_MODEM_PIN_RESET == kModemResetGpio,
              "the modem's reset pad here is not the one the modem library was configured with");
#endif

// The pulse `WalterModem::reset()` gives, read at walter-modem 1.5.0 (WalterModem.cpp):
//
//     gpio_hold_dis(pin); gpio_set_level(pin, 0); vTaskDelay(10 ms);
//     gpio_set_level(pin, 1); gpio_hold_en(pin);
//
// and, because this may run in a boot in which the library was never started, what its `begin()`
// does to the pad before the first of those (`gpio_set_direction(pin, GPIO_MODE_OUTPUT)` and
// `gpio_set_pull_mode(pin, GPIO_FLOATING)`). The level is written before the direction, so the
// pad never drives a level nobody asked for. This is the one push-pull output outside setMode()'s
// switch, and it is the library's own way of driving this pad, not a second way to drive one of
// the radio's.
//
// What is **not** here is everything the library does after its pulse: the second it waits, the
// `+SYSSTART` it then waits a whole command time-out for, and the state it clears. This pulse is
// for the moment nothing may be waited for (core/uplink/modem_calls.h).
//
// The hold: `gpio_hold_en` latches the pad high, and it stays latched through a deep sleep because
// the chip-wide `gpio_deep_sleep_hold_en()` is on whenever this firmware sleeps
// (holdThroughSleep() above, called for the radio's pads at step 5 of every sleep) - the same
// switch the library's `begin()` turns on for this very pad. So the modem is not held in reset,
// and is not reset a second time, by the sleep that follows.
bool EspModemResetLine::pulse() {
  const gpio_num_t pin = static_cast<gpio_num_t>(kModemResetGpio);
  bool ok = gpio_hold_dis(pin) == ESP_OK;
  ok = gpio_set_level(pin, 0) == ESP_OK && ok;
  ok = gpio_set_direction(pin, GPIO_MODE_OUTPUT) == ESP_OK && ok;
  ok = gpio_set_pull_mode(pin, GPIO_FLOATING) == ESP_OK && ok;
  vTaskDelay(pdMS_TO_TICKS(kModemResetLowMs));
  ok = gpio_set_level(pin, 1) == ESP_OK && ok;
  ok = gpio_hold_en(pin) == ESP_OK && ok;
  return ok;
}

}  // namespace platform
