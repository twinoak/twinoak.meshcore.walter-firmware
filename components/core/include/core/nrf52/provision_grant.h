// The grant that opens the one door (task p5-02; spec/SYSTEM.md S-5a). A value with no public
// constructor, made by exactly two functions - grantFromTypedCommand() from what a person typed
// after `rak provision`, and grantFromJobCommand() from the device id a person typed on
// meshmaster.dk (task p20-03, S-5a's second way) - in S-5a's grammar:
//
//   <DEVICEID>         16 hex digits, read without regard to case: "%08X%08X" of FICR.DEVICEID[1]
//                      then DEVICEID[0], as `rak swd id` prints it - for a radio whose access
//                      port is open;
//   locked             for a radio whose port is closed and which runs no application (the link
//                      answers no HELLO);
//   locked:<key16>     for a radio whose port is closed and whose application answers: the first
//                      16 hex digits of the public key `rak id` prints, so that a radio with an
//                      identity is named before it loses it.
//
// Anything else is a grant of no kind, which the door refuses before it touches a register. The
// door (provision_door.h) checks the grant against the chip itself - the port's state from
// APPROTECTSTATUS, the DEVICEID from FICR - so that a later caller cannot skip what the console
// checks; which of `locked` and `locked:<key16>` is right is the sequence's to decide from the
// link (task p5-03). A grant is consumed when the door opens: one grant, one opening; a grant
// moved from is spent, and a spent grant is refused.
//
// WHO MAY INCLUDE THIS: components/core/provision/ (the sequence, task p5-03), the file where a
// parsed console verb runs (components/core/console/console.cpp; the parser only recognises the
// words), the file where the one job runs (components/agent/firmware_jobs.cpp, task p20-03), and
// the door's own two files. Rail R3b (tools/check_rails.py) holds that list and holds
// grantFromJobCommand() to one caller; nothing under supervisor/, update/, flasher/, cycle/ or
// anywhere else of components/agent/ includes it. No ESP-IDF include, no heap.
#pragma once

#include <cstddef>
#include <cstdint>

namespace core {
namespace nrf52 {

enum class GrantKind : std::uint8_t {
  kNone,           // not S-5a's grammar: refused by the door
  kDeviceId,       // 16 hex digits
  kLocked,         // the word `locked`
  kLockedWithKey,  // `locked:<key16>`
};
const char* describe(GrantKind kind);

constexpr std::size_t kKey16Digits = 16;

class ProvisionGrant;
ProvisionGrant grantFromTypedCommand(const char* text);

// S-5a's device id out of text: "%08X%08X" of FICR.DEVICEID[1] then DEVICEID[0], sixteen hex
// digits and nothing more, read without regard to case. False for anything else - `locked`,
// `locked:<key16>`, fifteen digits, seventeen. It makes **no grant**: it is the one reader of
// those sixteen digits, so that a second caller of the grant does not carry a second copy of the
// grammar, and a caller that wants a grant hands the two words to grantFromJobCommand() below.
bool deviceIdFromText(const char* text, std::uint32_t* device_id_1, std::uint32_t* device_id_0);

// **The second maker of a grant** (task p20-03; spec/SYSTEM.md S-5a as amended 2026-12-22): the
// person's command arrives as the one job `twinoak.fw.provision` instead of as a typed line, and
// names the radio by the device id the unit read and the person typed on meshmaster.dk.
//
// It makes the device-id kind and no other, **by its type**: the two closed-port kinds of S-5a's
// grammar are *words* - `locked` and `locked:<key16>` - and this function takes no text at all,
// only the two words of FICR.DEVICEID. There is nothing to check at run time, because there is
// nothing to say: a closed port is the cable's (the contract of 22 December, `closed`), and the
// job that calls this refuses before it ever gets here when the port is not open.
ProvisionGrant grantFromJobCommand(std::uint32_t device_id_1, std::uint32_t device_id_0);

class ProvisionGrant {
 public:
  // A grant moves, and the source is spent by the move: there is one of each grant.
  ProvisionGrant(ProvisionGrant&& other) noexcept;
  ProvisionGrant& operator=(ProvisionGrant&& other) noexcept;
  ProvisionGrant(const ProvisionGrant&) = delete;
  ProvisionGrant& operator=(const ProvisionGrant&) = delete;

  GrantKind kind() const { return kind_; }
  bool valid() const { return kind_ != GrantKind::kNone; }
  bool spent() const { return spent_; }
  // kDeviceId: what was typed, as DEVICEID[0] and DEVICEID[1] (FICR's order).
  std::uint32_t deviceId(unsigned i) const { return device_id_[i & 1u]; }
  // kLockedWithKey: the 16 digits as typed, upper-cased, NUL-terminated.
  const char* key16() const { return key16_; }

 private:
  friend ProvisionGrant grantFromTypedCommand(const char* text);
  friend ProvisionGrant grantFromJobCommand(std::uint32_t device_id_1, std::uint32_t device_id_0);
  friend class ProvisionDoor;
  ProvisionGrant() = default;
  void spend() { spent_ = true; }

  GrantKind kind_ = GrantKind::kNone;
  bool spent_ = false;
  std::uint32_t device_id_[2] = {0, 0};
  char key16_[kKey16Digits + 1] = {};
};

}  // namespace nrf52
}  // namespace core
