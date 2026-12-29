// interfaces::ModemResetLine on the host (task p24-01): a line that counts its pulses, can refuse
// one, and tells whoever is listening - the fake modem, which a pulse resets
// (host_test/sim/fake_modem.h, `resetByLine`).
#pragma once

#include <functional>

#include "interfaces/modem_reset.h"

namespace fakes {

class FakeModemResetLine final : public interfaces::ModemResetLine {
 public:
  // The script: the driver refuses a step of the pulse.
  bool refuse = false;
  // What happened. Cumulative over the lives of a Walter when the object is the world's.
  int pulses = 0;
  // Called at each pulse that was not refused: the modem on the other end of the line.
  std::function<void()> on_pulse;

  bool pulse() override {
    ++pulses;
    if (refuse) return false;
    if (on_pulse) on_pulse();
    return true;
  }
};

}  // namespace fakes
