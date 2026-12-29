// interfaces::Pins on ESP-IDF's GPIO driver. Thin: a mode is one gpio_config(), a level one
// gpio_set_level(), a hold one gpio_hold_en(). No decision is taken here (core/board/radio_pins).
#pragma once

#include <cstdint>

#include "interfaces/modem_reset.h"
#include "interfaces/pins.h"

namespace platform {

class EspPins final : public interfaces::Pins {
 public:
  bool setMode(std::uint8_t gpio, interfaces::PinMode mode) override;
  bool write(std::uint8_t gpio, bool high) override;
  bool read(std::uint8_t gpio) override;
  bool holdThroughSleep(const std::uint8_t* gpios, std::size_t count, bool on) override;
};

// -- the modem's reset line (task p24-01) --------------------------------------------------------
//
// interfaces::ModemResetLine: the module's own reset input for its modem, pulsed the way the modem
// library's `reset()` pulses it and waiting for nothing. Here, with every other pin, and not in a
// file of its own: rail R1 holds the push-pull output modes to this one file. No decision is taken
// here - when it is pulsed is core/uplink/modem_calls.h.

// The pad. **Inside the module**: LTE_RESET of the Walter's datasheet (its table of internal
// pins), GPIO45 of the ESP32-S3, and the library's own default for it (WalterModem.cpp,
// `CONFIG_INT(WALTER_MODEM_PIN_RESET, 45)`; Kconfig, `WALTER_MODEM_PIN_RESET`). It is none of the
// seven pins this firmware shares with the radio and comes to no pad of the module's edge, so the
// rules of docs/ARCHITECTURE.md §2 - which are about the radio's lines - say nothing of it.
constexpr std::uint8_t kModemResetGpio = 45;

// How long the line is held low: the library's own figure (WalterModem.cpp, `reset()`:
// `vTaskDelay(pdMS_TO_TICKS(10))` between the two levels).
constexpr std::uint32_t kModemResetLowMs = 10;

class EspModemResetLine final : public interfaces::ModemResetLine {
 public:
  bool pulse() override;
};

}  // namespace platform
