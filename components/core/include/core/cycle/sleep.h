// Going to sleep: **the one way out of a wake** (task p3-04; docs/ARCHITECTURE.md §10). Nothing
// else in this firmware calls `interfaces::Sleeper::sleep()`, and a host test greps for it.
//
// The order, and why each step is where it is:
//
//   1. **the journal**, when the sleep is worth a line (see *What is written down* below).
//   2. **`SLEEP_NOTICE`, as the last request** (`spec/LINK-PROTOCOL.md` §8): "The Walter sends it
//      as its last request before sleeping. From then until the next valid request arrives, the
//      RAK believes the Walter is asleep (`STATUS` flag bit 2): it sends **no** events except
//      `EV_BOOT` and `EV_ATTENTION`." It carries the seconds we expect to be away, so the radio
//      knows when to stop expecting us. Last, because every request after it would tell the
//      radio we are back.
//   3. **the modem down.** `UplinkPolicy::takeDown()` - always safe to call, and this is the way
//      out of every wake, failures included. The library's own `sleep()` is *not* used: it arms
//      the timer and nothing else, so neither the radio's line nor a reset would bring the Walter
//      back, and it gives nothing a chance to hold a pad, write the journal or tell the radio
//      first (`tasks/phase-3/reports/01.md`, *What its `sleep()` does*, and 04's answer).
//   4. **the pins safe, and then held** (§2 rules 1 and 5): `RadioPins::holdForSleep()`, with the
//      radio's line armed when it is to wake us. TX included - pulled up, so the radio's receiver
//      does not see a break for hours.
//   5. **the chip's own watchdog off** (task p24-04): in force through every step above, and
//      never across a sleep.
//   6. **sleep.** On the board this does not return.
//
// **Unless a call into the modem's library was not answered in this boot** (task p25-03,
// core/cycle/modem_put_down.h). The modem was reset by its line then and cannot be asked again
// before a boot, and the pulse leaves it awake. So that wake does steps 1 to 3 and writes its
// record exactly as above, and then **restarts** instead of holding the pads and sleeping; the
// boot after it is `putDown()` below - the library started, the take-down asked, and what was
// left of this sleep slept. Once for one wake: `WakeReason::mayRestartToPutDown()`.
//
// **And where a boot sleeps with the line alone, that is remembered** (task p26-03): the modem is
// awake through that sleep, one bit of the retained record says so, and step 3 of every sleep
// after it has the library started and the take-down asked - in a wake the band or the backoff
// kept from the modem too - until one is answered (core/uplink/modem_calls.h, row 7).
//
// -- when it refuses ----------------------------------------------------------------------------
//
// "If an update of either MCU is mid-step, the step is finished or left at a journalled point
// first." Two of those are refusals here rather than waits, because waiting is the caller's job
// and the caller is the wake cycle:
//
//   the radio's update is running   `RadioUpdate::active()`: it journals before every state it
//                                   enters, so a reset between states is safe - but a step in
//                                   flight is not a journalled point. The caller steps it.
//   a transfer is open              `SelfUpdate::writing()`: the other application slot is open
//                                   for writing.
//   **this firmware is on trial**   and this one is not a nicety. `CONFIG_BOOTLOADER_APP_ROLLBACK_
//                                   ENABLE` is on (sdkconfig.defaults, S-6) and
//                                   `CONFIG_BOOTLOADER_SKIP_VALIDATE_IN_DEEP_SLEEP` is off (its
//                                   own default, and this build does not set it), so **the
//                                   second-stage bootloader runs after a deep-sleep wake** and
//                                   `select_partition_number()` turns every `PENDING_VERIFY`
//                                   slot into `ABORTED`
//                                   (`$IDF_PATH/components/bootloader_support/src/bootloader_utility.c`
//                                   at v5.5.5, the `CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE` block).
//                                   A sleep during a trial is a rollback of the image being
//                                   tried. So: no sleep while on trial - `self confirm`,
//                                   `self reject` or the trial's own three conditions first.
//
// -- what is written down -----------------------------------------------------------------------
//
// Not every sleep. The journal is 1024 entries in one 64 KB partition and it exists so that an
// *update* is never guessed at ("it wraps without ever losing the entries of the update in
// progress", core/update/journal.h); a unit checking in every quarter of an hour writes 96 wakes
// a day, which would wrap the whole log in ten days and push every update and every incident out
// of it. So an *unremarkable* sleep - the same band and the same interval as the last one - is
// recorded in retained storage only, where `wake` reads it from, and the journal gets a line
// when there is news: the band changed, the interval changed, the radio's line was disarmed or
// armed again, the wake was a crash or a watchdog, or the sleep was refused. In steady state
// that is nothing; in a December it is a handful of entries a week, which is the story a person
// wants. Said again in `tasks/phase-3/reports/04.md` under *Deviations*.
#pragma once

