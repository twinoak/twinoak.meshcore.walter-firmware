#include "core/uplink/modem_calls.h"

namespace core {
namespace uplink {

const char* describe(CallEnd end) {
  switch (end) {
    case CallEnd::kAnswered: return "answered";
    case CallEnd::kRefused: return "refused";
    case CallEnd::kNotAnswered: return "not answered";
    case CallEnd::kNotAsked: return "not asked: an earlier call of this boot was not answered";
  }
  return "?";
}

const char* describe(WayDown way) {
  switch (way) {
    case WayDown::kAsk: return "by asking it";
    case WayDown::kByLine: return "by its reset line";
    case WayDown::kLineAlready: return "by its reset line, earlier in this boot";
    case WayDown::kNothing: return "it was never started";
  }
  return "?";
}

bool ModemCalls::pulseOnce() {
  if (line_pulses_ != 0) return line_ok_;
  line_pulses_ = 1;
  line_ok_ = line_.pulse();
  return line_ok_;
}

bool ModemCalls::begin(const char* name) {
  if (unanswered_.happened) {
    if (not_asked_ < 0xFFFFFFFFu) ++not_asked_;
    return false;
  }
  in_hand_ = name != nullptr ? name : "";
  began_ms_ = clock_.nowMs();
  if (asked_ < 0xFFFFFFFFu) ++asked_;
  // Told before the library is entered, because this may be the call that never comes back.
  if (told_ != nullptr) told_->went(callNumber(in_hand_), began_ms_);
  // And this is where the bench's `stall modem` makes it one (task p24-05): told, and then
  // nothing. Without a stall armed by a person at the console this returns at once.
  if (stall_ != nullptr) stall_->aCallBegins();
  return true;
}

CallEnd ModemCalls::end(bool ok, bool not_answered) {
  const char* name = in_hand_ != nullptr ? in_hand_ : "";
  in_hand_ = nullptr;
  if (told_ != nullptr) told_->cameBack();
  if (ok) return CallEnd::kAnswered;
  if (!not_answered) return CallEnd::kRefused;
  if (unanswered_.happened) return CallEnd::kNotAnswered;  // one a boot; this cannot be a second
  const std::uint64_t now = clock_.nowMs();
  unanswered_.happened = true;
  unanswered_.call = name;
  unanswered_.at_ms = now > 0xFFFFFFFFull ? 0xFFFFFFFFu : static_cast<std::uint32_t>(now);
  const std::uint64_t took = now - began_ms_;
  unanswered_.took_ms = took > 0xFFFFFFFFull ? 0xFFFFFFFFu : static_cast<std::uint32_t>(took);
  // The line, at this moment and not at the sleep: whatever the modem still had to say to the
  // command the library gave up on must not arrive (the header, step 3).
  unanswered_.line_pulsed = pulseOnce();
  return CallEnd::kNotAnswered;
}

WayDown ModemCalls::wayDown(bool library_started) {
  if (unanswered_.happened) return WayDown::kLineAlready;
  if (library_started) return WayDown::kAsk;
  if (woke_from_sleep_) return WayDown::kNothing;
  if (line_pulses_ != 0) return WayDown::kLineAlready;
  (void)pulseOnce();
  return WayDown::kByLine;
}

}  // namespace uplink
}  // namespace core
