// The modem's reset line, as core/ sees it (task p24-01): one pulse, which needs no answer.
//
// Everything else this firmware does to the modem is a command its library sends and waits for,
// and on 27 December 2026 the unit in service waited for one for forty-six hours
// (core/uplink/modem_calls.h has the reading). The line is the one thing that puts the modem down
// with nobody listening: the module's own reset input, a pad of the ESP32-S3 inside the module
// and none of the seven pins this firmware shares with the radio (docs/ARCHITECTURE.md §2).
//
// Behind it is components/platform/modem_reset.cpp - the pulse the library's own `reset()` gives,
// read there - or, in the host tests, a fake that counts (host_test/fakes/fake_modem_reset.h).
// When it is pulsed is core/uplink/modem_calls.h's decision and nobody else's.
#pragma once

namespace interfaces {

class ModemResetLine {
 public:
  virtual ~ModemResetLine() = default;

  // The line low for the modem's reset time and high again, held there through a deep sleep.
  // Returns when the pulse is over, having waited for nothing the modem says. False when the
  // driver refused a step of it: the pulse may not have happened.
  virtual bool pulse() = 0;
};

}  // namespace interfaces