#include <cstddef>
#include <cstdint>

#include "core/board/radio_pins.h"
#include "core/cycle/wake_guard.h"
#include "core/cycle/wake_reason.h"
#include "core/link/client/client.h"
#include "core/power/interval_policy.h"
#include "core/update/journal.h"
#include "core/update/radio_update.h"
#include "core/update/self_update.h"
#include "core/uplink/policy.h"
#include "interfaces/clock.h"
#include "interfaces/sleeper.h"
#include "interfaces/wall_clock.h"

namespace core {
namespace cycle {

// Why a sleep did not happen. kNone is the only one that means it did (and on the board, that
// the call never returned).
enum class SleepRefusal : std::uint8_t {
  kNone = 0,
  kNoSeconds,        // neither a time nor a source: a sleep only a reset would end
  kUpdateRunning,    // the radio's update machine has a step in flight
  kTransferOpen,     // the other application slot is open for writing
  kOnTrial,          // this firmware is on trial: a sleep would roll it back (see above)
  kSleeperRefused,   // the chip would not take the plan (the one that does not return, returned)
};

const char* describe(SleepRefusal refusal);

// What a sleep did, for the console and for whoever ran the wake.
struct SleepResult {
  SleepRefusal refusal = SleepRefusal::kNone;
  std::uint32_t seconds = 0;          // what the timer was asked for
  std::uint32_t interval_s = 0;       // from this wake's start to the next one's, on the beat;
                                      // `seconds` for a sleep that is counted from its own start
  bool radio_line_armed = false;
  power::Band band = power::Band::kUnknown;
  bool notice_sent = false;           // SLEEP_NOTICE was answered
  link::client::Fault notice_fault = link::client::Fault::kClosed;
  bool pins_held = false;             // the pads are held in the safe state
  bool journalled = false;
  std::uint32_t awake_s = 0;          // how long this wake lasted
  std::uint32_t epoch = 0;            // when it is expected back, when there is a time of day
  // **This wake did not sleep: it restarted, to put its modem down by a call** (task p25-03).
  // `seconds` is what its sleep would have asked the timer for, and what the boot after sleeps
  // the rest of. On a board the call that says this does not return either.
  bool put_down_restart = false;

