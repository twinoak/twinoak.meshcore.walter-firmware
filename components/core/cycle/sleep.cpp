#include "core/cycle/sleep.h"

#include "core/cycle/modem_put_down.h"
#include "core/cycle/modem_unanswered.h"
#include "core/cycle/wake_progress.h"

namespace core {
namespace cycle {

namespace {

void put32(std::uint8_t* at, std::uint32_t value) {
  at[0] = static_cast<std::uint8_t>(value);
  at[1] = static_cast<std::uint8_t>(value >> 8);
  at[2] = static_cast<std::uint8_t>(value >> 16);
  at[3] = static_cast<std::uint8_t>(value >> 24);
}

std::uint32_t get32(const std::uint8_t* at) {
  return static_cast<std::uint32_t>(at[0]) | (static_cast<std::uint32_t>(at[1]) << 8) |
         (static_cast<std::uint32_t>(at[2]) << 16) | (static_cast<std::uint32_t>(at[3]) << 24);
}

std::uint8_t cap8(std::uint32_t value) {
  return value > 0xFF ? static_cast<std::uint8_t>(0xFF) : static_cast<std::uint8_t>(value);
}

}  // namespace

const char* describe(SleepRefusal refusal) {
  switch (refusal) {
    case SleepRefusal::kNone: return "asleep";
    case SleepRefusal::kNoSeconds:
      return "neither a time nor a wake source: only a reset would end that sleep";
    case SleepRefusal::kUpdateRunning:
      return "the radio's update has a step in flight: finish it or let it journal first";
    case SleepRefusal::kTransferOpen:
      return "the other application slot is open for writing";
    case SleepRefusal::kOnTrial:
      return "this firmware is on trial: a deep sleep would roll it back "
             "('self confirm' or 'self reject' first)";
    case SleepRefusal::kSleeperRefused:
      return "the chip would not take the sleep plan";
  }
  return "?";
}

const char* describe(Wrote what) {
  switch (what) {
    case Wrote::kNone: return "nothing";
    case Wrote::kSleeping: return "sleeping";
    case Wrote::kRefused: return "a sleep refused";
    case Wrote::kLineDisarmed: return "the radio's line disarmed as a wake source";
    case Wrote::kLineArmed: return "the radio's line armed again";
    case Wrote::kSwitchedOn:
      // Written at the first of them only, so how many are left is known here.
      static_assert(kSwitchedOnSleeps == 3 && kSwitchedOnSleepS == 60, "the words below");
      return "switched on, not heard by the server yet: a minute, 2 more";
  }
  return "?";
}

void encode(const Payload& p, std::uint8_t out[kPayloadBytes]) {
  for (std::size_t i = 0; i < kPayloadBytes; ++i) out[i] = 0;
  out[0] = static_cast<std::uint8_t>(p.what);
  out[1] = static_cast<std::uint8_t>(p.wake);
  out[2] = static_cast<std::uint8_t>(p.band);
  out[3] = p.flags;
  put32(out + 4, p.interval_s);
  out[8] = static_cast<std::uint8_t>(p.median_mv);
  out[9] = static_cast<std::uint8_t>(p.median_mv >> 8);
  out[10] = static_cast<std::uint8_t>(static_cast<std::uint16_t>(p.mean_ma));
  out[11] = static_cast<std::uint8_t>(static_cast<std::uint16_t>(p.mean_ma) >> 8);
  put32(out + 12, p.at_epoch);
  put32(out + 16, p.at_ms);
  put32(out + 20, p.awake_s);
  out[24] = p.attention;
  out[25] = p.spurious;
  out[26] = p.faults;
  out[27] = static_cast<std::uint8_t>(p.refusal);
  put32(out + 28, p.wakes);
  put32(out + 32, p.every_s);
}

bool decode(const update::Entry& e, Payload* out) {
  if (e.kind != update::kind::kDutyCycle || out == nullptr) return false;
  if (e.size < kPayloadBytes && e.size != kPayloadBytesV1) return false;
  if (e.payload[0] > static_cast<std::uint8_t>(Wrote::kSwitchedOn)) return false;
  if (e.payload[1] >= static_cast<std::uint8_t>(Wake::kCount)) return false;
  if (e.payload[2] >= static_cast<std::uint8_t>(power::Band::kCount)) return false;
  if (e.payload[27] > static_cast<std::uint8_t>(SleepRefusal::kSleeperRefused)) return false;
  out->what = static_cast<Wrote>(e.payload[0]);
  out->wake = static_cast<Wake>(e.payload[1]);
  out->band = static_cast<power::Band>(e.payload[2]);
  out->flags = e.payload[3];
  out->interval_s = get32(e.payload + 4);
  out->median_mv = static_cast<std::uint16_t>(e.payload[8] | (e.payload[9] << 8));
  out->mean_ma = static_cast<std::int16_t>(
      static_cast<std::uint16_t>(e.payload[10] | (e.payload[11] << 8)));
  out->at_epoch = get32(e.payload + 12);
  out->at_ms = get32(e.payload + 16);
  out->awake_s = get32(e.payload + 20);
  out->attention = e.payload[24];
  out->spurious = e.payload[25];
  out->faults = e.payload[26];
  out->refusal = static_cast<SleepRefusal>(e.payload[27]);
  out->wakes = get32(e.payload + 28);
  out->every_s = e.size >= kPayloadBytes ? get32(e.payload + 32) : out->interval_s;
  return true;
}

Sleep::Sleep(interfaces::Sleeper& sleeper, board::RadioPins& pins, link::client::Client& radio,
             uplink::UplinkPolicy& uplink, WakeReason& wake, WakeProgress& progress,
             interfaces::Clock& clock,
             interfaces::WallClock& wall, update::RadioUpdate* update, update::SelfUpdate* self,
             update::Journal* journal)
    : sleeper_(sleeper),
      pins_(pins),
      radio_(radio),
      uplink_(uplink),
      wake_(wake),
      progress_(progress),
      clock_(clock),
      wall_(wall),
      update_(update),
      self_(self),
      journal_(journal) {}

SleepRefusal Sleep::wouldRefuse() const {
  if (update_ != nullptr && update_->active()) return SleepRefusal::kUpdateRunning;
  if (self_ != nullptr && self_->writing()) return SleepRefusal::kTransferOpen;
  if (self_ != nullptr && self_->onTrial()) return SleepRefusal::kOnTrial;
  return SleepRefusal::kNone;
}

bool Sleep::worthALine(const power::Decision& d, const SleepResult& r, bool by_hand) const {
  if (r.refusal != SleepRefusal::kNone) return true;
  if (by_hand) return true;  // somebody did something: that is always news
  if (d.changed) return true;                      // the band, and the interval with it
  if (d.fault_doublings != 0) return true;         // the interval was lengthened by a fault
  const WakeInfo& w = wake_.info();
  if (w.line_just_disarmed || w.line_rearmed) return true;
  if (w.wake == Wake::kCrash || w.wake == Wake::kWatchdog) return true;
  if (!wake_.recordSurvived()) return true;        // the first sleep after a power cut
  return false;
}

void Sleep::journal(Wrote what, const SleepResult& r, const power::Decision& d, bool by_hand) {
  if (journal_ == nullptr) return;
  const WakeInfo& w = wake_.info();
  Payload p{};
  p.what = what;
  p.wake = w.wake;
  p.band = d.band;
  p.flags = static_cast<std::uint8_t>(
      (d.changed ? kFlagBandChanged : 0) | (d.overridden ? kFlagOverridden : 0) |
      (r.radio_line_armed ? kFlagLineArmed : 0) | (d.charging ? kFlagCharging : 0) |
      (r.notice_sent ? kFlagNoticeSent : 0) | (by_hand ? kFlagByHand : 0) |
      (d.being_built ? kFlagBeingBuilt : 0));
  if (d.interval_seconds != r.interval_s) p.flags |= kFlagIntervalChanged;
  p.interval_s = r.seconds;
  p.every_s = r.interval_s;
  p.median_mv = d.median_mv;
  p.mean_ma = d.current_known ? d.mean_ma : 0;
  interfaces::WallTime now{};
  p.at_epoch = wall_.now(&now) ? now.epoch : 0;
  p.at_ms = static_cast<std::uint32_t>(clock_.nowMs());
  p.awake_s = r.awake_s;
  p.attention = w.attention.reason;
  p.spurious = cap8(w.spurious_in_window);
  p.faults = cap8(w.faults_in_a_row);
  p.refusal = r.refusal;
  p.wakes = w.wakes;
  std::uint8_t bytes[kPayloadBytes];
  encode(p, bytes);
  (void)journal_->append(update::kind::kDutyCycle, bytes, kPayloadBytes);
}

void Sleep::journalUnanswered() {
  const uplink::Unanswered* none = uplink_.unanswered();
  if (none == nullptr || unanswered_said_) return;
  unanswered_said_ = true;
  if (journal_ == nullptr) return;
  interfaces::WallTime now{};
  const std::uint32_t at_epoch = wall_.now(&now) ? now.epoch : 0;
  const uplink::ModemCalls* calls = uplink_.calls();
  std::uint8_t bytes[kUnansweredPayloadBytes];
  encodeUnanswered(*none, calls != nullptr && calls->wokeFromSleep(), wake_.info().wakes, at_epoch,
                   bytes);
  (void)journal_->append(update::kind::kModemUnanswered, bytes, kUnansweredPayloadBytes);
}

// -- the boot that only puts the modem down (task p25-03, core/cycle/modem_put_down.h) ----------

bool Sleep::restartsToPutDown() const {
  // The restart is the guard's to give; a sleep with no guard has none and sleeps as it did.
  return guard_ != nullptr && uplink_.unanswered() != nullptr && wake_.mayRestartToPutDown();
}

void Sleep::journalPutDownLost() {
  if (journal_ == nullptr) return;
  PutDownPayload p{};
  p.how = PutDownHow::kLost;
  p.wakes = wake_.info().wakes;
  std::uint8_t bytes[kPutDownPayloadBytes];
  encodePutDown(p, bytes);
  (void)journal_->append(update::kind::kModemPutDown, bytes, kPutDownPayloadBytes);
}

// -- a modem left awake by its line, remembered (task p26-03) --------------------------------------

void Sleep::modemDown() {
  // What the sleep before left: the rule cannot read the retained record, and a wake from deep
  // sleep that never started the library does nothing for its modem unless it is told (row 7).
  if (wake_.modemLeftAwake()) uplink_.modemWasLeftAwake();
  uplink_.takeDown();
  // The one thing that takes the word back: a take-down the modem answered.
  const uplink::ModemCalls* calls = uplink_.calls();
  if (calls == nullptr || !calls->downAnswered()) return;
  if (!wake_.modemWentDownByAsking() || journal_ == nullptr) return;
  LeftAwakePayload p{};
  p.what = LeftAwake::kDown;
  p.way = calls->lastWayDown();
  p.wakes = wake_.info().wakes;
  std::uint8_t bytes[kLeftAwakePayloadBytes];
  encodeLeftAwake(p, bytes);
  (void)journal_->append(update::kind::kModemLeftAwake, bytes, kLeftAwakePayloadBytes);
}

void Sleep::rememberAModemLeftAwake() {
  // This boot is going to sleep - not to the restart of row 4 - and its line was pulsed: by a
  // call that was not answered where there was no restart to take (row 5), or because the modem
  // must not be asked (row 6). Nothing was asked after the pulse, so the modem is awake.
  const uplink::ModemCalls* calls = uplink_.calls();
  if (calls == nullptr || calls->linePulses() == 0 || calls->downAnswered()) return;
  if (!wake_.modemGoesToSleepAwake() || journal_ == nullptr) return;  // said once
  const uplink::Unanswered* none = uplink_.unanswered();
  LeftAwakePayload p{};
  p.what = LeftAwake::kLeft;
  p.way = none != nullptr ? uplink::WayDown::kLineAlready : uplink::WayDown::kByLine;
  p.call = none != nullptr ? uplink::callNumber(none->call) : uplink::kCallNone;
  p.wakes = wake_.info().wakes;
  std::uint8_t bytes[kLeftAwakePayloadBytes];
  encodeLeftAwake(p, bytes);
  (void)journal_->append(update::kind::kModemLeftAwake, bytes, kLeftAwakePayloadBytes);
}

SleepResult Sleep::putDown() {
  SleepResult r{};
  const std::uint32_t owed_s = wake_.lastSleepAskedS();
  const bool arm_radio_line = wake_.putDownArmsLine();
  r.interval_s = owed_s;
  r.radio_line_armed = arm_radio_line;

  // 1. The modem, by a call. This boot is not a wake from deep sleep and has not started the
  // library, so the way down is *start it and ask* (core/uplink/modem_calls.h, row 3): two calls
  // through the door and nothing else. Where one of them is not answered the door has the line
  // pulsed before it returns, and that is all that is left to do: this boot never restarts.
  // An answer takes back the word a sleep with the modem awake left (task p26-03).
  modemDown();
  const uplink::Unanswered* none = uplink_.unanswered();

  // 2. What was left of the sleep the wake before had decided: its seconds less this boot's, to
  // the nearest second as `dueIn()` counts a wake's. A wake's sleep that had no timer - the
  // radio's line alone - has none here either; and where this boot outlasted the whole sleep,
  // one second, so that the timer is what ends it.
  const std::uint64_t took_s = (clock_.nowMs() + 500u) / 1000u;
  std::uint32_t seconds = 0;
  if (owed_s != 0) seconds = owed_s > took_s ? owed_s - static_cast<std::uint32_t>(took_s) : 1;
  if (seconds == 0 && !arm_radio_line) seconds = kSleepAtLeastS;  // a record that owed nothing
  r.seconds = seconds;
  r.awake_s = static_cast<std::uint32_t>(clock_.nowMs() / 1000u);

  // 3. The one line this boot leaves.
  if (journal_ != nullptr) {
    PutDownPayload p{};
    p.how = none != nullptr ? PutDownHow::kNotAnswered : PutDownHow::kAsked;
    p.call = none != nullptr ? uplink::callNumber(none->call) : uplink::kCallNone;
    p.took_s = took_s > 0xFFFFu ? static_cast<std::uint16_t>(0xFFFFu)
                                : static_cast<std::uint16_t>(took_s);
    p.wakes = wake_.info().wakes;
    p.owed_s = owed_s;
    p.slept_s = seconds;
    std::uint8_t bytes[kPutDownPayloadBytes];
    encodePutDown(p, bytes);
    (void)journal_->append(update::kind::kModemPutDown, bytes, kPutDownPayloadBytes);
    r.journalled = true;
  }
  // ... and where it was not answered, this sleep has the modem awake, and that is remembered
  // for the wakes after it (task p26-03; the table's row 5).
  rememberAModemLeftAwake();

  // 4. The pads, the seconds for the wake on the other side to read, the chip's watchdog off,
  // and the sleep - a wake's own steps 5 to 7. The wake's entry and the record of where a wake
  // was are not touched: they are the wake's.
  r.pins_held = pins_.holdForSleep(arm_radio_line);
  wake_.putDownSleeping(seconds);
  (void)lastStep(seconds, arm_radio_line, &r);
  last_ = r;
  return r;
}

bool Sleep::lastStep(std::uint32_t seconds, bool arm_radio_line, SleepResult* r) {
  interfaces::SleepPlan plan{};
  plan.seconds = seconds;
  plan.radio_line = arm_radio_line;
  // **The chip's own watchdog off, as the last thing before the call that sleeps** (task
  // p24-04, core/cycle/chip_watchdog.h). It was in force through everything before this - the
  // radio's answers, the modem's way down, the pads - which is where 27 December's wake stopped;
  // and it must never end a sleep. The boot on the other side arms it again.
  if (guard_ != nullptr) guard_->aboutToSleep();
  if (sleeper_.sleep(plan)) return true;
  // Still awake after all: the chip's watchdog in force again, before anything else.
  if (guard_ != nullptr) guard_->sleepRefused();
  // The call that does not return, returned. The pads are still held, so put them back before
  // anything else drives one.
  (void)pins_.releaseHolds();
  r->pins_held = false;
  r->refusal = SleepRefusal::kSleeperRefused;
  return false;
}

std::uint32_t Sleep::dueIn(std::uint32_t interval_s) const {
  // The clock starts at zero at every wake from deep sleep (interfaces/clock.h), so what it says
  // is how long ago this wake began. To the nearest second and not down to it, so that the half
  // seconds do not add up in one direction over a week of wakes.
  const std::uint64_t awake_s = (clock_.nowMs() + 500u) / 1000u;
  if (interval_s <= awake_s + kSleepAtLeastS) return kSleepAtLeastS;
  return interval_s - static_cast<std::uint32_t>(awake_s);
}

SleepResult Sleep::go(const power::Decision& decision, bool arm_radio_line, bool by_hand) {
  return sleepFor(decision.interval_seconds, decision, arm_radio_line, by_hand,
                  !by_hand && keepsBeat(decision));
}

SleepResult Sleep::goFor(std::uint32_t seconds, const power::Decision& decision,
                         bool arm_radio_line, bool by_hand) {
  return sleepFor(seconds, decision, arm_radio_line, by_hand, false);
}

SleepResult Sleep::goEvery(std::uint32_t interval_s, const power::Decision& decision,
                           bool arm_radio_line) {
  return sleepFor(interval_s, decision, arm_radio_line, false, true);
}

SleepResult Sleep::goSwitchedOn(std::uint32_t seconds, const power::Decision& decision,
                                bool arm_radio_line) {
  return sleepFor(seconds, decision, arm_radio_line, false, false, true);
}

SleepResult Sleep::sleepFor(std::uint32_t seconds, const power::Decision& decision,
                            bool arm_radio_line, bool by_hand, bool beat, bool switched_on) {
  const std::uint32_t interval_s = seconds;
  if (beat) seconds = dueIn(interval_s);
  SleepResult r{};
  r.seconds = seconds;
  r.interval_s = interval_s;
  r.radio_line_armed = arm_radio_line;
  r.band = decision.band;
  r.awake_s = static_cast<std::uint32_t>(clock_.nowMs() / 1000u);

  if (seconds == 0 && !arm_radio_line) r.refusal = SleepRefusal::kNoSeconds;
  if (r.refusal == SleepRefusal::kNone) r.refusal = wouldRefuse();
  if (r.refusal != SleepRefusal::kNone) {
    journal(Wrote::kRefused, r, decision, by_hand);
    r.journalled = journal_ != nullptr;
    last_ = r;
    return r;
  }

  // 1. The journal, when there is news. A line about the disarm is its own entry, so that "the
  // radio's line stopped being a wake source" can be found in flash without reading a sleep.
  const WakeInfo& w = wake_.info();
  if (w.line_just_disarmed) journal(Wrote::kLineDisarmed, r, decision, by_hand);
  if (w.line_rearmed) journal(Wrote::kLineArmed, r, decision, by_hand);
  if (switched_on && wake_.takeSwitchedOnSleep() + 1 == kSwitchedOnSleeps &&
      seconds == kSwitchedOnSleepS) {
    journal(Wrote::kSwitchedOn, r, decision, by_hand);
  }

  // 2. **The radio's clock, written down** (task p14-06), after the agent's state was saved at
  // the end of step 8 and before SLEEP_NOTICE, which §8 makes the last request. The radio never
  // sleeps, so its `uptime_s` now and its `uptime_s` at the next boot are the two ends of the
  // time this board was away - the one measure that works for a wake on the radio's line, a
  // reset or a crash, and not only for the timer (`core/cycle/wake_reason.h`).
  //
  // The reading is cleared first and written only if the radio answers, so that a radio that
  // said nothing leaves **none**: a stale reading paired with a fresh state would measure from
  // the wrong moment, and the one rule here is *never more than really passed*. The same is true
  // of a wake that is reset or crashes before this line - it leaves what the agent's `saveState`
  // cleared, which is nothing.
  wake_.forgetRadioReading();
  if (radio_.session().up) {
    const std::uint32_t nonce = r.awake_s ^ radio_.session().boot_id;
    const link::client::Answer<link::PingResponse> ping = radio_.ping(nonce);
    if (ping.ok() && ping.message.nonce == nonce) {
      wake_.noteRadioBeforeSleep(radio_.session().boot_id, ping.message.uptime_s);
    }
  }

  // 3. SLEEP_NOTICE, as the last request (§8). A link that is down or a radio that does not
  // advertise ATTENTION is not a reason to stay awake: the notice is a courtesy to the radio's
  // own event-sending, and the refusal is recorded and printed.
  interfaces::WallTime now{};
  if (wall_.now(&now)) r.epoch = now.epoch + seconds;
  const link::client::Answer<link::StatusOnly> notice = radio_.sleepNotice(seconds);
  r.notice_fault = notice.fault;
  r.notice_sent = notice.ok();

  if (worthALine(decision, r, by_hand)) {
    journal(Wrote::kSleeping, r, decision, by_hand);
    r.journalled = journal_ != nullptr;
  }

  // 4. The modem down, on the way out of every wake - **and by a way that always returns** (task
  // p24-01). On 27 December 2026 this line was a call into the modem's library with no deadline,
  // made after that library had timed a dial out, and it never came back: the unit stayed awake
  // for forty-six hours. core/uplink/modem_calls.h decides the way now (`wayDown`): the modem's own
  // answer where the library may still be asked; its reset line where that call is not answered;
  // nothing more where an earlier call of this boot was not and the line has been pulsed already;
  // and at a boot that is not a wake from deep sleep and never started the library - the modem is
  // not reset with the chip - the library started and asked (task p25-03), or the line where the
  // wake said the modem must not be asked. Every row and why: core/uplink/modem_calls.h.
  //
  // **And a wake whose sleep before left the modem awake by its line asks whatever kept it from
  // the modem** (task p26-03, row 7): the band, the backoff, a step that did not run. The
  // library is started for the take-down and for nothing else of this wake.
  modemDown();
  // ... and what the journal keeps of a call that was not answered, the take-down's included:
  // which call, in which wake, that the modem was reset by its line. Once a boot.
  journalUnanswered();

  // 4b. **And where a call was not answered, a restart instead of the sleep** (task p25-03,
  // core/cycle/modem_put_down.h). The line leaves the modem awake - 8 mA for the whole sleep, on
  // the unit in service - and the library cannot be asked again in this boot. In the next it
  // can: so this wake's record is written as step 6 below writes it, with the seconds its sleep
  // would have asked for, the record says a boot is owed, and the board restarts. That boot
  // starts the library, asks the take-down and sleeps what is left of these seconds
  // (`putDown()`). The pads are not held: this is a restart like any other this firmware asks
  // for, and the boot after puts them safe as every boot does. The bound and the chip's watchdog
  // stay in force across it.
  if (restartsToPutDown()) {
    if (beat) r.seconds = seconds = dueIn(interval_s);
    wake_.endingInSleep(r.awake_s, seconds);
    progress_.reachedSleep();
    wake_.restartingToPutDown(arm_radio_line);
    r.put_down_restart = true;
    last_ = r;
    guard_->restartToPutDown();
    // On a board that did not return. On the host it does, and the wake is over all the same.
    return r;
  }

  // 4c. **This boot sleeps, and its line was pulsed: the modem is awake through the sleep**
  // (task p26-03; rows 5 and 6). Written down for the wakes after it, which ask until one
  // take-down is answered.
  rememberAModemLeftAwake();

  // 5. The pins safe, and then held (§2 rules 1 and 5), with the radio's line given the chip's
  // pull-up when it is to wake us.
  r.pins_held = pins_.holdForSleep(arm_radio_line);

  // What the steps above took is the wake's too, and the modem's way down is seconds: the timer is
  // asked for what is left of the interval **now**. The radio and the journal were told the figure
  // of a moment ago, which is that much longer.
  if (beat) r.seconds = seconds = dueIn(interval_s);

  // 6. The wake's duration into its entry, **the seconds the timer is being asked for** for the
  // boot on the other side to read (task p10-01: the one measure of a sleep this board has, since
  // `esp_timer` starts again at zero), and then sleep. The record is stored *before* the sleep
  // because after it there is no "after": the next statement runs in a new boot.
  wake_.endingInSleep(r.awake_s, seconds);
  // **And that this wake has nothing to say to the boot after it** (task p15-06). Written here,
  // beside the entry's duration and for the same reason: after the next statement there is no
  // "after". A record that does not say this is a wake that was ended, and the boot after reads
  // out what it was in the middle of.
  progress_.reachedSleep();

  // 7. The watchdog off and the one call that sleeps: `lastStep()`.
  if (!lastStep(seconds, arm_radio_line, &r)) {
    // It did not sleep after all, so the word above is taken back: the bound is what will end
    // this wake, and the boot after it should read where it got to.
    progress_.sleepRefused();
  }
  last_ = r;
  return r;
}

}  // namespace cycle
}  // namespace core
