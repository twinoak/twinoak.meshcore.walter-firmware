// Why the last boot happened (task p0-03), after the agent firmware's Health (src/Health.h at
// 51faafb427cba41b0de9983736b6621bc155f829): the board's reset reason and wake cause mapped to a
// small enum, a boot counter, and the last five boots with their reasons and how long the run
// before each lasted - kept in retained storage, so that a Walter found quiet can say what
// happened to it. A power cut clears the record, and says so.
//
// The mapping from ESP-IDF's codes is here, in core/, so that it has a host test; platform/boot
// static_asserts that the codes it copies are ESP-IDF's.
#pragma once

#include <cstddef>
#include <cstdint>

#include "interfaces/clock.h"
#include "interfaces/retained.h"

namespace core {
namespace health {

enum class ResetReason : std::uint8_t {
  kUnknown = 0,
  kPowerOn,        // a power cut, or the first power-up
  kResetPin,       // the module's reset pin (the adapter's SW1, the recovery header)
  kSoftware,       // esp_restart(): asked for (see Restart below)
  kPanic,          // an exception, an assertion, a CPU lock-up
  kWatchdog,       // the task watchdog or the interrupt watchdog
  kBrownout,       // the brownout detector, or a power glitch
  kDeepSleepWake,  // not a fault: woke from deep sleep (then WakeCause says why)
  kUsb,            // reset by the USB peripheral (a host's request, e.g. esptool)
  kOther,          // SDIO, JTAG, eFuse: not expected on a mast
  // **The chip's own watchdog, in its RTC domain** (task p24-04, core/cycle/chip_watchdog.h): the
  // one this firmware arms with each wake's bound and a minute, for the day nothing of it
  // answers. ESP-IDF arms the same watchdog to guard a boot, a restart and a panic, so this is
  // also a bootloader that hung and a panic handler that did - and **a restart that was asked
  // for and finished by that watchdog's one second**, which is why a boot with this reason keeps
  // who asked (`BootRecord::requested`) as a software reset does. Added last: the numbers are
  // stored, in retained memory and in the journal.
  kChipWatchdog,
};

enum class WakeCause : std::uint8_t {
  kNotFromSleep = 0,  // this boot was not a wake from deep sleep
  kTimer,             // the sleep timer: the check-in
  kPin,               // a pin: the radio's line (ext0/ext1/GPIO/UART wake-ups)
  kOther,
};

// Who asked for a software restart, recorded before it happens so that the next boot can say so
// instead of only "software reset". Later tasks add their own; the numbers are stored.
enum class Restart : std::uint8_t {
  kNotRequested = 0,
  kConsole = 1,             // `reboot`
  kSelfUpdateSwitch = 2,    // the Walter's own update: restarting into the other slot (task p2-04)
  kSelfUpdateRollback = 3,  // the Walter's own update: the trial image rejected itself
  kWakeOverrun = 4,         // the duty cycle's bound on a wake: it did not reach sleep in time
                            // (task p3-04, core/cycle/wake_guard.h). The next wake reads this
                            // as a watchdog, which is what it is - this firmware's own.
  kModemCallStuck = 5,      // a call into the modem's library did not return inside its ceiling
                            // and the wake was ended from outside its own task (task p24-02,
                            // core/cycle/wake_watch.h). Which call is `BootRecord::detail`. Read
                            // as a watchdog too.
  kModemPutDown = 6,        // a wake whose modem had been reset by its line and could not be
                            // asked again in that boot: one boot that only starts the library
                            // and takes the modem down, and then sleeps what was left of the
                            // wake's sleep (task p25-03, core/cycle/modem_put_down.h). Not a
                            // watchdog and not a wake.
};

const char* name(ResetReason reason);
const char* name(WakeCause cause);
const char* name(Restart request);

// ESP-IDF's codes (esp_reset_reason_t in components/esp_system/include/esp_system.h and
// esp_sleep_wakeup_cause_t in components/esp_hw_support/include/esp_sleep.h, v5.5.5), copied so
// that the mapping is portable; platform/boot.cpp holds each against the real enumerator.
namespace esp_codes {
constexpr int kRstUnknown = 0, kRstPowerOn = 1, kRstExt = 2, kRstSw = 3, kRstPanic = 4,
              kRstIntWdt = 5, kRstTaskWdt = 6, kRstWdt = 7, kRstDeepSleep = 8, kRstBrownout = 9,
              kRstSdio = 10, kRstUsb = 11, kRstJtag = 12, kRstEfuse = 13, kRstPwrGlitch = 14,
              kRstCpuLockup = 15;
constexpr int kWakeUndefined = 0, kWakeAll = 1, kWakeExt0 = 2, kWakeExt1 = 3, kWakeTimer = 4,
              kWakeTouchpad = 5, kWakeUlp = 6, kWakeGpio = 7, kWakeUart = 8, kWakeUart1 = 9,
              kWakeUart2 = 10;
}  // namespace esp_codes

ResetReason fromEspResetReason(int code);
WakeCause fromEspWakeCause(int code);

constexpr std::size_t kRemembered = 5;

// One boot. Plain data: it is stored as bytes.
struct BootRecord {
  ResetReason reason;
  WakeCause wake;
  Restart requested;              // who asked, when reason is kSoftware - or kChipWatchdog, where
                                  // the chip's watchdog finished a restart somebody had asked
                                  // for (else kNotRequested)
  // What the one who asked had to say beside its name (task p24-02): for kModemCallStuck, which
  // call - its number in core/uplink/call_in_hand.h's table. 0 for every other. **In the byte the
  // compiler left empty here**, so the record is the size it was and a unit in service keeps its
  // five boots across the update that brings this.
  std::uint8_t detail;
  std::uint32_t previous_uptime_s;  // how long the run before this boot lasted; 0 if unknown
};
static_assert(sizeof(BootRecord) == 8, "the boot record's size is its layout in retained memory");

// **Whether this boot began with a restart `who` asked for**: the software reset it asked for, or
// the chip's watchdog finishing that restart where the software reset did not happen (task
// p24-04). `esp_restart()` arms that watchdog for one second before it resets, so the two are the
// same restart read at two moments.
inline bool askedFor(const BootRecord& boot, Restart who) {
  return (boot.reason == ResetReason::kSoftware || boot.reason == ResetReason::kChipWatchdog) &&
         boot.requested == who;
}
// **Whether this boot is a restart somebody asked for that the chip's watchdog finished.**
inline bool restartFinishedByChip(const BootRecord& boot) {
  return boot.reason == ResetReason::kChipWatchdog && boot.requested != Restart::kNotRequested;
}
// **Whether this boot is the chip's own watchdog's and nobody had asked for a restart**: nothing
// of this firmware answered.
inline bool byChipWatchdog(const BootRecord& boot) {
  return boot.reason == ResetReason::kChipWatchdog && boot.requested == Restart::kNotRequested;
}

class Health {
 public:
  Health(interfaces::Retained& retained, interfaces::Clock& clock);

