// What a wake *means*, worked out before anything is done about it (task p3-04;
// docs/ARCHITECTURE.md §10). The chip says "the timer", "a pin", "a panic"; this says "the
// check-in", "the radio wants us for reason 4", "a chattering line", "a person with a cable",
// "we power-cycled and reset the radio with us".
//
//   timer            the check-in.
//   the radio's line a start bit on WALTER_RX woke us (§8: the radio sends 0x00 0x00, waits
//                    300 ms, then the event every 1000 ms, ten times, "and a Walter coming out of
//                    deep sleep needs a few hundred milliseconds before its UART listens, which
//                    is why the event is repeated and why losing the first ones is expected").
//                    So the line is listened to for the *whole* repeat window; a valid
//                    EV_ATTENTION gives the wake its reason, and nothing valid inside the window
//                    is a **spurious wake**, counted. Spurious wakes are rate-limited: after
//                    kSpuriousPerWindow of them the line is disarmed as a wake source until the
//                    next timer wake, and that is said in the journal and by `wake`. A
//                    chattering line - a loose UART, a radio being flashed, a scanner talking to
//                    nobody - must not be able to keep the Walter awake.
//   USB              a person. This board cannot *wake* on a cable (see below), so this is a
//                    boot that found a host: stay awake while it is there, plus a grace period.
//   power-on, reset  our own power-up glitches GPIO1-14 low for about 60 us and that reaches
//                    nRESET (docs/ARCHITECTURE.md §2 rule 5), so the radio was reset with us and
//                    is still booting: it is not to be judged yet. The supervisor already knows
//                    this (core/supervisor/supervisor.h, Silence::kJustWoke) and this says the
//                    same thing to whoever runs the wake.
//   a crash, a
//   watchdog         noted, and counted: faults in a row **lengthen** the next sleep rather than
//                    shortening it (core/power/interval_policy.h, kMaxFaultDoublings).
//
// **USB is not a wake source on this board.** `esp_sleep_enable_usb_wakeup()` answers
// `ESP_ERR_NOT_SUPPORTED` on the ESP32-S3 - `sleep_modes.c` guards it on `SOC_PM_SUPPORT_USB_WAKEUP`
// and `components/soc/esp32s3/include/soc/soc_caps.h` does not define it - and the one USB wake
// ESP-IDF has is light sleep's anyway (`esp_sleep.h`: `ESP_SLEEP_WAKEUP_USB`, "light sleep
// only"). So the rule is: **a person presses reset, and a boot that finds a USB host stays
// awake.** docs/bench.md §15 and tasks/phase-3/reports/04.md say it where a person will look.
//
// What crosses the sleep is one record in `interfaces::RetainedSlot::kDutyCycle` - the last ten
// wakes with their reasons and durations, the spurious count, the disarm, the faults in a row,
// and the band `core/power/interval_policy.h` was last in (that policy is a pure function and
// keeps nothing itself). A power cut clears it, and `recordSurvived()` says so.
//
// Logic: no ESP-IDF include, no heap, every loop bounded.
#pragma once

#include <cstddef>
#include <cstdint>

#include "core/health/health.h"
#include "core/link/codec/wire.h"
#include "core/power/interval_policy.h"
#include "interfaces/clock.h"
#include "interfaces/retained.h"
#include "interfaces/sleeper.h"

