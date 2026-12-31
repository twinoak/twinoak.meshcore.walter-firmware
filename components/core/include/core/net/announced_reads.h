// How a connection's bytes are asked of the modem: **for what it announced, and not before it
// announced anything** (task p25-01).
//
// The modem says what it holds. With the ring mode this firmware asks for, every arrival is a
// `+SQNSRING: <id>,<n>` and `<n>` is how many bytes came. Until this task the firmware did not use
// the figure: it asked `AT+SQNSRECV=<id>,1500` whatever the modem held, and asked every 50 ms
// before anything had arrived at all. On the unit in service that ended the `observations` post in
// a receive nobody answered at nearly every wake from November 2026 on, and every record of it has
// one shape: 815 bytes and 5 more reaching the modem some 20 ms apart, one read for 1500 out in
// that window, and nothing for thirty seconds.
//
// **The cause was not here** (task p26-01): the library's parser lost the `OK` behind a payload of
// certain lengths, 820 bytes among them, and v0.1.20 mended the parser (docs/upstream.md). The rule
// below stayed because it is right whatever the parser does. What it was made from was this reading
// of 30 December 2026 (`tasks/phase-25/README.md`), which did not hold: the library takes the count out of
// the modem's `+SQNSRECV: <id>,<n>` line and then takes exactly `n` bytes as payload, whatever
// they are, and looks for the `OK` after them (`WalterModem.cpp` at walter-modem 1.5.0,
// `_expectingPayload` and `_parseRxData`'s branch for a payload of known size). A read for 1500
// against a buffer that is growing while the answer is made is the one case in which that count
// and the bytes behind it can disagree, and then the `OK` is taken for payload and the command is
// never finished. A read that asks for no more than the modem has announced is answered out of
// bytes that were all there before it was sent, whatever arrives meanwhile.
//
// So, the rule:
//
//   **A read asks for the bytes announced and not yet read, never more**: the sum of the rings'
//   lengths on this connection less what has been read (`SocketRotation::announced()`), capped at
//   the caller's room and at kReadAtMost.
//
//   **No read is asked before a ring.** The poll's blind asks are gone, and with them the
//   `+CME ERROR: 4` every call collected.
//
//   **With nothing announced, two asks remain**, both for a ring the library dropped - it sends
//   to its event queue without waiting, eight deep, and says nothing when that is full
//   (`core/net/socket_rotation.h`, *A lost close is not hypothetical*):
//     - **at once after the other end's close**, repeated until the modem says it holds nothing.
//       Nothing more can arrive after the close, so no count can move under such a read; and it
//       is what a body framed by the close has always ended on.
//     - **when nothing has been announced and nothing closed for kUnannouncedAskMs**, and that far
//       apart at most. This one *is* a blind read into a connection that may be about to answer,
//       which is the shape that fails - once a second where it was twenty times, and only on a
//       connection that has been silent for a whole second.
//
//   **A read that returns other than what was asked moves the count by what came**, and never
//   below nothing. A read the modem answers *nothing held* takes off what was thought to be
//   there: the modem is the one that knows.
//
// And a receive that fails writes down what it had asked and what the count stood at, with what
// the library's response held when it gave up (`core/net/call_record.h`, kAsked) - which is what
// said, on 31 December 2026, that the reading above did not hold.
//
// **This is the board's loop.** `components/modem/walter_tls.cpp` gives it the one thing that
// needs the library - one `socketReceive` through the door - and the host tests' socket gives it
// a modelled modem (`host_test/sim/fake_tls_socket.h`, `modem_reads`), so the sizes asked and the
// moments they are asked at are tested as the board runs them.
#pragma once

#include <cstddef>
#include <cstdint>

#include "core/net/call_record.h"
#include "core/net/socket_rotation.h"
#include "interfaces/clock.h"
#include "interfaces/tls_socket.h"

