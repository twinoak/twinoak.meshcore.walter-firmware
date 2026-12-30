#include "core/cycle/wake_guard.h"

namespace core {
namespace cycle {

const char* describe(Guard state) {
  switch (state) {
    case Guard::kDisarmed: return "no wake is being timed";
    case Guard::kArmed: return "a wake is being timed";
    case Guard::kUsbHost: return "a USB host is on the port: awake while a person is here";
    case Guard::kStaying: return "`stay`: awake on purpose, for the bench";
    case Guard::kOverrun: return "the wake overran its bound and a restart was asked for";
  }
  return "?";
}

WakeGuard::WakeGuard(interfaces::Clock& clock, interfaces::Restart& restart,
                     health::Health& health)
    : clock_(clock), restart_(restart), health_(health) {
  refresh();
}

void WakeGuard::arm(std::uint32_t bound_ms) {
  armed_ = true;
  overrun_ = false;
  sleeping_ = false;
  armed_at_ms_ = clock_.nowMs();
  bound_ms_ = bound_ms != 0 && bound_ms <= kRaisedBoundMax ? bound_ms : kWakeBoundMs;
  refresh();
}

void WakeGuard::allow(std::uint32_t bound_ms) {
  if (!armed_) return;
  const std::uint32_t want = bound_ms > kRaisedBoundMax ? kRaisedBoundMax : bound_ms;
  if (want > bound_ms_) bound_ms_ = want;
  refresh();
}

std::uint32_t WakeGuard::raiseFor(std::uint32_t bound_ms) {
  const std::uint32_t was = bound_ms_;
  allow(bound_ms);
  return was;
}

void WakeGuard::putBack(std::uint32_t bound_ms) {
  if (!armed_) return;
  bound_ms_ = bound_ms < kWakeBoundMs ? kWakeBoundMs
                                      : (bound_ms > kRaisedBoundMax ? kRaisedBoundMax : bound_ms);
  refresh();
}

std::uint32_t WakeGuard::awakeMs() const {
  return armed_ ? static_cast<std::uint32_t>(clock_.nowMs() - armed_at_ms_) : 0;
}

std::uint32_t WakeGuard::leftOfBoundMs() const {
  // The clock now and not `status_.left_ms`, for the reason the header gives: what a wake has
  // room for is worked out between two ticks (task p16-06). 0 is "the bound has passed", which
  // the next `tick()` ends the wake on; `boundApplies()` is what tells that from "nothing ends
  // this wake".
  if (status_.state != Guard::kArmed) return 0;
  const std::uint32_t awake = static_cast<std::uint32_t>(clock_.nowMs() - armed_at_ms_);
  return awake >= bound_ms_ ? 0 : bound_ms_ - awake;
}

std::uint32_t WakeGuard::endsAfterCableMs() const {
  // `stay` and a disarmed guard are the two states nothing would end.
  if (!armed_ || staying_ || overrun_) return 0;
  // The clock now and not `status_.awake_ms`, which is only as new as the last refresh: a
  // console line printed between two ticks has to be true when it is printed.
  const std::uint32_t awake = static_cast<std::uint32_t>(clock_.nowMs() - armed_at_ms_);
  const std::uint32_t left = awake >= bound_ms_ ? 0 : bound_ms_ - awake;
  return left > kUsbGraceMs ? left : kUsbGraceMs;
}

void WakeGuard::disarm() {
  armed_ = false;
  overrun_ = false;
  sleeping_ = false;
  bound_ms_ = kWakeBoundMs;
  refresh();
}

void WakeGuard::restartToPutDown() {
  health_.noteRestart(health::Restart::kModemPutDown);
  restart_.restart();
}

void WakeGuard::aboutToSleep() {
  sleeping_ = true;
  refresh();
}

void WakeGuard::sleepRefused() {
  sleeping_ = false;
  refresh();
}

// The chip's own watchdog follows the bound (task p24-04). Called at the end of every
// `refresh()`, which is every tick - and it tells the chip something only when what it last told
// it is no longer true: **nothing here feeds it.**
void WakeGuard::tellChip() {
  if (chip_ == nullptr) return;
  // The restart has been asked for. It is left as it was: at the bound and a minute, for a
  // restart that does not restart. (Not across a sleep even so: on a board no sleep follows a
  // restart, and in a host test, whose restart returns, one does.)
  if (status_.state == Guard::kOverrun && !sleeping_) return;
  // In force exactly where the bound applies, and not across the call that sleeps.
  if (status_.state != Guard::kArmed || sleeping_) {
    if (chip_on_) chip_->off();
    chip_on_ = false;
    return;
  }
  if (chip_on_ && chip_bound_ms_ == bound_ms_ && chip_armed_at_ms_ == armed_at_ms_) return;
  chip_on_ = true;
  chip_bound_ms_ = bound_ms_;
  chip_armed_at_ms_ = armed_at_ms_;
  // What is left of the bound, and the margin: the watchdog counts from now and the bound from
  // the arming. A bound that has passed already - a cable that came out late in a bench session -
  // leaves the margin alone, and `tick()` ends that wake at once.
  chip_->armFor(status_.left_ms + kChipMarginMs);
}

void WakeGuard::usbHostIs(bool present) {
  if (present) {
    usb_host_ = true;
    usb_gone_known_ = false;
  } else if (usb_host_) {
    // It was there a moment ago and is not now: the grace period starts here. A host that was
    // never there starts no grace - a Walter that booted on a mast is not inside one.
    usb_host_ = false;
    usb_gone_known_ = true;
    usb_gone_at_ms_ = clock_.nowMs();
  }
  refresh();
}

void WakeGuard::stayAwake(bool on) {
  staying_ = on;
  staying_since_ms_ = on ? clock_.nowMs() : 0;
  refresh();
}

void WakeGuard::refresh() {
  const std::uint64_t now = clock_.nowMs();
  status_.usb_host = usb_host_;
  status_.staying = staying_;
  status_.awake_ms = armed_ ? static_cast<std::uint32_t>(now - armed_at_ms_) : 0;
  status_.usb_gone_for_ms =
      usb_gone_known_ ? static_cast<std::uint32_t>(now - usb_gone_at_ms_) : 0;

  // `stay` runs out on its own: a person who forgets `stay off` loses the rest of the day and
  // not the unit.
  if (staying_) {
    const std::uint64_t staying_for = now - staying_since_ms_;
    if (staying_for >= kStayBoundMs) {
      staying_ = false;
      status_.staying = false;
      status_.stay_left_ms = 0;
    } else {
      status_.stay_left_ms = static_cast<std::uint32_t>(kStayBoundMs - staying_for);
    }
  } else {
    status_.stay_left_ms = 0;
  }

  const bool person_here =
      usb_host_ || (usb_gone_known_ && now - usb_gone_at_ms_ < kUsbGraceMs);
  if (overrun_) {
    status_.state = Guard::kOverrun;
  } else if (person_here) {
    status_.state = Guard::kUsbHost;
  } else if (staying_) {
    status_.state = Guard::kStaying;
  } else if (armed_) {
    status_.state = Guard::kArmed;
  } else {
    status_.state = Guard::kDisarmed;
  }
  status_.bound_ms = bound_ms_;
  status_.left_ms = status_.state == Guard::kArmed && status_.awake_ms < bound_ms_
                        ? bound_ms_ - status_.awake_ms
                        : 0;

  // What the second asker works from (core/cycle/wake_watch.h): written only when one of them
  // changed, which is a few times a wake and not ten times a second.
  if (told_ != nullptr) {
    BoundState s;
    s.armed = armed_;
    s.staying = staying_;
    s.ended = overrun_;
    s.bound_ms = bound_ms_;
    s.armed_at_ms = armed_at_ms_;
    s.staying_since_ms = staying_since_ms_;
    told_->tell(s);
  }
  tellChip();
}

bool WakeGuard::tick() {
  // The second asker got there first (core/cycle/wake_watch.h): the restart has been asked for,
  // who asked is written down, and this wake is over. On a board this line is not reached - the
  // restart does not return - and a host test's does, which is why it is here.
  if (told_ != nullptr && !overrun_ && told_->wasEndedOutside()) {
    overrun_ = true;
    ++status_.overruns;
    refresh();
    return true;
  }
  refresh();
  if (status_.state != Guard::kArmed) return false;
  if (status_.awake_ms < bound_ms_) return false;
  // The bound has passed with nothing holding it off. Record who asked before asking, so that
  // the next boot can say it even if the restart is instant - which on a board it is.
  overrun_ = true;
  ++status_.overruns;
  health_.noteRestart(health::Restart::kWakeOverrun);
  refresh();
  restart_.restart();
  return true;
}

}  // namespace cycle
}  // namespace core