namespace core {
namespace cycle {

enum class Wake : std::uint8_t {
  kUnknown = 0,
  kTimer = 1,      // the sleep timer: the check-in
  kAttention = 2,  // the radio's line, and a valid EV_ATTENTION inside the repeat window
  kSpurious = 3,   // the radio's line, and nothing valid inside it
  kUsb = 4,        // a boot that found a USB host: a person
  kPowerOn = 5,    // a power cut or the first power-up - and the glitch reset the radio with us
  kReset = 6,      // the module's reset pin, or a restart somebody asked for
  kCrash = 7,      // a panic, an assertion, a brownout
  kWatchdog = 8,   // a watchdog: the chip's, or this firmware's own bound on a wake
  kCount,
};

const char* name(Wake wake);
const char* describe(Wake wake);  // one line, for `wake` and the boot
struct WakeInfo;
// The same line for the wake in hand, which has words of its own where the watchdog was the
// chip's (task p24-04): *the chip's watchdog: nothing of this firmware answered*.
const char* describe(const WakeInfo& info);
// Those words, for the journal's line and the console's.
constexpr const char kChipWatchdogWords[] = "the chip's watchdog: nothing of this firmware answered";

// §8: the event is sent 300 ms after the zeros and then every kAttentionRepeatMs, kAttentionRepeats
// times - so the last of them is 300 + 9 * 1000 ms after the line first moved. The window is that
// plus a second's room, because the 300 ms is measured by the radio's clock and not ours.
constexpr std::uint32_t kAttentionWindowMs =
    300 + link::kAttentionRepeats * link::kAttentionRepeatMs;
static_assert(kAttentionWindowMs >=
                  300 + (link::kAttentionRepeats - 1) * link::kAttentionRepeatMs,
              "the window has to outlast the last repeat");

// How often the port is looked at inside that window. 50 ms: a frame is 115200 baud and a few
// tens of bytes, so nothing is missed, and 11 s of waiting is 220 reads and not 220 000.
constexpr std::uint32_t kAttentionPollMs = 50;

// How many spurious line wakes before the line is disarmed. Three. The window is "until the next
// timer wake", which is what the task asks for and the only window a Walter can measure - it has
// no clock it can trust across a deep sleep (interfaces/clock.h). With the shortest interval
// (core/power/interval_policy.h, kPlentyMinutes = 15) that is three in a quarter of an hour at
// worst, each costing the attention window and nothing else; with a longer interval it is three
// a day. A PLACEHOLDER in the same sense as the intervals: it is the interval table that makes
// it a rate.
constexpr std::uint8_t kSpuriousPerWindow = 3;

// How many wakes are remembered, with their reasons and durations: what `wake` prints. Ten, as
// the task asks. Ten bytes each, inside one retained record.
constexpr std::size_t kWakesRemembered = 10;

// The ceiling `owed_s` is clamped to (task p13-02), said once so that the console and the tests
// can name it.
constexpr std::uint32_t kOwedAtMostS = 0xFFFFu;

// **The deep-sleep timer's own error**, as a percentage, taken off the seconds the last sleep
// asked for before `timeAwayMs()` believes any of it (task p10-01). The rule that figure is
// measured under is the agent library's: *never more than really passed* (the exit-node
// firmware's task p1.10-42, `mm::AgentLoop::restore`'s `awayMs`), and the clock a deep sleep is
// timed by is not one this firmware can check afterwards.
//
// What the documents say, read in the build image at v5.5.5:
//
//   * **the source is the internal RC oscillator.**
//     `$IDF_PATH/components/esp_hw_support/port/esp32s3/Kconfig.rtc` has `choice RTC_CLK_SRC`
//     with `default RTC_CLK_SRC_INT_RC`, "Internal 136 kHz RC oscillator", and
//     `sdkconfig.defaults` sets no `CONFIG_RTC_CLK_SRC_*` - so this build takes that default.
//   * **it is calibrated against the main crystal at every boot**, over
//     `CONFIG_RTC_CLK_CAL_CYCLES` cycles - 1024 for that source (the same file) - so what is
//     left is not the oscillator's absolute tolerance but its drift between that calibration and
//     the wake.
//   * **what moves it is temperature.** "The frequency stability of this clock source is
//     affected by temperature fluctuations, so time may drift in both Deep-sleep and Light-sleep
//     modes" (`$IDF_PATH/docs/en/api-reference/system/system_time.rst`, *RTC Timer Clock
//     Sources*). **No tolerance is published for it**: the only figure on that page is the
//     high-resolution timer's APB source, "a frequency deviation of less than ±10 ppm", and that
//     is a different clock which a sleep does not use.
//
// So the figure is not read off a document; what a document settles is the *direction*. Believing
// less than was slept leaves a sliver of a wait owed for one more wake; believing more calls a
// server back before the wait it asked for. **Ten per cent** is the bound taken - an order of
// magnitude above any plausible temperature coefficient of an RC oscillator over one interval -
// and it costs nothing against the waits this exists for: a 30 s to 120 s backoff is spent whole
// by 90 % of the shortest interval this firmware sleeps (`core/power/interval_policy.h`,
// kPlentyMinutes = 15, so 810 s of a 900 s sleep).
constexpr std::uint32_t kTimerErrorPercent = 10;
static_assert(kTimerErrorPercent < 100, "the believed part of a sleep has to be positive");

// **The radio's own clock error**, in parts per million, taken off a span measured by its
// `uptime_s` (task p14-06). The radio never sleeps and counts its own seconds, so the difference
// between the `uptime_s` written down before a sleep and the one read after it is how long this
// board was away - for *every* kind of wake, not only the timer's, which is the whole point.
//
// Where the figure comes from, read rather than remembered:
//
//   * **what counts the seconds.** The repeater firmware answers PING and STATUS with
//     `millis() / 1000` (`src/roles/repeater/link/BoardLink.cpp`, `uptimeSeconds()`, read in the
//     sibling clone at fb2b988). On the RAK4631's nRF52840 that is the Arduino core's tick,
//     which the RTC peripheral drives from LFCLK.
//   * **how good LFCLK is.** Nordic's nRF52840 Product Specification, *Clock control*: the LFRC
//     is a "32.768 kHz +/-500 ppm RC oscillator", and the crystal (LFXO) is what a design uses
//     "when better than +/- 500 ppm accuracy is required". So **500 ppm bounds either source**,
//     and this end does not have to know which one the module fitted.
//
// Direction, as for the timer above: believing less than really passed leaves a sliver of a wait
// owed for one more wake, and believing more calls a server back before the wait it asked for.
// The subtraction is rounded **up**, so a span is never believed whole.
constexpr std::uint32_t kRadioClockErrorPpm = 500;
static_assert(kRadioClockErrorPpm < 1000000u, "the believed part of a span has to be positive");

// Whole seconds at either end of the span are what `uptime_s` is counted in, so each end may be
// out by up to a second and the span by up to one in all. One second is taken off before the
// error above, and a span of a second or less is believed to be no time at all.
constexpr std::uint32_t kRadioTruncationS = 1;

// **A unit that was switched on is heard at once** (task p24-03). After a power-on, and until a
// call to the server has come back 2xx, the sleep is a minute and not the policy's interval - this
// many times at the most, and then the interval whatever the server does. On 29 December 2026 two
// units were switched on after five days off and said nothing for a whole interval: somebody is
// standing at the switch, and a first call that failed is no answer to them.
//
// `core/cycle/duty_cycle.h`'s `switchedOnSleepDue()` is when it is taken; the count is in the
// retained record below, which a power-on empties, so it begins with one.
constexpr std::uint32_t kSwitchedOnSleepS = 60;
constexpr std::uint8_t kSwitchedOnSleeps = 3;
static_assert(kSwitchedOnSleeps <= 3, "the count has two bits of the retained record");

// **One boot that only puts the modem down, for one wake** (task p25-03,
// core/cycle/modem_put_down.h), as two bits of the retained record below. The four values are
// the whole of *never twice*:
//
//   kNone     nothing is owed. **The only value a restart may be taken from**, and a boot gets
//             back to it in one way: by being a wake from deep sleep. So between two such
//             restarts there is always a sleep, and a loop of them cannot be built.
//   kOwed     a wake ended in the restart: the boot after it is that boot.
//   kRunning  that boot took it, as the first thing it did. It stays this through the sleep the
//             boot ends in.
//   kLost     a boot that is not a wake from deep sleep found kRunning: that boot did not reach
//             its sleep. It is an ordinary wake, and it may not take a restart of its own.
enum class PutDown : std::uint8_t {
  kNone = 0,
  kOwed = 1,
  kRunning = 2,
  kLost = 3,
};

// §8's attention, as this object keeps it. The same three fields the event carries.
struct Attention {
  std::uint8_t reason = link::attention::kNone;
  std::uint16_t detail = 0;
  std::uint8_t repeat = 0;
};

// Where an attention comes from. The one place in this firmware that decodes an EV_ATTENTION and
// keeps it is the supervisor (core/supervisor/supervisor.h, which §8's "acknowledged by the next
// request" also belongs to), so the adapter in core/cycle/attention_source.h is what a Walter
// uses; a test hands over its own.
class AttentionSource {
 public:
  virtual ~AttentionSource() = default;
  // Reads whatever the radio has sent and records any attention in it. **Climbs nothing** and
  // sends nothing: a wake that is still working out why it woke has not decided anything yet.
  virtual void listen() = 0;
  // The oldest attention held, removed. False when there is none.
  virtual bool take(Attention* out) = 0;
};

// -- what a wake did, in three bits (task p10-02) -----------------------------------------------
//
// `wake`'s list gave each wake's length and nothing else, and on 7 November 2026 three wakes of
// 40 s and four of 6 s were read first as wakes that skipped the modem and then as a failed
// connection. `lte` said both readings were wrong: seven attempts and no failures. One letter a
// wake would have said it, so these are the letters - the three things a reader of that list was
// trying to work out.
//
// **kDidSaid is why there are four and not three.** A wake entry written by a firmware that did
// not keep this - 0.1.2's, or a wake that never reached sleep - has a zero byte, and a zero byte
// must read as *not recorded* and never as *it did none of these*. So the bit that says "this
// wake kept the record" is the one the console tests before it prints letters at all.
constexpr std::uint8_t kDidModem = 0x01;     // the uplink came up (step 6 succeeded)
constexpr std::uint8_t kDidAnswered = 0x02;  // the backend answered a heartbeat (step 8)
constexpr std::uint8_t kDidJobs = 0x04;      // work of the backend's own ran in the exchange
constexpr std::uint8_t kDidSaid = 0x80;      // this wake recorded what it did: 0 is not "none"

// **And where this wake's time away came from** (task p14-06), in two more bits of the same
// byte - which is the room the entry had, the other ten bytes being full. Neither of them is a
// *did*, so neither is written with `kDidSaid`: the three letters above still read `???` for a
// wake nobody wrote down, and these two answer a different question - *was this wake's wait
// measured, and by what* - that a wake which sent nothing for a wait leaves a person asking.
// Both clear is "nothing could measure it", which is also what an entry written before this task
// reads as, and is the honest answer for one.
constexpr std::uint8_t kAwayByTimer = 0x08;  // the sleep timer: the seconds the last sleep asked for
constexpr std::uint8_t kAwayByRadio = 0x10;  // the radio's uptime across the sleep (never sleeps)
constexpr std::uint8_t kAwayBits = static_cast<std::uint8_t>(kAwayByTimer | kAwayByRadio);

// One wake, as it is remembered. Plain data: it is stored as bytes.
struct WakeEntry {
  Wake wake = Wake::kUnknown;
  std::uint8_t attention = link::attention::kNone;
  std::uint16_t detail = 0;
  // How long that wake lasted, in seconds. **0 means it never reached sleep** - it was ended by
  // a reset, a crash or the hard bound - which is itself worth knowing, and `wake` prints it as
  // such rather than as "no time at all".
  //
  // **Sixteen bits since task p10-02**, clamped by endingInSleep(): the bound on a wake is five
  // minutes and the longest a person's `stay` holds one open is twelve hours, so 18 h is a
  // ceiling no wake reaches, and the two bytes it gave up are `did` and a spare. The record's
  // size did not move for it, and it did not have to: these four bytes were a little-endian u32
  // whose top two bytes are 0 for every wake shorter than 18 h, so an entry written by the build
  // before this task reads back with the same length and `did` == 0, which is *not recorded*.
  std::uint16_t lasted_s = 0;
  std::uint8_t did = 0;  // kDid* above
  // **Why that wake sent nothing** (task p13-02): `interfaces::Reached` as a byte, which is the
  // one vocabulary the journal, the wake record and this list share. `kUnsaid` (0) is *it did not
  // say* and is what an entry written by a firmware before this task reads as - the record's size
  // changed with it, so in practice such an entry is not read back at all (see Record).
  //
  // The question is the 13 November one: a wake request reached the radio, the unit woke, and
  // nothing went out. `wake`'s letters said `---` and stopped there. Only a *timer* wake inside a
  // wait left a trace anywhere (the journal, as news), and the wake a person asked for - the
  // radio's line inside that same wait - left none.
  std::uint8_t sent = 0;
  // The seconds of the wait that was still owed, when `sent` is `kWait`; 0 otherwise. Clamped to
  // 18 hours, which no wait this firmware is given comes near (the library's backoff doubles to
  // minutes and a Retry-After is capped well under a day).
  std::uint16_t owed_s = 0;
};

// The ceiling `lasted_s` is clamped to, said once so that the console and the tests can name it.
constexpr std::uint32_t kLastedAtMostS = 0xFFFFu;

// **Eight bytes smaller since task p14-06**, and it cost nothing to say: the two counters below
// that are **one byte** are one byte in the record this is read out of too, capped there at 255
// (`Record` below), so a 32-bit field here only ever claimed a precision nothing kept. They sit
// with the bools and the two enums, in a word that was padding - and the eight bytes are what
// pays for the radio reading that record grew by, which is why they were looked for
// (tools/heap_at_start.py: every byte of this object moves `_heap_start`).
struct WakeInfo {
  Wake wake = Wake::kUnknown;
  std::uint8_t spurious_in_window = 0;
  Attention attention{};        // when `wake` is kAttention
  bool usb_host = false;        // a host was on the port when begin() looked
  bool radio_may_be_booting = false;  // our own reset went to the radio: wait before judging it
  bool line_disarmed = false;   // the radio's line is not to be armed for the next sleep
  bool line_just_disarmed = false;  // ...and this wake is what disarmed it
  bool line_rearmed = false;    // ...and this wake is what armed it again (a timer wake)
  std::uint8_t faults_in_a_row = 0;
  interfaces::WokeBy woke_by = interfaces::WokeBy::kNotFromSleep;
  health::ResetReason reset = health::ResetReason::kUnknown;
  // `wake` is kWatchdog and it was **the chip's own** (task p24-04): neither this firmware's bound
  // nor its second task ended the wake before, and nobody had asked for a restart.
  bool chip_watchdog = false;
  std::uint32_t spurious_total = 0;
  std::uint32_t wakes = 0;      // wakes counted since the record began (a power cut)
  std::uint32_t listened_ms = 0;  // how much of the attention window was spent listening
};

class WakeReason {
 public:
  WakeReason(interfaces::Retained& retained, interfaces::Clock& clock);

