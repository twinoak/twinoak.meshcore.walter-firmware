// interfaces::TlsSocket and interfaces::TlsStore over `walter-modem` (task p3-02): the modem's own
// TLS over one of its sockets, and its certificate slots and TLS profiles. Thin on purpose, like
// walter_uplink.cpp: each method is the library calls and the mapping of their results, because
// nothing here can be tested without a SIM and a tower. HTTP itself is core/net/http1.h over this
// socket, tested on the host.
//
// -- the library's sockets, read at 1.5.0 -----------------------------------------------------
//
//   socketConfig(id, pdp, mtu, exchange_timeout, conn_timeout, send_delay)   AT+SQNSCFG
//   socketConfigExtended(id, ring_mode, recv_mode, ...)                      AT+SQNSCFGEXT
//   socketConfigSecure(id, true, tls_profile)                                AT+SQNSSCFG
//   socketDial(id, TCP, port, host)                                          AT+SQNSD (command mode)
//   socketSend(id, buf, n, rai)                                              AT+SQNSSENDEXT, n <= 1500
//   socketReceive(id, buf, n)                                                AT+SQNSRECV, n <= 1500
//   socketClose(id)                                                          AT+SQNSH
//   setSocketEventHandler                                                    +SQNSRING, +SQNSH as events
//
// Every one of them blocks the way walter_uplink.h describes (a condition variable with no
// timeout of its own; the command task gives up after CONFIG_WALTER_MODEM_CMD_TIMEOUT_MS), so a
// deadline is checked before each call and an overrun is a late return, never a corruption.
//
// **Two sockets, turn and turn about, and the second one has to be asked for** (task p8-03).
// Consecutive connections must not share a socket id, because a close belonging to the
// connection before this one arrives after this one has been opened (core/net/socket_rotation.h
// has the fault and the rule). The modem has six sockets and the library's
// WALTER_MODEM_MAX_SOCKETS is 6 - but the new API can reach only one of them without asking:
// WalterModemSocket (WalterModem.h) default-initialises `id = 1` for all six entries of
// `_socketSet` and `_socketGet(id)` returns the first entry whose id matches, so socketConfig(1)
// finds entry 0 and socketConfig(2..6) find nothing (NO_FREE_SOCKET, returned without a command
// going out). The only thing that renumbers an entry is `_socketReserve()`
// (proto/WalterSocket.cpp), which takes the topmost FREE entry and gives it `id = i + 1`, and
// the only public way to it is the **deprecated** socketConfig(rsp, cb, args, ...) overload with
// no id. Which id it handed out cannot be read back - the wrapper writes it into
// `rsp->data.profileId` and `_queueModemCMD` then does `*(cmd->rsp) = {}` - so the id is found
// by asking for 6 down to 2 with the new overload and taking the first that is accepted, which
// costs nothing for the ids no entry carries. One reserve per modem start; when the library will
// give none, the rotation runs on one id and its owed-close rule alone.
//
// **Every socketConfig here is the current signature; the one deprecated call is a reserve.**
// The overload above also logs a `DEPRECATION` line at warning level, and it was the one line of
// the first unit's console that looked like a firmware mistake (the review of phase 8). It is
// not: the firmware makes no other deprecated call of the library, so walter_tls.cpp silences
// that tag where the reserve is made and says why.
//
// **A failed dial does not say why.** AT+SQNSD answers ERROR whether the name did not resolve,
// the TCP connection was refused or the TLS handshake failed; the library's WMURCSocketConnRC
// (TLS_ERROR and friends) is declared and never set at 1.5.0. So open() answers kDialRefused and
// the console says so in those words; docs/bench.md §13 is where a host with a wrong root is
// shown to be refused.
//
// **Received bytes are binary-safe.** `+SQNSRECV: <id>,<len>` is followed by exactly `len` raw
// bytes and the library's parser reads them by count (WalterModem.cpp, _parseRxData's
// "payload with a known total size"), so a CR LF inside an image does not end anything. The
// modem's HTTP receive (AT+SQNHTTPRCV) is the one that is *not*: the library omits the size (a
// "known bug: CME ERROR 4") and then reads until "\r\nOK\r\n", which a binary body can contain.
// One more reason the download is over sockets.
//
// **A read asks for what the modem announced, and for nothing before it announced anything**
// (task p25-01). `receive()` below is core/net/announced_reads.h's loop over one `socketReceive`:
// the sizes and the moments are decided there, with no modem in it, and tested on the host. What
// this file adds is the mapping of the library's answer - bytes, *nothing held* in its two
// spellings, or a failure with what the library's response was left holding.
//
// **A connection may outlive a call** (task p26-02). The transport keeps the connection of a call
// that was answered for the next call to the same server, so open() and close() are no longer
// one of each a request: several requests are sent and received between them. Three things here
// follow from that. `peerClosed()` and `unread()` are what the transport asks of a kept
// connection before it trusts it - the close and the rings come from the library's event task
// whether or not a call is in progress, and the rotation holds both. `hangUp()` is the close of
// a connection the other end was **not** going to close: no `+SQNSH` is on its way for it, so
// nothing is owed, where close() goes on owing one for a connection whose answer said
// `Connection: close` or that failed. And a connection whose modem has been taken down is
// simply forgotten: its sockets went with it, and no command is sent to a modem that is off.
// **What a GM02SP does with a connection the other end closed while nothing was asked, and
// whether it raises a `+SQNSH` of its own for an AT+SQNSH, no board has shown**
// (docs/bench.md); the accounting is right either way - a close that does arrive for an id
// nothing is owed on is cleared by the next connection on that id.
//
// **A receive that failed with the close seen is the other end hanging up, and costs one command
// timeout.** Task p15-03 asked the modem once more at that moment, on the chance that it still
// held the answer the failed command never brought back; the unit made that ask 35 times in a
// night of v0.1.8 and every one came back at once with `+CME ERROR: 4` - the bytes are gone by
// then - while a second command sent straight after one the modem did not answer can hang as
// well. Task p15-05 took it out: `receive()` below answers kClosed when the close has been handed
// over and kError when it has not, which is what this socket did before that task.
#pragma once