  // At boot, with what the platform read from the chip. Reads the record, counts this boot,
  // pushes it as the newest entry (with the previous run's last known uptime), stores it.
  void begin(ResetReason reason, WakeCause wake);

  // About once a second: keeps "the uptime, a moment ago" in the record, which is what the next
  // boot reports as the previous run's length.
  void tick();

  // Before a planned restart: the next boot's record says who asked.
  void noteRestart(Restart who);

  // **The same, asked by a task that is not the one this object lives in** (task p24-02,
  // core/cycle/wake_watch.h), a moment before that task restarts the board. It touches nothing of
  // this object that the main task may be in the middle of changing: the record is read out of
  // retained memory into the caller's own stack, given who asked and `detail`, and stored - RTC
  // memory, no flash. Where the slot does not read back (the main task was stopped half-way
  // through its once-a-second write of the same slot) it starts from this object's copy, whose
  // worst case is an uptime a second old.
  void noteRestartFromOutside(Restart who, std::uint8_t detail);

  bool recordSurvived() const { return survived_; }  // false after a power cut: the log starts here
  std::uint32_t boots() const { return record_.boots; }
  std::size_t count() const { return record_.count; }
  const BootRecord& at(std::size_t index) const;  // 0 is this boot
  const BootRecord& thisBoot() const { return at(0); }
  std::uint32_t uptimeS();

 private:
  struct Record {  // interfaces::RetainedSlot::kHealth
    std::uint32_t boots;          // since the record began (a power cut)
    std::uint32_t last_uptime_s;  // the uptime, a moment ago
    std::uint8_t count;           // how many of items[] are real
    std::uint8_t requested;       // a Restart, set before a planned restart
    std::uint8_t detail;          // what goes into the next BootRecord's `detail` with it
    std::uint8_t reserved[1];
    BootRecord items[kRemembered];
  };

  void store();

  interfaces::Retained& retained_;
  interfaces::Clock& clock_;
  Record record_{};
  std::uint64_t began_ms_ = 0;
  bool survived_ = false;
};

}  // namespace health
}  // namespace core