  // What this wake means. `boot` is `core::health::Health::thisBoot()` - the reset reason, the
  // chip's wake cause and, for a software reset, who asked for it, which is how this firmware's
  // own bound on a wake is told from a person's `reboot`. `attentions` may be nullptr (a build
  // with no supervisor): a line wake is then spurious by definition, which is the honest answer -
  // nothing could have read the event. Blocks for at most kAttentionWindowMs, and only for a
  // wake on the line.
  void begin(const health::BootRecord& boot, interfaces::WokeBy woke, bool usb_host,
             AttentionSource* attentions);
  bool begun() const { return begun_; }
  bool recordSurvived() const { return survived_; }

  const WakeInfo& info() const { return info_; }
  Wake wake() const { return info_.wake; }

  // May the radio's line arm the next sleep? `setting_on` is `wake.radio`
  // (core/settings/keys.h). False when a person turned it off, or when the spurious limit
  // disarmed it until the next timer wake.
  bool lineMayArm(bool setting_on) const { return setting_on && !info_.line_disarmed; }

  // The band the last wake ended in, and `saving`'s every-Nth counter: what
  // core/power/interval_policy.h's Inputs need and does not keep itself.
  power::Band band() const { return band_; }
  std::uint32_t wakesInSaving() const { return wakes_in_saving_; }
  // A decision was taken: the band it settled on is remembered for the next wake's hysteresis.
  void bandDecided(power::Band band);
  // A wake in which the modem was actually used: `saving`'s counter starts again. Called by
  // whoever ran the wake, so that a wake the uplink's backoff skipped does not count as a use.
  void modemWasUsed();
  // A wake in which it was not, and the band was `saving`: one more towards the Nth.
  void modemWasSkipped();