  // The call that sleeps was made and taken: on a board, the one answer nobody reads.
  bool slept() const { return refusal == SleepRefusal::kNone && !put_down_restart; }
};

// **A wake keeps its beat** (task p22-01). A wake is due one interval after the wake before it
// *began*, so the sleep is the interval less what this wake has been awake for: slept from the
// wake's end, an hour's interval was 60.5 minutes on the unit in service, and its hourly reading
// stepped over a whole clock hour about every two days. Never under this many seconds, and
// nothing is caught up: a wake that outlasted its interval sleeps the minute, and the beat is
// taken up from the wake after it.
constexpr std::uint32_t kSleepAtLeastS = 60;

// -- the journal entry's payload, 36 bytes ------------------------------------------------------
//
//    0  what        u8   a Wrote
//    1  wake        u8   the Wake this sleep is ending
//    2  band        u8   a power::Band
//    3  flags       u8
//    4  interval_s  u32  what the timer was asked for
//    8  median_mv   u16  the reading behind the band; 0 when there was none
//   10  mean_ma     i16  positive = charging
//   12  at_epoch    u32  0 when there is no time of day
//   16  at_ms       u32  the monotonic ms of this entry, truncated: a gloss, never arithmetic
//   20  awake_s     u32  how long the wake lasted
//   24  attention   u8   §8's reason, when the wake was one
//   25  spurious    u8   spurious line wakes since the last timer wake
//   26  faults      u8   crash or watchdog wakes in a row
//   27  refusal     u8   a SleepRefusal: why it did not sleep
//   28  wakes       u32  wakes counted since the retained record began
//   32  every_s     u32  the interval the sleep was cut from (task p22-01): `interval_s` again
//                        where the two do not differ
constexpr std::size_t kPayloadBytes = 36;
// What every build before task p22-01 wrote. Still read, with `every_s` as `interval_s`, which is
// what such an entry says: those sleeps were the whole interval.
constexpr std::size_t kPayloadBytesV1 = 32;
static_assert(kPayloadBytes <= update::kPayloadMax, "the payload has to fit a journal entry");

enum class Wrote : std::uint8_t {
  kNone = 0,
  kSleeping = 1,      // going to sleep, and why it was worth a line
  kRefused = 2,       // the sleep was refused
  kLineDisarmed = 3,  // the radio's line is not a wake source until the next timer wake
  kLineArmed = 4,     // ...and a timer wake has armed it again
  // The first of the minutes a unit that was switched on sleeps until the server has answered it
  // (task p24-03, core/cycle/wake_reason.h). An entry of its own, as the disarm's is, and once:
  // the ones after it are in the wake's own record.
  kSwitchedOn = 5,
};
const char* describe(Wrote what);

constexpr std::uint8_t kFlagBandChanged = 0x01;
constexpr std::uint8_t kFlagIntervalChanged = 0x02;
constexpr std::uint8_t kFlagOverridden = 0x04;   // `wake.interval` was in force
constexpr std::uint8_t kFlagLineArmed = 0x08;
constexpr std::uint8_t kFlagCharging = 0x10;
constexpr std::uint8_t kFlagNoticeSent = 0x20;   // SLEEP_NOTICE was answered
constexpr std::uint8_t kFlagByHand = 0x40;       // `sleep now` or `sleep <seconds>`
// **The five minutes of a unit being built were in force** (task p21-01,
// `core/power/interval_policy.h`'s `kBeingBuiltWhy`): the unit has a token and its radio's slot
// holds no golden image, so the interval is five minutes rather than the band's. The last bit of
// the byte; the next flag needs one more byte, and the payload has room for it (32 of 48).
constexpr std::uint8_t kFlagBeingBuilt = 0x80;

struct Payload {
  Wrote what = Wrote::kNone;
  Wake wake = Wake::kUnknown;
  power::Band band = power::Band::kUnknown;
  std::uint8_t flags = 0;
  std::uint32_t interval_s = 0;
  std::uint16_t median_mv = 0;
  std::int16_t mean_ma = 0;
  std::uint32_t at_epoch = 0;
  std::uint32_t at_ms = 0;
  std::uint32_t awake_s = 0;
  std::uint8_t attention = 0;
  std::uint8_t spurious = 0;
  std::uint8_t faults = 0;
  SleepRefusal refusal = SleepRefusal::kNone;
  std::uint32_t wakes = 0;
  std::uint32_t every_s = 0;
};

void encode(const Payload& payload, std::uint8_t out[kPayloadBytes]);
bool decode(const update::Entry& entry, Payload* out);  // false unless it is a duty-cycle entry

// -- the object ---------------------------------------------------------------------------------

// Where the wake is (task p15-06, core/cycle/wake_progress.h). **Declared and not included**: a
// Sleep holds a reference to one and nothing here reads it, and that header carries an overload of
// `decode()` of its own - pulling it in would make `decode(entry, nullptr)` ambiguous for every
// reader of this one.
class WakeProgress;

class Sleep {
 public:
  // The update machine, the self-update and the journal are pointers because a build can be
  // without them (no `rakfw` or no `journal` partition: main/ hands over nothing rather than a
  // machine over flash that is not there). Without a journal nothing is written down and the
  // retained wake log is all there is, which `wake` says.
  Sleep(interfaces::Sleeper& sleeper, board::RadioPins& pins, link::client::Client& radio,
        uplink::UplinkPolicy& uplink, WakeReason& wake, WakeProgress& progress,
        interfaces::Clock& clock,
        interfaces::WallClock& wall, update::RadioUpdate* update = nullptr,
        update::SelfUpdate* self = nullptr, update::Journal* journal = nullptr);

  // The guard whose chip watchdog is switched off as the last thing before the call that sleeps
  // (task p24-04, `WakeGuard::aboutToSleep`). nullptr - the default - is a sleep with none.
  void guardedBy(WakeGuard* guard) { guard_ = guard; }

