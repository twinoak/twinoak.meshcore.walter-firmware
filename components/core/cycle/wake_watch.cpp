#include "core/cycle/wake_watch.h"

#include "core/cycle/wake_guard.h"

namespace core {
namespace cycle {

WakeWatch::WakeWatch(interfaces::Clock& clock, interfaces::Restart& restart,
                     health::Health& health, interfaces::Sleeper& port)
    : clock_(clock), restart_(restart), health_(health), port_(port) {}

Asked WakeWatch::end(health::Restart who, std::uint8_t detail, Asked how) {
  ended_ = true;
  // The guard is told first, so that a main task that is still turning does not ask a second
  // time in the tenth of a second a restart may take.
  bound_.endedOutside();
  // Who asked, in retained memory, before asking - as the guard does, and for its reason: the
  // restart is instant. RTC memory and nothing else: this task writes no flash.
  health_.noteRestartFromOutside(who, detail);
  restart_.restart();
  return how;
}

Asked WakeWatch::ask() {
  if (ended_) return Asked::kEnded;
  // The bench's `stall all` (task p24-05): this task is one of the things that wake is without.
  if (bound_.stoodDown()) return Asked::kStoodDown;

  // What the main task told, **before** the clock is read: a call that begins between the two
  // then began *before* now, and "how long has it been out" cannot come out negative. A second
  // with no whole reading is judged by the last one there was (core/told.h).
  uplink::InHand call{};
  if (call_.read(&call)) last_call_ = call;
  BoundState bound{};
  if (bound_.read(&bound)) last_bound_ = bound;
  const bool host = port_.usbHost();
  const std::uint64_t now = clock_.nowMs();

  // 1. The modem call in hand - whatever holds the bound off.
  if (last_call_.number != uplink::kCallNone) {
    const std::uint64_t out = now > last_call_.began_ms ? now - last_call_.began_ms : 0;
    if (out >= uplink::callCeilingMs(last_call_.number)) {
      ended_call_ = last_call_.number;
      ended_after_ms_ = out > 0xFFFFFFFFull ? 0xFFFFFFFFu : static_cast<std::uint32_t>(out);
      return end(health::Restart::kModemCallStuck, last_call_.number, Asked::kModemCall);
    }
  }

  // 2. The wake's bound, by `WakeGuard`'s rule. The cable first, as `usbHostIs` counts it: the
  // grace begins at the asking that found a host gone, and a host that was never there begins
  // none.
  if (host) {
    usb_host_ = true;
    usb_gone_known_ = false;
  } else if (usb_host_) {
    usb_host_ = false;
    usb_gone_known_ = true;
    usb_gone_at_ms_ = now;
  }
  const bool person_here = usb_host_ || (usb_gone_known_ && now - usb_gone_at_ms_ < kUsbGraceMs);
  const bool staying =
      last_bound_.staying &&
      (now > last_bound_.staying_since_ms ? now - last_bound_.staying_since_ms : 0) < kStayBoundMs;
  if (!last_bound_.armed || last_bound_.ended || person_here || staying) return Asked::kNothing;
  const std::uint64_t awake = now > last_bound_.armed_at_ms ? now - last_bound_.armed_at_ms : 0;
  if (awake < last_bound_.bound_ms) return Asked::kNothing;
  ended_after_ms_ = awake > 0xFFFFFFFFull ? 0xFFFFFFFFu : static_cast<std::uint32_t>(awake);
  return end(health::Restart::kWakeOverrun, 0, Asked::kBound);
}

}  // namespace cycle
}  // namespace core