  // The Walter's **own** attention, which is not §8's and has nothing to do with the radio: the
  // agent's two (a token the server refused, a restart the library asked for and did not get).
  // `core/cycle/agent_attention.h` is what raises it and what the bits mean; it lives in this
  // record because it has to cross a sleep and RTC memory has no slot left
  // (`interfaces/retained.h`, kDutyCycle). Raising it is additive; the wake record that carries
  // it takes it, so one raise is reported once.
  void raiseAgentAttention(std::uint8_t bits);
  std::uint8_t agentAttention() const { return record_.agent_attention; }
  void clearAgentAttention();

  // **What this wake did**, as kDid* bits, into this wake's own entry (task p10-02). Additive
  // and stored at once, like the attention above: a wake that is reset or crashes before step 10
  // still leaves what it had managed, and the entry is `wake`'s list a boot later. Called as each
  // fact becomes true - the uplink at step 6, the backend at step 8 - so that `wake` typed in the
  // middle of a wake tells the truth about the wake in hand too. kDidSaid goes with any of them.
  void didThisWake(std::uint8_t bits);
  std::uint8_t didSoFar() const { return count_ == 0 ? 0 : record_.items[0].did; }

  // **Why this wake sent nothing**, into this wake's own entry (task p13-02): `reached` is an
  // `interfaces::Reached` as a byte and `owed_s` the seconds still owed when it is `kWait`.
  // Stored at once, like the bits above, and called as each step settles the answer - step 6 when
  // the modem did not come up, step 8 when the seam answered - so the last word wins and `wake`
  // typed in the middle of a wake tells the truth about the wake in hand.
  void sentThisWake(std::uint8_t reached, std::uint32_t owed_s);
  std::uint8_t sentSoFar() const { return count_ == 0 ? 0 : record_.items[0].sent; }