  // Go to sleep for `seconds`, with the radio's line armed when `arm_radio_line` says so, in the
  // band `decision` settled on. **On the board this does not return.** `by_hand` marks a
  // person's `sleep now` in the journal.
  //
  // The sleep is what is left of the decision's interval (kSleepAtLeastS above) where the
  // decision keeps the beat, and the whole interval where it does not or a person asked.
  SleepResult go(const power::Decision& decision, bool arm_radio_line, bool by_hand = false);
  // The same, for a number of seconds somebody else chose: the band is read but its interval is
  // not. `by_hand` is true for a person's `sleep <seconds>` and **false for the wake cycle's own
  // shortened interval** (task p3-05, step 10: a download that is half done in `plenty`), which
  // is not a person doing something and must not be journalled as one.
  SleepResult goFor(std::uint32_t seconds, const power::Decision& decision, bool arm_radio_line,
                    bool by_hand = true);

  // For an interval somebody else chose - the one the server accepted, where it is longer than the
  // decision's - counted from this wake's start as `go()` counts the decision's own.
  SleepResult goEvery(std::uint32_t interval_s, const power::Decision& decision,
                      bool arm_radio_line);

  // One of the sleeps of a unit that was switched on and has not been answered (task p24-03):
  // from the wake's end, nobody's hand, and it is counted down here - where the sleep is really
  // begun, so that one that was refused is not spent.
  SleepResult goSwitchedOn(std::uint32_t seconds, const power::Decision& decision,
                           bool arm_radio_line);

  // **The boot that only puts the modem down** (task p25-03, core/cycle/modem_put_down.h): the
  // library started and the take-down asked - `UplinkPolicy::takeDown()`, whose way in such a
  // boot is exactly that - one line in the journal, the pads held, and the sleep the wake before
  // had decided, less what this boot took. It tells the radio nothing, writes no wake's record
  // and never restarts. **On the board this does not return.**
  SleepResult putDown();
  // ... and the line for one that did not reach its sleep, written by the wake after it.
  void journalPutDownLost();

  // Whether a sleep this decision chose is counted from the wake's start. Two are not, and are
  // the whole interval from the wake's end: a **fault's doubled** interval, which is time given to
  // something that keeps going wrong, and the **five minutes of a unit being built**, which are
  // the pause between two wakes that may each be most of an hour's flashing.
  static bool keepsBeat(const power::Decision& decision) {
    return decision.fault_doublings == 0 && !decision.being_built;
  }
  // The sleep that would put the next wake `interval_s` after this one began, if it started now.
  std::uint32_t dueIn(std::uint32_t interval_s) const;

  // Whether a sleep would be refused now, without doing anything about it: what `status` and the
  // wake cycle ask before they start one.
  SleepRefusal wouldRefuse() const;

  const SleepResult& last() const { return last_; }

 private:
  // `beat` : `seconds` is an interval from this wake's start, and not a sleep from now.
  SleepResult sleepFor(std::uint32_t seconds, const power::Decision& decision,
                       bool arm_radio_line, bool by_hand, bool beat, bool switched_on = false);
  void journal(Wrote what, const SleepResult& r, const power::Decision& d, bool by_hand);
  // A modem call of this boot that was not answered, into the journal, once (task p24-01,
  // core/cycle/modem_unanswered.h).
  void journalUnanswered();
  // Whether this sleep is put off by the restart above: a call of this boot was not answered,
  // and the record allows one.
  // The last step of every way into a sleep, and the one line of this firmware that calls the
  // sleeper: the chip's watchdog off, the sleep, and - where that call came back - the watchdog
  // on again and the pads released. True where the unit slept.
  bool lastStep(std::uint32_t seconds, bool arm_radio_line, SleepResult* r);
  bool restartsToPutDown() const;
  // **The modem down, and what is remembered of it** (task p26-03, core/cycle/modem_put_down.h):
  // the rule is told what the retained record says of the sleep before, the take-down is made,
  // and a take-down the modem answered takes the word back and says so in the journal.
  void modemDown();
  // ... and where this boot goes to sleep with the line alone, the word is written, and the
  // journal's line with it - once, however many sleeps it lasts.
  void rememberAModemLeftAwake();
  bool worthALine(const power::Decision& d, const SleepResult& r, bool by_hand) const;

  interfaces::Sleeper& sleeper_;
  board::RadioPins& pins_;
  link::client::Client& radio_;
  uplink::UplinkPolicy& uplink_;
  WakeReason& wake_;
  WakeProgress& progress_;
  interfaces::Clock& clock_;
  interfaces::WallClock& wall_;
  update::RadioUpdate* update_ = nullptr;
  update::SelfUpdate* self_ = nullptr;
  update::Journal* journal_ = nullptr;
  WakeGuard* guard_ = nullptr;
  SleepResult last_{};
  bool unanswered_said_ = false;
};

}  // namespace cycle
}  // namespace core