#include <cstddef>
#include <cstdint>

#include "core/net/call_record.h"
#include "core/net/socket_rotation.h"
#include "interfaces/clock.h"
#include "interfaces/tls_socket.h"
#include "modem/walter_uplink.h"

namespace modem {

// The socket every entry of the library's set carries by default, and so the one that needs no
// reserve (see above). The first of the two the rotation turns between.
constexpr int kSocketId = 1;

// The PDP context the sockets live in: the one core/uplink defined (walter_uplink.cpp).
constexpr int kSocketPdpContext = 1;

// Where the second id is looked for: the ids `_socketReserve()` can have handed out, highest
// first (it takes the topmost FREE entry, so a fresh set yields WALTER_MODEM_MAX_SOCKETS). Each
// one the library does not carry costs a local false and no AT command.
constexpr int kSecondSocketHighest = 6;
constexpr int kSecondSocketLowest = 2;

// AT+SQNSCFG's parameters. The packet size the modem's stack sends with: 1500 is the Ethernet
// MTU and the most the command allows; our requests are a few hundred bytes. The exchange
// timeout (seconds of silence before the modem closes the socket itself) is 0, disabled: the
// deadlines are this firmware's (core/net/http_over_tls.h). The send delay is how long the modem
// waits to coalesce writes; 0 ms, send at once.
constexpr std::uint16_t kSocketPacketBytes = 1500;
constexpr std::uint16_t kSocketExchangeTimeoutS = 0;
constexpr std::uint16_t kSocketSendDelayMs = 0;

// The connect timeout: the modem's own bound on AT+SQNSD, in seconds (the library sends it to
// `AT+SQNSCFG` in tenths, proto/WalterSocket.cpp). **Twenty, so that the modem answers a dial
// before the library gives up on it.**
//
// It was thirty until task p24-01, "so that the library's command timeout (30 s) is not what ends
// a dial" - and it did the opposite. Two timers of the same thirty seconds, and the library's
// starts first: on a dial that found nothing the library gave up first, the modem's own `ERROR`
// arrived a moment later and finished a command nobody was waiting for any more, and from then on
// every call into the library waited for ever. That is how the unit in service came to be awake
// for forty-six hours from 27 December 2026 (core/uplink/modem_calls.h has the four steps). What
// it is measured against: the first connection of a wake took 10.6 s on a good signal.
//
// The assertion holds the ten seconds between the two, so that neither this figure nor the
// library's Kconfig value can be moved back onto the other.
constexpr std::uint16_t kSocketConnectTimeoutS = 20;
constexpr std::uint32_t kDialAnsweredBeforeLibraryMs = 10000;
static_assert(kSocketConnectTimeoutS * 1000u + kDialAnsweredBeforeLibraryMs <=
                  kLibraryCommandTimeoutMs,
              "the modem's own bound on a dial must end at least ten seconds before the library's "
              "command time-out does: a dial that finds nothing has to be answered by the modem, "
              "not given up on by the library (27 December 2026, core/uplink/modem_calls.h)");

// (There was a kReceivePollMs here, 50: how often the modem was asked for bytes it had not
// announced. Task p25-01 took the poll out - a read now asks for what the modem's rings have
// announced and for nothing before one, and what is left of asking blind is
// core/net/announced_reads.h's kUnannouncedAskMs, a second.)

// The most one socketReceive returns (WalterModem.h: "64-1500").
constexpr std::size_t kSocketReceiveMax = 1500;

class WalterTlsSocket final : public interfaces::TlsSocket {
 public:
  WalterTlsSocket(const WalterUplink& uplink, interfaces::Clock& clock)
      : uplink_(uplink), clock_(clock), rotation_(clock) {
    rotation_.useIds(kSocketId, 0);
  }