  // **Where this wake's time away came from**, as kAwayBy* bits, into this wake's own entry
  // (task p14-06). The same shape as the two above and one difference: it does **not** set
  // kDidSaid, because it is not one of the three things a wake *did* and a wake that is reset
  // before step 6 must still read `???` there. Set once, at the boot, by the two places that
  // settle the figure.
  void awayThisWake(std::uint8_t bits);

  // **Switched on, and not heard by the server yet** (task p24-03): how many of the
  // kSwitchedOnSleeps are left. Set by a power-on (`Wake::kPowerOn`, the module's reset button
  // included) and by nothing else, so a crash, a watchdog or a restart begins none; 0 once the
  // server has answered or they have been slept.
  std::uint8_t switchedOnSleepsLeft() const { return record_.switched_on; }
  // A call came back 2xx: there is nothing left to hurry for. `didThisWake(kDidAnswered)` says it
  // too, so that a backend with no more to tell than *answered* is enough.
  void serverAnswered();
  // One of them is being slept; answers how many are left after it.
  std::uint8_t takeSwitchedOnSleep();

  // The wake is ending in a sleep: its duration goes into this wake's entry, the seconds the
  // timer is being asked for are written down for the *next* boot to read, and the record is
  // stored. Called by core/cycle/sleep.h on the one way out of a wake.
  //
  // `asked_s` is not a nicety and has no default: it is the only measure of a sleep this board
  // has afterwards. `interfaces/clock.h` says why - `esp_timer` restarts at zero at every wake
  // from deep sleep - and the agent's library has to be told how long the board was away, or a
  // wait the server asked for is spent five seconds at a time across wakes that send nothing
  // (`timeAwayMs()` below; the unit of 8 November 2026).
  void endingInSleep(std::uint32_t lasted_s, std::uint32_t asked_s);

