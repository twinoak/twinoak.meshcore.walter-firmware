// interfaces::Http over interfaces::TlsSocket (task p3-02): the roots made sure of
// (core/net/trust.h), a connection to the host with the chain held to the host's root, the
// request head written (core/net/http1.h), the body sent, the response parsed as it arrives in
// pieces of at most kReceiveBytes. The firmware's only implementation of interfaces::Http, and
// the host tests' too (host_test/sim/fake_http.h is this class over a scripted socket), so that a
// test of the client or the download runs through the same parser the board does.
//
// -- one connection for a wake (task p26-02) ----------------------------------------------------
//
// Until that task one request was one connection: the head said `Connection: close` and every way
// out of request() closed. An ordinary wake makes some five calls and so made as many TLS
// handshakes over LTE-M, seconds each, and a download made one for every 64 kB. Now:
//
//   **A connection is kept for the next call** when the call on it came back whole and the
//   connection can carry another: the answer ended by its own framing, it is HTTP/1.1, it did
//   not say `Connection: close` (`ResponseParser::mayBeKept`), its status is below 400, nothing
//   came behind its last byte, the modem has announced nothing more, and the modem has not said
//   the other end closed. Anything else closes, as every call did before.
//
//   **One connection at a time.** A call to another host, port or root closes the kept one first.
//
//   **A kept connection is not trusted.**
//     - One the modem has said the other end closed is not used: it is closed here and a new one
//       is opened. That is no failure of anything and is counted (`found_closed`), not listed.
//     - One on which the modem has announced bytes nobody asked for is not used either: those
//       bytes belong to no call, and they are written into the record of the call that found
//       them rather than read in its name (core/net/call_record.h, `LeftOver`).
//     - **A call on a kept connection that fails before a byte of its answer came is made once
//       more, on a new connection.** Once, inside the same deadline - so no bound of a call or of
//       a wake moves - and only for the four ends a connection that had gone can have: the
//       request did not go out, the connection closed, the socket failed, nothing came in the
//       time a piece is given. Not where a call into the modem's library went unanswered: the
//       modem is then not asked again in this boot (task p24-01) and a second try could only say
//       so. The server may have had the first copy; `tasks/phase-26/reports/02.md` has, for each
//       kind of call this firmware makes, why a second copy is harmless.
//     - After a byte of an answer, a failure is a failure, as before.
//     - A call on a connection opened for it is never made again here.
//
//   **Closed from this end** by hangUp(): before the sleep and wherever the modem is taken down
//   (core/uplink/policy.h), when an exchange with the server is over, and before a step of an
//   update or of a session, which keep the board away from the server for minutes
//   (components/agent/firmware_jobs.cpp). And by request() itself when a call fails in any way.
//
// Out of scope, on purpose: two connections at once, a second request sent before the first is
// answered, a connection kept over a sleep.
//
// Deadlines: `total_ms` bounds the whole - connect, send, every receive - and `piece_ms` bounds
// the wait for the next piece of the response. Each receive is given the sooner of the two.
// Zero means the defaults below.
//
// A sensitive request (task p4-03; interfaces/http.h, HttpRequest::sensitive): the head this
// object writes carries the credential, and it is the one copy below the caller's that this
// firmware can reach - the modem's own UART buffer is the library's. So the head is wiped the
// moment it is on the wire and again on every way out of request(), and host_test/core/net/
// test_client.cpp reads this object back to see no byte of the credential left in it.
#pragma once

#include <cstddef>
#include <cstdint>

#include "core/net/call_record.h"
#include "core/net/http1.h"
#include "core/net/trust.h"
#include "core/net/url.h"
#include "interfaces/clock.h"
#include "interfaces/http.h"
#include "interfaces/tls_socket.h"

namespace core {
namespace net {

// One receive from the modem is at most 1500 bytes (WalterModem.h, socketReceive: "buf_size
// ... 64-1500"); the socket implementation caps there, so a larger buffer buys nothing.
constexpr std::size_t kReceiveBytes = 1500;

// How long one request may take when the caller does not say. A small request to the server is
// a connect (seconds over LTE-M), a handshake (seconds), and a few KB; sixty is generous and is
// what bounds a `http get` on the console. TO BE SET ON THE BENCH.
constexpr std::uint32_t kDefaultTotalMs = 60000;

// How long to wait for the next piece of a body before the connection is given up. The modem
// hands bytes over as they arrive; fifteen seconds of nothing on an LTE-M link that was working a
// moment ago is a stalled connection. TO BE SET ON THE BENCH.
constexpr std::uint32_t kDefaultPieceMs = 15000;

class HttpOverTls final : public interfaces::Http {
 public:
  // `trust` may be nullptr in a test that does not care about the slots; in the firmware it is
  // the loader, and ensure() runs before every connection (and costs nothing after the first).
  HttpOverTls(interfaces::TlsSocket& socket, TrustLoader* trust, interfaces::Clock& clock);