  interfaces::TlsOpen open(const char* host, std::uint16_t port, std::uint8_t root,
                           std::uint64_t deadline_ms) override;
  bool isOpen() const override { return open_; }
  bool send(const std::uint8_t* data, std::size_t size, std::uint64_t deadline_ms) override;
  interfaces::TlsRecv receive(std::uint8_t* out, std::size_t max, std::size_t* got,
                              std::uint64_t deadline_ms) override;
  void close() override;
  // A call into the library went unanswered in this boot: the door is shut (walter_door.h).
  bool modemUnanswered() const override { return !uplink_.door().open(); }

  // -- a connection kept between two calls (task p26-02, core/net/http_over_tls.h) --------------
  // The `+SQNSH` of the connection that is open has been handed over.
  bool peerClosed() const override { return open_ && rotation_.closedSeen(); }
  // What the modem's rings have announced on it and no receive has taken.
  std::size_t unread() const override { return open_ ? rotation_.announced() : 0; }
  // AT+SQNSH for a connection the other end was not going to close: nothing is owed for it.
  void hangUp() override;

  // The rotation, for the console's counters and so that the library's event handler can reach
  // it: the handler is given `this` as its argument and nothing here is a global any more.
  core::net::SocketRotation& rotation() { return rotation_; }
  const core::net::SocketRotation& rotation() const { return rotation_; }

  // Where this socket writes down what the modem said in the call now running (task p15-02,
  // core/net/call_record.h). The transport above owns the record and fills in the request going
  // out and how the call ended; this layer fills in the receiving side, because that is where it
  // happens. nullptr - the default - records nothing, which is what `core/update/tls_check.h`'s
  // handshake on its own and any build without the record wants.
  void recordInto(core::net::CallRecord* record) { record_ = record; }

  // -- from the task that delivers the modem's socket events ---------------------------------
  // The ring and the close, into the record, for the id the connection in progress is on. An
  // event for another id is the rotation's business and not this record's (socket_rotation.h).
  void noteRing(int id, std::uint16_t announced);
  void noteClose(int id);

 private:
  // AT+SQNSH for the connection that is open, when the modem can still be asked.
  void sayClose();
  bool before(std::uint64_t deadline_ms) const { return clock_.nowMs() < deadline_ms; }
  // The one door into the library, which is the uplink's (modem/walter_door.h).
  WalterDoor& door() const { return uplink_.door(); }
  // What open() answers for a step that failed: the step's own word, or - where the call was one
  // the library timed out - that the modem did not answer.
  interfaces::TlsOpen orUnanswered(interfaces::TlsOpen otherwise) const {
    return modemUnanswered() ? interfaces::TlsOpen::kModemUnanswered : otherwise;
  }

  // AT+SQNSCFG for `id` with this firmware's parameters. False when the library carries no entry
  // with that id (no command goes out) or the modem refused.
  bool configure(int id);

  // A second socket id out of the library, once per modem start (the header). 0 when it would
  // not give one. Leaves the rotation holding whatever it got.
  void askForASecondSocket(std::uint64_t deadline_ms);

  const WalterUplink& uplink_;
  interfaces::Clock& clock_;
  core::net::SocketRotation rotation_;
  core::net::CallRecord* record_ = nullptr;
  bool handler_set_ = false;
  bool asked_for_a_second_ = false;
  bool open_ = false;
  // Whether the other end has given this connection a byte: what decides, at close(), whether a
  // close is on its way and so whether this id owes one (core/net/socket_rotation.h).
  bool received_ = false;
};

class WalterTlsStore final : public interfaces::TlsStore {
 public:
  WalterTlsStore(const WalterUplink& uplink, interfaces::Clock& clock)
      : uplink_(uplink), clock_(clock) {}

  bool writeRoot(std::uint8_t slot, const char* pem, std::uint64_t deadline_ms) override;

  // **The one call in this firmware that configures a TLS profile.** It validates the chain and
  // the host name (the library's URL_AND_CA level), TLS 1.2, against the certificate in `slot`,
  // and takes no argument that could ask for less. host_test/core/net/test_trust_rail.cpp and
  // tools/verify.sh hold that this is the only place.
  bool configureProfile(std::uint8_t profile, std::uint8_t slot, std::uint64_t deadline_ms) override;

 private:
  const WalterUplink& uplink_;
  interfaces::Clock& clock_;
};

}  // namespace modem