  // What the sleep this boot followed asked its timer for, in seconds. 0 when there was none
  // this firmware wrote down: the first boot, a power cut, or a record of another shape.
  std::uint32_t lastSleepAskedS() const { return asked_s_; }

  // -- the boot that only puts the modem down (task p25-03, `PutDown` above) ---------------------
  //
  // **In place of begin(), and before it**: true when this boot is that boot - the record says one
  // is owed and the boot is not a wake from deep sleep. It is taken here, in the same write, so
  // that nothing which ends this boot early can make it happen again. **It is no wake**: nothing
  // is counted, no entry is pushed, and info() reads the wake it belongs to. False: nothing was
  // changed, and begin() is what this boot calls.
  bool beginPutDown(const health::BootRecord& boot, bool usb_host);
  PutDown putDown() const { return static_cast<PutDown>(record_.put_down); }
  bool putDownBoot() const { return begun_ && putDown() == PutDown::kRunning; }
  // May this boot end in the restart: a wake whose record says nothing is owed or was.
  bool mayRestartToPutDown() const { return begun_ && putDown() == PutDown::kNone; }
  // The wake is ending in that restart. endingInSleep() has already written what its sleep would
  // have asked the timer for; this adds that one is owed and whether the radio's line was to arm
  // the sleep, which is the one thing of the sleep the boot after cannot work out again.
  void restartingToPutDown(bool arm_radio_line);
  bool putDownArmsLine() const { return record_.put_down_line != 0; }
  // That boot is going to sleep, for `asked_s`: what the wake from it reads as the sleep it
  // followed. Nothing else of the record moves - the wake's own entry least of all.
  void putDownSleeping(std::uint32_t asked_s);

  // -- a modem left awake by its line, remembered (task p26-03) ----------------------------------
  //
  // The reset line stops the modem talking and leaves it awake, and two rows of the table of ways
  // down go to sleep with the line alone (core/uplink/modem_calls.h, rows 5 and 6). This is that,
  // across the sleep: one bit, written by `core/cycle/sleep.cpp` where such a boot goes to sleep,
  // and read by the sleep of every boot after it, which has the library started and the take-down
  // asked whatever kept the wake from the modem (row 7).
  //
  // **Taken back by a take-down the modem answered, and by nothing else**: not by a wake, not by
  // a restart, not by a cable. A power-on is no exception to that - it starts the modem with the
  // board, and it finds no record at all; where a record does outlive one, begin() takes the bit
  // back by name. True from either: the bit changed, which is when the journal gets its line.
  bool modemLeftAwake() const { return record_.left_awake != 0; }
  bool modemGoesToSleepAwake();
  bool modemWentDownByAsking();

  // **The radio's clock, written down before a sleep** (task p14-06, deliverable 1). Called by
  // `core/cycle/sleep.h` after the agent's state has been saved and before SLEEP_NOTICE, with
  // the `boot_id` of the session the reading was taken in (§5.1) and the `uptime_s` PING
  // answered with (§5.2). A reading is the one thing that lets the boot on the other side of the
  // sleep measure itself, whatever woke it.
  void noteRadioBeforeSleep(std::uint32_t boot_id, std::uint32_t uptime_s);
  // **The reading belongs to the state it was taken after.** The agent saves its state at the
  // end of a wake and the reading is taken after it; saving the state again moves the moment the
  // wait is counted from, so the reading is void until a new one is written. A wake that saved
  // its state and never reached the reading - a crash, a watchdog, a restart for an update, a
  // radio that did not answer - leaves none, and the next boot measures nothing.
  void forgetRadioReading();
  bool hasRadioReading() const { return record_.radio_reading != 0; }
  std::uint32_t radioReadingBootId() const { return record_.radio_boot_id; }
  std::uint32_t radioReadingUptimeS() const { return record_.radio_uptime_s; }

