// The modem call in hand, and how long it may be out (task p24-02).
//
// Task p24-01 ended every call into the modem's library *after* one the library had timed out. It
// could do nothing about **a call that never comes back at all**, and the library at 1.5.0 has
// such calls: its caller waits on a condition variable with no time-out of its own
// (WalterDefines.h, `_returnAfterReply`), and what wakes it is the library's command task - the
// very task that stopped turning on 27 December 2026 (core/uplink/modem_calls.h has the four
// steps). `getNetworkRegState()` waits the same way with nothing to read afterwards.
//
// So the door tells **which call is out and since when**, before it enters the library, and takes
// it back when the call returns - and a second task (core/cycle/wake_watch.h) asks once a second
// whether that call has outlasted its ceiling.
//
// -- the ceiling ---------------------------------------------------------------------------------
//
// *The library's command time-out for each command the call can send, and 15 s.* The time-out is
// CONFIG_WALTER_MODEM_CMD_TIMEOUT_MS, 30 s, once per command because
// CONFIG_WALTER_MODEM_DEFAULT_CMD_ATTEMPTS is 1 (sdkconfig.defaults); the door holds both to the
// two figures below with static assertions (components/modem/include/modem/walter_door.h). How
// many commands a call can send was read in the library at 1.5.0, function by function
// (managed_components/dptechnics__walter-modem/src/WalterModem.cpp and proto/WalterSocket.cpp:
// one `_runCmd` is one command):
//
//   `begin`     three: `reset()` - which waits for `+SYSSTART` as one command, after a pulse and
//               a second of its own - then `AT+CMEE` and `AT+CEREG` (a wake from deep sleep sends
//               only the last two);
//   the two event handlers     none: they store a pointer;
//   every other call           one. `unlockSIM` is `AT+CPIN=` or, with no PIN, `getSIMState`'s one
//                              command; `getRAT` is one or none; `getNetworkRegState` is one -
//                              **it queues `AT+CEREG?`**, it does not read a buffer.
//
// The fifteen seconds are for what is not a command: the second `reset()` sleeps before it
// listens, the library's task taking the command off its queue, a busy board.
//
// A call past its ceiling is not slow. Every command it could send has been given up on by the
// library itself with seconds to spare, so the library's own task is not doing its work, and
// nothing that asks the library anything will ever be answered.
//
// -- the number ----------------------------------------------------------------------------------
//
// The boot after has to say **which call**, and what crosses the restart is one byte of retained
// memory (core/health/health.h, `BootRecord::detail`). So every name the door uses has a number:
// its place in the table, counted from 1. A name the table does not have is `kCallUnnamed` with
// the longest ceiling there is - and a host test reads the door's own sources and fails on one
// (host_test/core/uplink/test_call_in_hand.cpp), so that is a state a build does not reach.
// **New names go at the end**: a number is kept in the boot record for five boots.
//
// Logic: no ESP-IDF include, no heap. The names are a table and nothing here formats text.
#pragma once

#include <cstddef>
#include <cstdint>

#include "core/told.h"

namespace core {
namespace uplink {

// CONFIG_WALTER_MODEM_CMD_TIMEOUT_MS and CONFIG_WALTER_MODEM_DEFAULT_CMD_ATTEMPTS, as
// sdkconfig.defaults leaves them and as the door's static assertions hold them.
constexpr std::uint32_t kLibraryCommandMs = 30000;
constexpr std::uint32_t kLibraryCommandAttempts = 1;
// What a call may take beside its commands.
constexpr std::uint32_t kCallMarginMs = 15000;

struct CallRow {
  const char* name;       // the library's function, as the door names it
  std::uint8_t commands;  // how many commands it can send
};

constexpr std::uint8_t kCallNone = 0;       // no call is out
constexpr std::uint8_t kCallUnnamed = 255;  // a call the table does not have

// The table: `count` rows, a call's number is its index and one.
const CallRow* callTable(std::size_t* count);

// The number of a call by the door's name for it: 1 and up, or kCallUnnamed.
std::uint8_t callNumber(const char* name);
// The name of a number: the library's function, "" for none, and a phrase for kCallUnnamed and
// for a number no row has (a boot record another firmware wrote).
const char* callName(std::uint8_t number);
// How long that call may be out. The longest of all for kCallUnnamed.
std::uint32_t callCeilingMs(std::uint8_t number);

// Which call is out and since when, as another task may read it (core/told.h).
struct InHand {
  std::uint8_t number = kCallNone;
  std::uint64_t began_ms = 0;  // on the boot's clock
};

class CallInHand {
 public:
  // The main task's side, from core/uplink/modem_calls.h: a call is going into the library, and
  // it has come back.
  void went(std::uint8_t number, std::uint64_t began_ms) {
    const std::uint32_t words[3] = {number, static_cast<std::uint32_t>(began_ms),
                                    static_cast<std::uint32_t>(began_ms >> 32)};
    told_.tell(words);
  }
  void cameBack() {
    const std::uint32_t words[3] = {kCallNone, 0, 0};
    told_.tell(words);
  }

  // The other task's side. False: no whole reading this time (core/told.h).
  bool read(InHand* out) const {
    std::uint32_t words[3];
    if (!told_.read(words)) return false;
    out->number = static_cast<std::uint8_t>(words[0]);
    out->began_ms = static_cast<std::uint64_t>(words[1]) |
                    (static_cast<std::uint64_t>(words[2]) << 32);
    return true;
  }

 private:
  Told<3> told_;
};

}  // namespace uplink
}  // namespace core
