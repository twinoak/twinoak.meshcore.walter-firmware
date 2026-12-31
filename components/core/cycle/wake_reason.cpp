#include "core/cycle/wake_reason.h"

namespace core {
namespace cycle {

namespace {
constexpr WakeEntry kNoEntry{};
}  // namespace

const char* name(Wake wake) {
  switch (wake) {
    case Wake::kUnknown: return "unknown";
    case Wake::kTimer: return "timer";
    case Wake::kAttention: return "attention";
    case Wake::kSpurious: return "spurious";
    case Wake::kUsb: return "usb";
    case Wake::kPowerOn: return "power-on";
    case Wake::kReset: return "reset";
    case Wake::kCrash: return "crash";
    case Wake::kWatchdog: return "watchdog";
    case Wake::kCount: break;
  }
  return "?";
}

const char* describe(Wake wake) {
  switch (wake) {
    case Wake::kUnknown: return "it is not known why this Walter is awake";
    case Wake::kTimer: return "the timer: the check-in";
    case Wake::kAttention: return "the radio's line: it raised attention";
    case Wake::kSpurious:
      return "the radio's line, and nothing valid on it: a spurious wake";
    case Wake::kUsb: return "a USB host is on the port: a person";
    case Wake::kPowerOn:
      return "a power-up: the radio was reset with us and is still booting";
    case Wake::kReset: return "a reset: the pin, or a restart somebody asked for";
    case Wake::kCrash: return "a crash: a panic, an assertion or a brownout";
    case Wake::kWatchdog: return "a watchdog: the last wake did not reach sleep";
    case Wake::kCount: break;
  }
  return "?";
}

const char* describe(const WakeInfo& info) {
  return info.wake == Wake::kWatchdog && info.chip_watchdog ? kChipWatchdogWords
                                                            : describe(info.wake);
}

WakeReason::WakeReason(interfaces::Retained& retained, interfaces::Clock& clock)
    : retained_(retained), clock_(clock) {}

void WakeReason::load() {
  // The radio has not been asked anything about this boot yet (task p14-06): a `begin()` that
  // runs a second time starts from "nothing could measure it" rather than from the last answer.
  radio_away_ms_ = 0;
  radio_measured_ = false;
  survived_ = retained_.load(interfaces::RetainedSlot::kDutyCycle, &record_, sizeof record_);
  if (!survived_) {
    record_ = Record{};
    band_ = power::Band::kUnknown;
    wakes_in_saving_ = 0;
    asked_s_ = 0;
    count_ = 0;
    return;
  }
  if (record_.count > kWakesRemembered) record_.count = kWakesRemembered;
  count_ = record_.count;
  asked_s_ = record_.asked_s;
  band_ = record_.band < static_cast<std::uint8_t>(power::Band::kCount)
              ? static_cast<power::Band>(record_.band)
              : power::Band::kUnknown;
  wakes_in_saving_ = record_.wakes_in_saving;
}

void WakeReason::save() {
  record_.count = static_cast<std::uint8_t>(count_);
  record_.band = static_cast<std::uint8_t>(band_);
  record_.wakes_in_saving =
      wakes_in_saving_ > 0xFF ? 0xFF : static_cast<std::uint8_t>(wakes_in_saving_);
  (void)retained_.store(interfaces::RetainedSlot::kDutyCycle, &record_, sizeof record_);
}

void WakeReason::push(Wake wake, const Attention& attention) {
  for (std::size_t i = kWakesRemembered - 1; i > 0; --i) record_.items[i] = record_.items[i - 1];
  record_.items[0] = WakeEntry{wake, attention.reason, attention.detail, 0};
  if (count_ < kWakesRemembered) ++count_;
}

const WakeEntry& WakeReason::at(std::size_t index) const {
  if (index >= count_) return kNoEntry;
  return record_.items[index];
}

Wake WakeReason::listenForAttention(AttentionSource* attentions, Attention* out) {
  // §8: the radio sends 0x00 0x00, waits 300 ms and then repeats the event every second, ten
  // times, "until any valid request arrives" - and the first bytes are what woke us, so they are
  // gone. So the whole window is listened to, in slices, and the first valid attention ends it.
  const std::uint64_t began = clock_.nowMs();
  if (attentions == nullptr) {
    info_.listened_ms = 0;
    return Wake::kSpurious;
  }
  for (;;) {
    attentions->listen();
    if (attentions->take(out)) {
      const std::uint64_t now = clock_.nowMs();
      info_.listened_ms = static_cast<std::uint32_t>(now - began);
      return Wake::kAttention;
    }
    const std::uint64_t now = clock_.nowMs();
    if (now - began >= kAttentionWindowMs) {
      info_.listened_ms = static_cast<std::uint32_t>(now - began);
      return Wake::kSpurious;
    }
    clock_.delayMs(kAttentionPollMs);
  }
}

// The boot that only puts the modem down (task p25-03). Everything a wake's begin() does to the
// record is left undone on purpose: this boot is no wake, and what `wake` and the heartbeat read
// after it is what the wake before it left.
bool WakeReason::beginPutDown(const health::BootRecord& boot, bool usb_host) {
  load();
  if (!survived_ || boot.reason == health::ResetReason::kDeepSleepWake ||
      putDown() != PutDown::kOwed) {
    return false;
  }
  // Taken, before anything else: whatever ends this boot, the next one is not another of these.
  record_.put_down = static_cast<std::uint8_t>(PutDown::kRunning);
  info_ = WakeInfo{};
  info_.usb_host = usb_host;
  info_.woke_by = interfaces::WokeBy::kNotFromSleep;
  info_.reset = boot.reason;
  // The wake this boot belongs to, as its own entry has it.
  info_.wake = count_ != 0 ? record_.items[0].wake : Wake::kUnknown;
  info_.line_disarmed = record_.disarmed != 0;
  info_.spurious_in_window = record_.spurious_in_window;
  info_.spurious_total = record_.spurious_total;
  info_.faults_in_a_row = record_.faults_in_a_row;
  info_.wakes = record_.wakes;
  begun_ = true;
  save();
  return true;
}

void WakeReason::restartingToPutDown(bool arm_radio_line) {
  record_.put_down = static_cast<std::uint8_t>(PutDown::kOwed);
  record_.put_down_line = arm_radio_line ? 1 : 0;
  save();
}

void WakeReason::putDownSleeping(std::uint32_t asked_s) {
  record_.asked_s = asked_s;
  save();
}

// A modem left awake by its line, remembered across the sleep (task p26-03). Stored at once, as
// everything of this record that a boot may not come back to say.
bool WakeReason::modemGoesToSleepAwake() {
  if (record_.left_awake != 0) return false;
  record_.left_awake = 1;
  if (begun_) save();
  return true;
}

bool WakeReason::modemWentDownByAsking() {
  if (record_.left_awake == 0) return false;
  record_.left_awake = 0;
  if (begun_) save();
  return true;
}

void WakeReason::begin(const health::BootRecord& boot, interfaces::WokeBy woke, bool usb_host,
                       AttentionSource* attentions) {
  load();
  // **Never twice** (task p25-03, `PutDown`): a wake from deep sleep is the one thing that makes
  // a restart to put the modem down possible again, and a boot that is not one and finds that
  // boot taken - it did not reach its sleep - or still owed is a wake that takes none.
  if (boot.reason == health::ResetReason::kDeepSleepWake) {
    record_.put_down = static_cast<std::uint8_t>(PutDown::kNone);
    record_.put_down_line = 0;
  } else if (putDown() != PutDown::kNone) {
    record_.put_down = static_cast<std::uint8_t>(PutDown::kLost);
  }
  info_ = WakeInfo{};
  info_.usb_host = usb_host;
  info_.woke_by = woke;
  info_.reset = boot.reason;

  // Our own power-up glitches GPIO1-14 low for about 60 us and that reaches nRESET
  // (docs/ARCHITECTURE.md §2 rule 5), so the radio was reset with us and is still booting. The
  // three reasons are the supervisor's own (core/supervisor/supervisor.cpp, classify(): a
  // power-on, a brownout, and an unknown reason read as the worst).
  info_.radio_may_be_booting = boot.reason == health::ResetReason::kPowerOn ||
                               boot.reason == health::ResetReason::kBrownout ||
                               boot.reason == health::ResetReason::kUnknown;

  Attention attention{};
  Wake wake = Wake::kUnknown;
  switch (boot.reason) {
    case health::ResetReason::kDeepSleepWake:
      switch (woke) {
        case interfaces::WokeBy::kTimer:
          wake = Wake::kTimer;
          break;
        case interfaces::WokeBy::kRadioLine:
          wake = listenForAttention(attentions, &attention);
          break;
        case interfaces::WokeBy::kOther:
        case interfaces::WokeBy::kNotFromSleep:
          // The chip says it came out of deep sleep and the sleeper cannot say what for. Fall
          // back on the chip's own wake cause, which health has already mapped: a pin is the
          // only pin this firmware arms.
          wake = boot.wake == health::WakeCause::kTimer  ? Wake::kTimer
                 : boot.wake == health::WakeCause::kPin ? listenForAttention(attentions, &attention)
                                                        : Wake::kUnknown;
          break;
      }
      break;
    case health::ResetReason::kPowerOn:
      wake = Wake::kPowerOn;
      break;
    case health::ResetReason::kResetPin:
    case health::ResetReason::kUsb:
      wake = Wake::kReset;
      break;
    case health::ResetReason::kSoftware:
      // This firmware's own bound on a wake ends it by reset and records who asked, so that the
      // next wake can tell it from a person's `reboot` (core/cycle/wake_guard.h). And so does the
      // second task that ends a wake its own task cannot (task p24-02, core/cycle/wake_watch.h),
      // for the bound and for a modem call that did not return: a watchdog both, this firmware's.
      wake = boot.requested == health::Restart::kWakeOverrun ||
                     boot.requested == health::Restart::kModemCallStuck
                 ? Wake::kWatchdog
                 : Wake::kReset;
      break;
    case health::ResetReason::kPanic:
    case health::ResetReason::kBrownout:
      wake = Wake::kCrash;
      break;
    case health::ResetReason::kWatchdog:
      wake = Wake::kWatchdog;
      break;
    case health::ResetReason::kChipWatchdog:
      // The chip's own watchdog (task p24-04, core/cycle/chip_watchdog.h). **A restart that was
      // asked for is not taken for it**: `esp_restart()` arms the same watchdog for a second to
      // guard itself, so a boot with this reason and somebody's name in the record is that
      // somebody's restart, finished the hard way - a person's `reboot` and the Walter's own
      // update are a reset, and the bound's own and the second task's are the watchdog they
      // always were. With nobody's name, nothing of this firmware answered.
      if (boot.requested == health::Restart::kNotRequested) {
        wake = Wake::kWatchdog;
        info_.chip_watchdog = true;
      } else {
        wake = boot.requested == health::Restart::kWakeOverrun ||
                       boot.requested == health::Restart::kModemCallStuck
                   ? Wake::kWatchdog
                   : Wake::kReset;
      }
      break;
    case health::ResetReason::kOther:
    case health::ResetReason::kUnknown:
      wake = Wake::kUnknown;
      break;
  }

  // A boot that found a USB host is a person, whatever woke the board: this board cannot wake on
  // a cable (see the header), so the cable was plugged in and reset pressed, or it was there all
  // along. The reason the chip gave is kept in `info_.reset` either way, and a *crash* is never
  // relabelled - a panic with a laptop attached is still a panic and still counts.
  if (usb_host && wake != Wake::kCrash && wake != Wake::kWatchdog) wake = Wake::kUsb;

  // The spurious-wake rate limit. A timer wake is what re-arms the line: it is the only thing
  // that marks the passing of time a Walter can be sure of.
  const bool was_disarmed = record_.disarmed != 0;
  if (wake == Wake::kTimer) {
    record_.spurious_in_window = 0;
    if (was_disarmed) {
      record_.disarmed = 0;
      info_.line_rearmed = true;
    }
  } else if (wake == Wake::kSpurious) {
    if (record_.spurious_in_window < 0xFF) ++record_.spurious_in_window;
    if (record_.spurious_total != 0xFFFFFFFFu) ++record_.spurious_total;
    if (record_.spurious_in_window >= kSpuriousPerWindow && !was_disarmed) {
      record_.disarmed = 1;
      info_.line_just_disarmed = true;
    }
  } else if (wake == Wake::kAttention) {
    // A real attention is not chatter: the window starts again.
    record_.spurious_in_window = 0;
  }

  // Faults in a row: anything that is not a fault ends the run.
  if (wake == Wake::kCrash || wake == Wake::kWatchdog) {
    if (record_.faults_in_a_row < 0xFF) ++record_.faults_in_a_row;
  } else {
    record_.faults_in_a_row = 0;
  }

  // A person switched it on (task p24-03). The record a power-on finds is empty, and setting the
  // count here rather than relying on that is what makes it begin at a power-on and nowhere else.
  if (wake == Wake::kPowerOn) record_.switched_on = kSwitchedOnSleeps;
  // ... and a power-on started the modem with the board: whatever the line left it doing before
  // is over (task p26-03). By the chip's reason and not by `wake`, which a cable renames.
  if (boot.reason == health::ResetReason::kPowerOn) record_.left_awake = 0;

  if (record_.wakes != 0xFFFFFFFFu) ++record_.wakes;
  push(wake, attention);

  info_.wake = wake;
  info_.attention = attention;
  info_.line_disarmed = record_.disarmed != 0;
  info_.spurious_in_window = record_.spurious_in_window;
  info_.spurious_total = record_.spurious_total;
  info_.faults_in_a_row = record_.faults_in_a_row;
  info_.wakes = record_.wakes;
  begun_ = true;
  save();
  // Where this wake's time away came from, into this wake's own entry (task p14-06). The
  // timer's is settled here, because the seconds the last sleep asked for are the whole of it;
  // the radio's is settled by `noteRadioAtBoot()`, which the duty cycle calls a moment later for
  // every wake that is not the timer's.
  if (wake == Wake::kTimer && asked_s_ != 0) awayThisWake(kAwayByTimer);
}

void WakeReason::bandDecided(power::Band band) {
  // Leaving `saving` forgets the every-Nth counter, so that a pack which recovers and then sinks
  // again gets a check-in on the wake it re-enters the band, and not four wakes later.
  if (band != power::Band::kSaving) wakes_in_saving_ = 0;
  band_ = band;
  if (begun_) save();
}

void WakeReason::modemWasUsed() {
  // **1 and not 0.** 0 is "the modem has not been used since this band was entered", which is a
  // wake the modem may be used in; 1 is "it was used last wake". So the counter runs 1, 2, 3, 4
  // and the fourth wake after a use is the next one that may (core/power/interval_policy.h).
  wakes_in_saving_ = 1;
  if (begun_) save();
}

void WakeReason::modemWasSkipped() {
  if (wakes_in_saving_ < 0xFF) ++wakes_in_saving_;
  if (begun_) save();
}

// The Walter's own attention (task p4-04). Additive, and stored at once rather than at the end
// of the wake: what raises it is a 401 or a refused restart, and both are moments a wake may not
// come back from.
void WakeReason::raiseAgentAttention(std::uint8_t bits) {
  if (bits == 0) return;
  record_.agent_attention = static_cast<std::uint8_t>(record_.agent_attention | bits);
  if (begun_) save();
}

void WakeReason::clearAgentAttention() {
  if (record_.agent_attention == 0) return;
  record_.agent_attention = 0;
  if (begun_) save();
}

// What this wake did, as it becomes true (task p10-02). Additive and stored at once, for the
// reason the attention above is: a wake may not come back from the thing it is doing, and these
// bits are what the next boot's `wake` has to say about it.
void WakeReason::didThisWake(std::uint8_t bits) {
  if ((bits & kDidAnswered) != 0) serverAnswered();
  if (bits == 0 || count_ == 0) return;
  WakeEntry& e = record_.items[0];
  const std::uint8_t want = static_cast<std::uint8_t>(bits | kDidSaid);
  if ((e.did & want) == want) return;  // nothing new: no write
  e.did = static_cast<std::uint8_t>(e.did | want);
  if (begun_) save();
}

// Why this wake sent nothing (task p13-02), into this wake's own entry. The same shape as the
// bits above: nothing new is no write, and a write goes to retained storage at once so that a
// wake ended by a reset, a crash or the bound still leaves what it had settled.
void WakeReason::sentThisWake(std::uint8_t reached, std::uint32_t owed_s) {
  if (count_ == 0) return;
  const std::uint16_t owed = owed_s > kOwedAtMostS ? static_cast<std::uint16_t>(kOwedAtMostS)
                                                   : static_cast<std::uint16_t>(owed_s);
  WakeEntry& e = record_.items[0];
  if (e.sent == reached && e.owed_s == owed) return;
  e.sent = reached;
  e.owed_s = owed;
  if (begun_) save();
}

// A unit that was switched on, until the server has answered it once (task p24-03).
void WakeReason::serverAnswered() {
  if (record_.switched_on == 0) return;
  record_.switched_on = 0;
  if (begun_) save();
}

std::uint8_t WakeReason::takeSwitchedOnSleep() {
  if (record_.switched_on == 0) return 0;
  --record_.switched_on;
  if (begun_) save();
  return record_.switched_on;
}

// Where this wake's figure came from (task p14-06), into this wake's own entry. Without
// kDidSaid: see the header - these two bits answer a different question from the three letters,
// and a wake that is reset before step 6 must still read `???` for those.
void WakeReason::awayThisWake(std::uint8_t bits) {
  const std::uint8_t want = static_cast<std::uint8_t>(bits & kAwayBits);
  if (want == 0 || count_ == 0) return;
  WakeEntry& e = record_.items[0];
  if ((e.did & want) == want) return;
  e.did = static_cast<std::uint8_t>(e.did | want);
  if (begun_) save();
}

// -- the radio's clock, across a sleep (task p14-06) ---------------------------------------------

void WakeReason::noteRadioBeforeSleep(std::uint32_t boot_id, std::uint32_t uptime_s) {
  record_.radio_boot_id = boot_id;
  record_.radio_uptime_s = uptime_s;
  record_.radio_reading = 1;
  save();
}

void WakeReason::forgetRadioReading() {
  if (record_.radio_reading == 0) return;
  record_.radio_reading = 0;
  record_.radio_boot_id = 0;
  record_.radio_uptime_s = 0;
  save();
}

void WakeReason::noteRadioAtBoot(std::uint32_t boot_id, std::uint32_t uptime_s) {
  radio_away_ms_ = 0;
  radio_measured_ = false;
  // A reading written down before the sleep, and the same radio on the other side of it. A
  // different `boot_id` means the radio restarted while this board was away, so its seconds are
  // not the same seconds and nothing here knows how many of them there were.
  if (record_.radio_reading == 0) return;
  if (boot_id != record_.radio_boot_id) return;
  // An `uptime_s` below the one written down is the same thing said another way - a radio that
  // restarted and kept its boot_id would be a radio this end does not understand - and it is the
  // one reading that could make a span negative.
  if (uptime_s < record_.radio_uptime_s) return;
  radio_measured_ = true;
  const std::uint32_t span_s = uptime_s - record_.radio_uptime_s;
  // The span is counted in whole seconds at either end, so one second of it is not this board's
  // to claim. A span of a second or less is believed to be no time at all - which is measured,
  // and is not the same answer as "nothing could measure it".
  if (span_s <= kRadioTruncationS) {
    awayThisWake(kAwayByRadio);
    return;
  }
  const std::uint64_t ms = static_cast<std::uint64_t>(span_s - kRadioTruncationS) * 1000u;
  // Rounded up, so that no span is ever believed whole: the rule is *never more than really
  // passed*, and a figure that is a millisecond generous is a wait called back a millisecond
  // early.
  const std::uint64_t error = (ms * kRadioClockErrorPpm + 999999u) / 1000000u;
  const std::uint64_t believed = ms > error ? ms - error : 0;
  radio_away_ms_ = believed > 0xFFFFFFFFu ? 0xFFFFFFFFu : static_cast<std::uint32_t>(believed);
  awayThisWake(kAwayByRadio);
}

WakeReason::AwayFrom WakeReason::awayFrom() const {
  if (!begun_) return AwayFrom::kNothing;
  if (info_.wake == Wake::kTimer) {
    return asked_s_ == 0 ? AwayFrom::kNothing : AwayFrom::kTimer;
  }
  return radio_measured_ ? AwayFrom::kRadio : AwayFrom::kNothing;
}

const char* WakeReason::describe(AwayFrom from) {
  switch (from) {
    case AwayFrom::kNothing: return "nothing";
    case AwayFrom::kTimer: return "the timer";
    case AwayFrom::kRadio: return "the radio";
  }
  return "nothing";
}

void WakeReason::endingInSleep(std::uint32_t lasted_s, std::uint32_t asked_s) {
  // 0 is reserved for "it never reached sleep", so a wake shorter than a second is recorded as
  // one second: it did reach sleep, and that is the thing the entry is asked about. And the
  // ceiling is the field's: a wake longer than 18 hours is recorded as 18 hours rather than
  // wrapping to a small number, which is the one way sixteen bits could lie (task p10-02).
  const std::uint32_t kept = lasted_s == 0 ? 1 : lasted_s;
  record_.items[0].lasted_s =
      static_cast<std::uint16_t>(kept > kLastedAtMostS ? kLastedAtMostS : kept);
  // And what this sleep asks its timer for, for the boot on the other side of it to read. 0 is
  // honest here: a sleep with no timer at all (the radio's line alone) is a sleep whose length
  // nothing can know, and `timeAwayMs()` answers 0 for it.
  record_.asked_s = asked_s;
  save();
}

std::uint32_t WakeReason::timeAwayMs() const {
  if (!begun_) return 0;
  // Every wake but the timer's is measured by the radio, which never sleeps (task p14-06): 0
  // when there was no reading, when the radio answered nothing, when it restarted too, or when
  // the span came to no time at all.
  if (info_.wake != Wake::kTimer) return radio_away_ms_;
  // The timer's own figure, unchanged: the one sleep this board's own clock can put a number on.
  if (asked_s_ == 0) return 0;
  // In 64 bits: the longest interval the policy can ask for is a day doubled four times by faults
  // (core/power/interval_policy.h), and a person's `sleep <seconds>` is whatever they typed.
  const std::uint64_t believed =
      static_cast<std::uint64_t>(asked_s_) * 1000u * (100u - kTimerErrorPercent) / 100u;
  return believed > 0xFFFFFFFFu ? 0xFFFFFFFFu : static_cast<std::uint32_t>(believed);
}

void WakeReason::forget() {
  record_ = Record{};
  count_ = 0;
  band_ = power::Band::kUnknown;
  wakes_in_saving_ = 0;
  asked_s_ = 0;
  radio_away_ms_ = 0;
  radio_measured_ = false;
  info_ = WakeInfo{};
  begun_ = false;
  survived_ = false;
  save();
}

}  // namespace cycle
}  // namespace core