namespace core {
namespace net {

// The most one read asks for: `AT+SQNSRECV`'s own limit (`+SQNSRECV: (1-6),(1-1500)`, the GM02S
// AT command reference; `WalterSocket.cpp`'s socketReceive caps at the same figure).
constexpr std::size_t kReadAtMost = 1500;

// How long a connection is silent - nothing announced, nothing closed, nothing asked - before the
// modem is asked anyway, and how far apart those asks are.
//
// It is the net under a dropped ring and nothing else, so it is chosen by what a dropped ring may
// cost and by what an ask costs. **The ask is the expensive side**: a blind read that meets an
// answer on its way in is the failure this task is about, thirty seconds and the rest of the
// wake, and each ask is exposed to it for the length of one command, a few tens of milliseconds
// in every record there is (a read asked at +247 ms and answered at +386 was the longest). At
// 50 ms apart a silent connection was exposed all of the time, and it failed at nearly every
// wake. At a second apart it is exposed for a few hundredths of the time, and not at all in its
// first second - and meshmaster.dk answers in under a second (`docs/bench.md` §13: *a 200 in
// under a second, every time*), so a call that is answered at the usual speed never makes one.
// **The dropped ring is the cheap side**: it needs eight events queued inside about 160 ms, which
// a download can do and an answer of two pieces cannot; it then costs the wait once, and a second
// is small against the fifteen a piece is given (`core/net/http_over_tls.h`, kDefaultPieceMs) and
// the two minutes a range is (`core/net/download.h`). A shorter figure buys back part of a second
// in a case nobody has seen and pays for it in the one everybody has. TO BE SET ON THE BENCH
// (docs/bench.md §13): the time of the first ring in the records of a unit's calls is the figure.
constexpr std::uint32_t kUnannouncedAskMs = 1000;

// The step of the wait for a ring or the close. The events come from another task, so every step
// blocks (`interfaces/clock.h`); five milliseconds is what the poll before this task stepped by.
constexpr std::uint32_t kReadWaitStepMs = 5;

// How many bytes a read asks for with `unread` announced and `room` at the caller's: the rule's
// first sentence, as arithmetic. 0 with nothing announced - which is *do not ask*.
constexpr std::size_t readFor(std::uint32_t unread, std::size_t room) {
  return unread < room ? (unread < kReadAtMost ? unread : kReadAtMost)
                       : (room < kReadAtMost ? room : kReadAtMost);
}

// What one ask of the modem came back as.
enum class AskEnd : std::uint8_t {
  kNotAsked = 0,  // a call of this boot went unanswered earlier: the door is shut
  kBytes = 1,     // `bytes` of them, into the caller's buffer
  kNothing = 2,   // the modem holds nothing: `+SQNSRECV: <id>,0`, or `+CME ERROR: 4`
  kFailed = 3,    // anything else, the library giving up on the command included
};

struct ReadAnswer {
  AskEnd end = AskEnd::kNotAsked;
  std::size_t bytes = 0;
  // For kFailed, what the record wants of it: the library's own state for the command, the
  // `+CME ERROR` number (below zero for none), the type of the library's response as it was left,
  // and the count in it (below zero when it held none).
  std::uint8_t state = 0;
  int cme = -1;
  std::uint8_t held_type = 0;
  int held_count = -1;
};

// The one thing the rule needs of a modem: one read of at most `want` bytes into `out`.
class ModemReads {
 public:
  virtual ReadAnswer ask(std::uint8_t* out, std::size_t want) = 0;

 protected:
  ~ModemReads() = default;
};

// Up to `max` bytes of the connection in progress into `out`, by the rule above:
// interfaces::TlsSocket::receive, for a socket whose rings and close reach `rotation`. `record`
// may be nullptr.
interfaces::TlsRecv receiveAnnounced(ModemReads& modem, SocketRotation& rotation,
                                     interfaces::Clock& clock, CallRecord* record,
                                     std::uint8_t* out, std::size_t max, std::size_t* got,
                                     std::uint64_t deadline_ms);

}  // namespace net
}  // namespace core
