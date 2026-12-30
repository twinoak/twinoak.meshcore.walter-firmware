// The duty cycle, in one object (task p3-04): why this wake happened
// (`core/cycle/wake_reason.h`), what the battery allows (`core/power/interval_policy.h`), the
// bound on a wake (`core/cycle/wake_guard.h`) and the one way out of it
// (`core/cycle/sleep.h`). It composes those four and nothing more - it does **not** run a wake:
// what a wake does, in what order, is task p3-05's, and this is the thing that task will drive.
//
// Why it exists at all: the four parts have nine collaborators between them, and a console
// constructor with nine more arguments would be a worse seam than one. `main/` constructs this,
// the console is handed this, and p3-05 will step this.
//
// **In this firmware today nothing sleeps by itself.** `begin()` works out the wake, `readPower()`
// and `decide()` answer, and the console's `sleep now`, `sleep <seconds>`, `wake`, `power` and
// `stay` drive it; the bound on a wake is constructed and left *disarmed*, because a bound that
// reset a Walter which has no way to reach sleep would be a boot loop and not a safety rail
// (tasks/phase-3/reports/04.md, *Decisions*). `arm()` is the one line task p3-05 adds.
#pragma once

#include <cstdint>

#include "core/board/radio_pins.h"
#include "core/cycle/attention_source.h"
#include "core/cycle/modem_put_down.h"
#include "core/cycle/sleep.h"
#include "core/cycle/stall.h"
#include "core/cycle/wake_guard.h"
#include "core/cycle/wake_progress.h"
#include "core/cycle/wake_reason.h"
#include "core/health/health.h"
#include "core/image/store.h"
#include "core/link/client/client.h"
#include "core/power/interval_policy.h"
#include "core/settings/settings.h"
#include "core/supervisor/supervisor.h"
#include "core/update/journal.h"
#include "core/update/radio_update.h"
#include "core/update/self_update.h"
#include "core/uplink/policy.h"
#include "interfaces/clock.h"
#include "interfaces/restart.h"
#include "interfaces/retained.h"
#include "interfaces/sleeper.h"
#include "interfaces/wall_clock.h"

namespace core {
namespace cycle {

class DutyCycle {
 public:
  // The supervisor, the two update machines, the journal and the settings are pointers because a
  // build can be without them (main/main.cpp hands over nothing rather than a machine over flash
  // that is not there). Without a supervisor a wake on the radio's line is spurious by
  // definition - nothing could have decoded the event - and `wake` says so.
  DutyCycle(interfaces::Sleeper& sleeper, board::RadioPins& pins, link::client::Client& radio,
            uplink::UplinkPolicy& uplink, health::Health& health, interfaces::Clock& clock,
            interfaces::WallClock& wall, interfaces::Restart& restart,
            interfaces::Retained& retained, supervisor::Supervisor* supervisor = nullptr,
            update::RadioUpdate* update = nullptr, update::SelfUpdate* self = nullptr,
            update::Journal* journal = nullptr, settings::Settings* settings = nullptr,
            image::Store* store = nullptr);

  // At boot, after `health.begin()` and after the pins are safe: what this wake means. For a
  // wake on the radio's line this listens for up to `kAttentionWindowMs` (§8's whole repeat
  // window), so it is the one call of this class that takes time.
  void begin();
  bool begun() const { return reason_.begun(); }

  const WakeInfo& wake() const { return reason_.info(); }
  WakeReason& reason() { return reason_; }
  const WakeReason& reason() const { return reason_; }
  // Where this wake is, and where the wake before it was when it was ended (task p15-06,
  // core/cycle/wake_progress.h). `begin()` reads the one and starts the other.
  WakeProgress& progress() { return progress_; }
  const WakeProgress& progress() const { return progress_; }
  power::IntervalPolicy& battery() { return battery_; }
  const power::IntervalPolicy& battery() const { return battery_; }
  WakeGuard& guard() { return guard_; }
  const WakeGuard& guard() const { return guard_; }
  Sleep& sleeper() { return sleep_; }
  // The bench's fault on purpose (task p24-05, core/cycle/stall.h): one stall, armed at the
  // console, for the next wake that runs with no USB host. The wake cycle asks it at each step,
  // the door into the modem's library at each call, and the console's `stall` arms it.
  Stall& stall() { return stall_; }
  const Stall& stall() const { return stall_; }

  // A POWER_GET over the link, channel 2, into the policy's ring (§5.8). True when a reading was
  // had; false records a miss, which is what makes the band `no-reading`.
  bool readPower();

  // The band and the interval now, from the readings this wake has and everything that crossed
  // the sleep. Remembers the band for the next wake's hysteresis.
  power::Decision decide();
  const power::Decision& decision() const { return decision_; }
  // The last decision without taking a new one: what `status` prints.
  bool decided() const { return decided_; }

