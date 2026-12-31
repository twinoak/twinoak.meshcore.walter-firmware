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
    case WayDown::kStartAndAsk: return "by starting its library and asking it";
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
  // nothing. Without a stall armed by a person at the console this returns false at once. True
  // is the bench's `stall unanswered` (task p25-03): the library is not entered, and the call
  // ends here as one it gave up on.
  if (stall_ != nullptr && stall_->aCallBegins()) {
    (void)end(false, true);
    unanswered_.on_purpose = true;
    return false;
  }
  return true;
}

CallEnd ModemCalls::end(bool ok, bool not_answered) {
  const char* name = in_hand_ != nullptr ? in_hand_ : "";
  in_hand_ = nullptr;
  if (told_ != nullptr) told_->cameBack();
  // The take-down wayDown() said to ask for (task p26-03): `setOpState`, after the start where
  // the way was to start first. Its answer is what says the modem is down by asking; a start
  // that failed has no take-down behind it.
  if (awaiting_down_) {
    if (callNumber(name) == callNumber("setOpState")) {
      awaiting_down_ = false;
      down_answered_ = ok;
    } else if (!ok) {
      awaiting_down_ = false;
    }
  }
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
  const WayDown way = decideWayDown(library_started);
  last_way_ = static_cast<std::uint8_t>(way);
  awaiting_down_ = way == WayDown::kAsk || way == WayDown::kStartAndAsk;
  down_answered_ = false;
  return way;
}

WayDown ModemCalls::decideWayDown(bool library_started) {
  if (unanswered_.happened) return WayDown::kLineAlready;
  if (library_started) return WayDown::kAsk;
  // Never started, in a wake from deep sleep: the sleep before left the modem down - unless it
  // is remembered to have left it awake by the line (the header's rows 2 and 7).
  if (woke_from_sleep_ && !left_awake_) return WayDown::kNothing;
  // Not a wake from deep sleep, and never started: the modem is not reset with the chip. It is
  // asked - started first - unless the wake said that must not be tried, and then the line is all
  // there is (the header's rows 3 and 6).
  if (!must_not_ask_) return WayDown::kStartAndAsk;
  if (line_pulses_ != 0) return WayDown::kLineAlready;
  (void)pulseOnce();
  return WayDown::kByLine;
}

}  // namespace uplink
}  // namespace core