  // **What the radio says now**, at this boot, before anything asks for the time away (task
  // p14-06, deliverable 2). `core/cycle/duty_cycle.h` asks the radio once, at `begin()`, for a
  // wake that is not the timer's and only when there is a reading to measure against. A
  // `boot_id` that is not the reading's - the radio restarted too - or an `uptime_s` below the
  // one written down leaves the figure at 0 and the source at `kNothing`, as it was before this.
  void noteRadioAtBoot(std::uint32_t boot_id, std::uint32_t uptime_s);

  // Where this boot's figure came from, for `agent state` and `wake`'s list.
  enum class AwayFrom : std::uint8_t {
    kNothing = 0,  // nothing could measure it: the figure is 0
    kTimer = 1,    // the sleep timer, less its own error
    kRadio = 2,    // the radio's uptime across the sleep, less the whole seconds and its error
  };
  AwayFrom awayFrom() const;
  static const char* describe(AwayFrom from);

  // **How long this board was away before this boot**, in milliseconds, and never more than
  // really passed - which is the rule `mm::AgentLoop::restore(state, awayMs)` is handed it under
  // (the exit-node firmware's task p1.10-42).
  //
  //   a timer wake   has slept the interval the last sleep asked for, less the timer's own error
  //                  (`kTimerErrorPercent` above). That is the one sleep this board's own clock
  //                  can put a number on, and it is unchanged by task p14-06.
  //   anything else  **the radio's**. The radio never sleeps and counts its own seconds, so the
  //                  `uptime_s` read at this boot less the one written down before the sleep is
  //                  the time away - less a second for the whole seconds at either end and less
  //                  the radio clock's own error (`kRadioClockErrorPpm`), and never below 0.
  //                  Until task p14-06 this was **0** for every such wake, and a wake a person
  //                  asked for therefore owed a failed call's wait whole and sent nothing: that
  //                  is 13 November 2026's *Wake it up* (meshmaster.dk job 28399), which reached
  //                  the radio and came to nothing.
  //   and still 0    when there is no reading, when the radio answered nothing, when its
  //                  `boot_id` is not the reading's (it restarted too, so its seconds are not
  //                  the same seconds) or when its `uptime_s` is below the one written down. 0
  //                  is "no time passed", which is the behaviour this firmware had before it
  //                  measured any, and it errs the safe way - a wait is owed a little longer,
  //                  never less.
  std::uint32_t timeAwayMs() const;

  // The last ten wakes, newest first. 0 is this wake.
  std::size_t count() const { return count_; }
  const WakeEntry& at(std::size_t index) const;

  // The bench and the tests: everything forgotten, as a power cut leaves it.
  void forget();