  void request(const interfaces::HttpRequest& request, interfaces::HttpWantedHeader* wanted,
               std::size_t wanted_count, interfaces::HttpResponse* response,
               interfaces::HttpBodySink& sink) override;

  // The connection a call left open is closed from this end (the header). Harmless when none is.
  void hangUp() override;
  // Whether a connection is being kept for the next call.
  bool keeping() const { return kept_; }

  // Counters, for the console, `agent calls`, the report and the tests. `connects()` is every
  // connection this object asked the socket for, whether it opened or not.
  std::uint32_t requests() const { return requests_; }
  std::uint32_t connects() const { return connects_; }
  interfaces::HttpConnections connections() const override;

  // Where what the modem said in the request now running is written down (task p15-02,
  // core/net/call_record.h), or nullptr - the default - to write nothing. This object fills in
  // what it knows itself: the request going out, its bytes, and how the call ended. The socket
  // layer below fills in the receiving side and is handed **the same object**, which is the whole
  // of the wiring (main/main.cpp, and host_test/sim/fake_http.h for the tests).
  //
  // **Not a member.** The record is a hundred bytes, and a hundred bytes of `.bss` move
  // `_heap_start` and with it the heap the kept scratch is carved out of - the margin rail R22
  // holds, which has 988 bytes in it (docs/ARCHITECTURE.md §14; phase 13's follow-up says the
  // next task that adds static storage makes room first, and task p14-01 had already spent the
  // room in the scratch). So the firmware takes it from the heap at boot, as it does the
  // library's runner, and this object holds the pointer.
  void recordInto(CallRecord* record) { record_ = record; }
  CallRecord* record() const { return record_; }

 private:
  // The head's bytes to zero, through a volatile so the write is not elided (a sensitive
  // request's credential, task p4-03).
  void wipeHead();

  // What one try at a request came to.
  struct Try {
    interfaces::HttpOutcome outcome = interfaces::HttpOutcome::kOk;
    bool on_kept = false;     // it went over the kept connection
    bool a_byte_came = false; // a receive returned at least one byte of an answer
    std::size_t past_the_end = 0;  // bytes behind the last byte of the answer, in the same read
  };
  // One try: the head, the connection (the kept one or a new one), the request out, the answer
  // in. Leaves the connection as it is; request() decides what becomes of it.
  Try once(const interfaces::HttpRequest& request, interfaces::HttpWantedHeader* wanted,
           std::size_t wanted_count, interfaces::HttpResponse* response,
           interfaces::HttpBodySink& sink, std::uint64_t deadline, std::uint32_t piece_ms);
  // Whether the kept connection is to this request's host, port and root.
  bool keptIsFor(const interfaces::HttpRequest& request) const;
  void rememberKept(const interfaces::HttpRequest& request);

  interfaces::TlsSocket& socket_;
  TrustLoader* trust_;
  interfaces::Clock& clock_;
  ResponseParser parser_;
  CallRecord* record_ = nullptr;
  char head_[kRequestHeadBytes];
  std::uint8_t rx_[kReceiveBytes];
  std::uint32_t requests_ = 0;
  std::uint32_t connects_ = 0;
  // The kept connection (task p26-02): whom it is to, which socket it took, and the counts.
  // The host is held whole and compared whole - a kept connection's chain was verified for
  // exactly this name, and a call to any other name opens its own.
  std::uint32_t opened_ = 0;
  std::uint32_t over_kept_ = 0;
  std::uint32_t found_closed_ = 0;
  std::uint32_t made_again_ = 0;
  std::uint16_t kept_port_ = 0;
  std::uint8_t kept_root_ = 0;
  std::uint8_t kept_socket_ = 0;
  bool kept_ = false;
  char kept_host_[kMaxHostLength + 1] = {};
};

}  // namespace net
}  // namespace core