  // Whether the radio's line will arm the next sleep: `wake.radio`, and the spurious-wake
  // disarm.
  bool lineWillArm() const;
  // `wake.interval` in minutes, 0 for `auto`.
  std::uint32_t intervalSetting() const;

  // **Is this unit being built?** (task p21-01, `core/power/interval_policy.h`'s
  // `kBeingBuiltMinutes`): it has a server token and its radio's slot holds no golden image. Asked
  // here because this is where the interval is chosen, and asked **of the store** - one header
  // sector read - and not of a flag somebody has to clear: the wake after the first install has
  // committed finds a golden image and sleeps by the battery again. A build with no store or no
  // settings answers false, which is the band's own interval and what every wake did before this
  // task. `status`, `power`, `wake` and the journal's line read it.
  bool beingBuilt() const;

  // The one way out of a wake: decide(), then sleep for the interval it chose. **On the board
  // this does not return.**
  SleepResult sleepNow(bool by_hand = false);
  // `sleep <seconds>`: a person's number, the band's allowance unchanged. `by_hand` false is the
  // wake cycle's shortened interval (task p3-05, step 10), which is nobody's hand.
  SleepResult sleepFor(std::uint32_t seconds, bool by_hand = true);

  // **Is this the boot that only puts the modem down?** (task p25-03,
  // core/cycle/modem_put_down.h): `begin()` found one owed by the wake before and took it. Such a
  // boot runs no wake: main/ calls `putDown()` and nothing else of this object.
  bool putDownBoot() const { return reason_.putDownBoot(); }
  // That boot, whole: its own bound armed - the two calls' ceilings and half a minute,
  // `kPutDownBoundMs` - and then the library started, the take-down asked, the journal's line,
  // and the sleep that was left. **On the board this does not return.**
  SleepResult putDown();

  // The interval the server accepted, longer than the decision's: on the beat, as the decision's
  // own is (task p22-01).
  SleepResult sleepEvery(std::uint32_t interval_s);

  // **Is the next sleep the minute of a unit that was switched on?** (task p24-03,
  // `core/cycle/wake_reason.h`'s `kSwitchedOnSleepS`): one of the three is left, the server has not
  // answered since the power-on, there is a token to call it with, and the band lets the next wake
  // use the modem. `saving` does not: its modem is every fourth wake's, so a wake a minute later
  // would spend the pack and call nobody. False until this wake has decided its band.
  //
  // Not a part of the `Decision`, on purpose: the heartbeat's `nextCheckInS` is read off that, and
  // a heartbeat that is answered is one whose unit sleeps the policy's interval.
  bool switchedOnSleepDue() const;
  // That sleep, or the wait the server named where that is longer. One of the three is spent.
  SleepResult sleepSwitchedOn(std::uint32_t seconds);

  // What the sleep would be if this wake ended now (task p22-01): what is left of the decision's
  // interval where it keeps the beat, the whole of it where it does not. `status`, `wake` and the
  // heartbeat's `nextCheckInS` read it, so the three cannot disagree.
  std::uint32_t sleepIfNow() const;

  // The modem was used in this wake, or was not and the band is `saving`: the every-Nth counter.
  // Whoever runs the wake calls one of them, so that a wake the uplink's backoff skipped does
  // not count as a use.
  void modemWasUsed() { reason_.modemWasUsed(); }
  void modemWasSkipped() { reason_.modemWasSkipped(); }

  // Why this boot happened and the four before it, for the wake cycle's first step (task p24-02:
  // a wake ended in a modem call is said, and counted, by the boot after).
  const health::Health& health() const { return health_; }

  // As the loop turns: the sleeper is asked whether a host is there and the bound is checked.
  // True when the bound ended the wake (the restart was asked for).
  bool tick();

  // `wake.interval` or `wake.radio` changed at the console.
  void settingsChanged();

 private:
  // The radio's uptime across the sleep, for a wake that is not the timer's (task p14-06):
  // called by `begin()`, so that the time away is settled before the agent's state is restored.
  void measureTimeAway();

  interfaces::Sleeper& sleeper_;
  link::client::Client& radio_;
  health::Health& health_;
  settings::Settings* settings_ = nullptr;
  // The image store, for the one question `beingBuilt()` asks of it. A pointer because a build can
  // be without one (`main/main.cpp` runs with no store where the partition is not there).
  image::Store* store_ = nullptr;
  WakeReason reason_;
  WakeProgress progress_;
  power::IntervalPolicy battery_;
  WakeGuard guard_;
  Sleep sleep_;
  Stall stall_;
  // The supervisor as an attention source. A member and not a local, because `begin()` hands a
  // pointer to it to the wake reason and core/ has no heap.
  SupervisorAttentions attentions_;
  power::Decision decision_{};
  bool decided_ = false;
};

}  // namespace cycle
}  // namespace core