 private:
  // interfaces::RetainedSlot::kDutyCycle. Plain data, 100 bytes, inside kRetainedRecordMax -
  // which costs nothing, because platform/retained.cpp gives every slot kRetainedRecordMax bytes
  // whatever its record holds (interfaces/retained.h).
  //
  // **Task p10-02 did not move its size.** What a wake did is three bits in each entry's `did`
  // byte, and the two bytes that byte and its spare came from are the top half of a `lasted_s`
  // that no wake ever filled (see WakeEntry). So an entry written by a build of this firmware
  // before p10-02 reads back with the right length and nothing claimed about what it did, which
  // is the honest answer and the reason the layout was changed this way rather than grown.
  //
  // **Task p13-02 did grow it**, by two bytes an entry - *why that wake sent nothing*, and the
  // seconds of the wait when that is what it was. There was nowhere to put them: `did`'s free
  // bits could have held the reason and no byte of the entry could have held the seconds, and the
  // seconds are half the answer ("a wait was owed" without "how long" does not tell a person
  // whether the next wake will send either). 100 bytes became 120, which is still inside
  // kRetainedRecordMax, and the cost is the one the paragraph below describes: the first boot of
  // the release that carries it reads no record.
  //
  // **And by eight in task p14-06** - the radio's `boot_id` and `uptime_s` before the sleep,
  // with the spare byte beside them saying whether there is a reading at all. 120 bytes became
  // **128, which is kRetainedRecordMax exactly**: this record has no room left, and the next
  // thing that has to cross a sleep needs a slot of its own or somebody's bytes back. The cost
  // is again one wake, for the reason the paragraph below gives.
  //
  // **It grew by four bytes in task p10-01**, and a record of another size in the same slot is
  // not the same record (interfaces/retained.h), so the first boot of 0.1.3 reads no record and
  // `recordSurvived()` is false for that one wake: the wake log, the band's hysteresis, the
  // spurious count and the faults in a row all start again, exactly as after a power cut. That is
  // the rule working, not failing - the old bytes meant something else - and the cost is one
  // wake at the `unknown` band's interval, named in the report and in docs/bench.md.
  struct Record {
    std::uint32_t wakes;
    std::uint32_t spurious_total;
    // What the sleep before this boot asked its timer for, in seconds; 0 for a boot that followed
    // no sleep of ours. Written by endingInSleep(), read by timeAwayMs(): the whole of what this
    // board knows about a sleep once `esp_timer` has started again at zero.
    std::uint32_t asked_s;
    std::uint8_t count;             // how many of items[] are real
    std::uint8_t spurious_in_window;
    // One byte until task p24-03, and only ever 0 or 1 in it - so the two bits beside it are room
    // this full record had, and a record written before that task reads back as *no such sleep*.
    std::uint8_t disarmed : 1;
    std::uint8_t switched_on : 2;   // kSwitchedOnSleeps still to be slept, until the server answers
    // The boot that only puts the modem down (task p25-03): a `PutDown`, and whether the sleep it
    // owes arms the radio's line. Three more of the same byte's bits; a record written before
    // that task reads back as *none owed*.
    std::uint8_t put_down : 2;
    std::uint8_t put_down_line : 1;
    // The modem was left awake by its reset line when the unit last slept (task p26-03): one of
    // the two bits that byte had left. A record written before that task reads back as *no*.
    std::uint8_t left_awake : 1;
    std::uint8_t spare : 1;
    std::uint8_t faults_in_a_row;
    std::uint8_t band;              // core::power::Band, for the next wake's hysteresis
    std::uint8_t wakes_in_saving;
    // The Walter's own attention (task p4-04, core/cycle/agent_attention.h): one of the two
    // bytes this record kept spare. It is here and not in a slot of its own because
    // interfaces/retained.h has none left and because what it has to do - survive a sleep, be
    // read by the wake that follows - is what this record is for.
    std::uint8_t agent_attention;
    // **Is there a radio reading** (task p14-06): the record's one spare byte, spent at last.
    // 0 is none, and none is what a boot that cannot measure itself reads.
    std::uint8_t radio_reading;
    // The radio's `boot_id` and `uptime_s` when that reading was taken - after the agent's state
    // was saved and before SLEEP_NOTICE. Meaningless while `radio_reading` is 0.
    std::uint32_t radio_boot_id;
    std::uint32_t radio_uptime_s;
    WakeEntry items[kWakesRemembered];
  };
  static_assert(sizeof(WakeEntry) == 10, "a wake entry is ten bytes");
  static_assert(sizeof(Record) <= interfaces::retainedSlotBytes(interfaces::RetainedSlot::kDutyCycle),
                "the duty cycle's record has to fit its retained slot");

  void load();
  void save();
  void push(Wake wake, const Attention& attention);
  // The attention window: listen, and answer what was heard.
  Wake listenForAttention(AttentionSource* attentions, Attention* out);

  interfaces::Retained& retained_;
  interfaces::Clock& clock_;
  Record record_{};
  WakeInfo info_{};
  std::uint32_t wakes_in_saving_ = 0;
  // The record's `asked_s` as `load()` found it: what the sleep *this boot followed* asked for.
  // Latched, because endingInSleep() overwrites the record's copy with the seconds of the sleep
  // this boot is about to begin, and a reader after that would get the wrong one.
  std::uint32_t asked_s_ = 0;
  // What the radio's two readings came to at this boot (task p14-06), worked out once by
  // `noteRadioAtBoot()` rather than at every read: `timeAwayMs()` is asked by the console as
  // well as by the agent, and the radio is not asked twice for one boot's figure.
  std::uint32_t radio_away_ms_ = 0;
  std::size_t count_ = 0;
  // **The four one-byte members together, and the four-byte ones above them.** This object is a
  // member of the `DutyCycle` in `main/app_main`'s static storage, so every byte of it moves
  // `_heap_start` and with it the heap the 20 kB kept scratch is carved out of
  // (tools/heap_at_start.py). Laid out this way the word they share was padding before, so the
  // flag task p14-06 added costs nothing at all.
  power::Band band_ = power::Band::kUnknown;
  bool radio_measured_ = false;
  bool begun_ = false;
  bool survived_ = false;
};

}  // namespace cycle
}  // namespace core
