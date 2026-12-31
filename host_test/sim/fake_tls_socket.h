// interfaces::TlsSocket and interfaces::TlsStore on the host (task p3-02): a socket to a scripted
// server (scripted_server.h) that behaves like the modem's - a connection costs time, bytes come
// in pieces of at most 1500 (or of any size a test sets, down to one), a connection can drop after
// N bytes of a body or stall for ever - and refuses a host whose scripted chain does not end at
// the root it was asked to verify against, which is what makes the trust rail a thing the tests
// can see rather than a sentence.
//
// **It is also the modem's socket layer** (task p8-03), which is the habit that made the second
// HTTPS request of a wake fail on the first unit: a connection is on a socket id, the server's
// close is an *event* on that id, and the library can be **late** with it - the `+SQNSH` is
// queued by the URC parser and dispatched by the event task a moment later, by which time the
// next connection has been opened. `close_event_lateness` is how late, counted in connections,
// and the socket drives the same core::net::SocketRotation the board's does. `as_v0_1_0` puts
// v0.1.0's rule back - one socket for every connection, the close flag cleared by every open,
// no debt - so that the test which shows the fault keeps showing it.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "core/net/announced_reads.h"
#include "core/net/call_record.h"
#include "core/net/socket_rotation.h"
#include "fakes/fake_clock.h"
#include "interfaces/tls_socket.h"
#include "sim/modem_library.h"
#include "sim/scripted_server.h"

namespace sim {

// The two sockets the fake turns between, and the one v0.1.0 used for everything.
constexpr int kFirstSocketId = 1;
constexpr int kSecondSocketId = 2;

// How many closes can be in flight at once: one per socket, and room to see a mistake.
constexpr std::size_t kKeptCloses = 4;

class FakeTlsSocket final : public interfaces::TlsSocket {
 public:
  FakeTlsSocket(ScriptedServer& server, fakes::FakeClock& clock)
      : server_(server), clock_(clock), rotation_(clock) {
    // The modem has six sockets; the fake is not held to the one the library's own bookkeeping
    // can reach without asking (components/modem/walter_tls.h), so it takes the two the fault
    // report named. A test that wants the degraded case calls rotation().useIds(1, 0).
    rotation_.useIds(kFirstSocketId, kSecondSocketId);
  }

  // -- the library behind it (task p24-01, sim/modem_library.h) --------------------------------
  // The modem's library, when the bench has a modem: the dial, each send, each receive and the
  // close are calls into it, through the one door and under the rule that door holds. nullptr -
  // every bench that is a socket and a server and nothing else - is a socket with no library
  // behind it, which behaves as it always did.
  ModemLibrary* library = nullptr;
  bool modemUnanswered() const override {
    return library != nullptr && library->calls != nullptr && !library->calls->mayAsk();
  }

  // -- the script ----------------------------------------------------------------------------
  bool no_uplink = false;         // open() answers kNoUplink
  bool refuse_tls = false;        // every handshake fails, whatever the root
  bool dial_opaque = false;       // failures answer kDialRefused, as the modem's library does
  std::uint32_t connect_ms = 800; // a connect and a handshake over LTE-M
  std::uint32_t piece_ms = 20;    // what one piece costs
  std::size_t piece_bytes = 1500; // the most one receive() returns
  // The connection drops after this many *body* bytes of the request numbered `drop_at_request`
  // (0-based, counted over this socket's life; -1 for never). After the drop the request counter
  // goes on, so the retry gets a whole answer.
  int drop_at_request = -1;
  std::uint64_t drop_after_body_bytes = 0;
  // The connection drops after this many bytes of the *response* (headers included): for the
  // parser's "closed mid-headers" cases. -1 for never.
  long drop_after_response_bytes = -1;
  bool stall = false;             // nothing ever arrives: receive() runs to its deadline

  // -- the modem's socket layer (task p8-03) -------------------------------------------------
  // How late the library delivers a connection's close, counted in connections. 0 is at once -
  // a well-behaved stack, and what every test written before p8-03 gets. 1 is after the *next*
  // connection has been opened and its flags cleared, which is what the board did; 2 is after
  // the one after that, which with two ids is the same id coming round again. A drop in the
  // middle of a body is never late: that close *is* the connection ending, not this race.
  int close_event_lateness = 0;
  // v0.1.0's rule: one socket id for every connection, the close flag cleared by every open,
  // no owed closes. The second request then fails exactly as it did on the first unit on
  // 6 November 2026 - `the request did not go out`.
  bool as_v0_1_0 = false;
  // A modem that never reports a close at all: the `+SQNSH` of every connection the firmware
  // closed itself is lost. The library queues socket events eight deep with no wait and drops
  // what does not fit, and its event task takes one event per 20 ms
  // (core/net/socket_rotation.h), so a response that rings often enough loses one - and if the
  // one lost is the close, that id is owed a close that is never coming. The review's S2, and
  // what task p9-02 bounds. A drop in the middle of a body is still delivered: that close *is*
  // the connection ending, not this race.
  bool close_event_lost = false;

  // -- the modem's buffer, read by the board's own loop (task p25-01) -------------------------
  // Everything above makes this class the *peer* of the board's receive loop: one receive() here
  // stands for the whole loop of asks there, and its record has receives and no ring - a call that
  // came back, and nothing about how. Since task p25-01 that loop is in core/
  // (core/net/announced_reads.h) - what a read asks for and when - and with `modem_reads` this
  // socket **runs it**, over a modem that is modelled and not merely quoted: the response reaches
  // the modem in pieces at their own times, each piece is announced by a ring the library hands
  // over a moment later, the server's close follows the last piece, and every ask is one
  // `AT+SQNSRECV=<id>,<want>` answered out of what the modem held when the command arrived.
  //
  // **Every record of a ring, a failed receive or a close at its own time comes from here** (task
  // p26-04). The knobs of task p15-02 that quoted those things to the record beside the loop -
  // so many receives *nothing buffered yet*, then one that hung, a ring and a close at set
  // moments - are gone: a board on this firmware could not write the records they made.
  //
  // With it on, `piece_ms` and `close_event_lateness` are not read. `piece_bytes` is still the
  // most one read returns, `stall` and the server's `no_response` are still a response that never
  // arrives (no piece, no ring, no close), a drop still cuts the response short, and
  // `close_event_lost` is still a close the library never hands over.
  bool modem_reads = false;
  // The pieces the response reaches the modem in: how long after the piece before it (the first:
  // after the request was whole on the wire) and how many bytes. What they do not cover arrives
  // behind them in pieces of `segment_bytes`, `segment_gap_ms` apart - so an empty list is a
  // response in segments, the first of them `first_arrival_ms` after the request.
  struct Arrival {
    std::uint32_t after_ms = 0;
    std::size_t bytes = 0;
  };
  std::vector<Arrival> arrivals;
  std::uint32_t first_arrival_ms = 240;
  std::size_t segment_bytes = 1500;
  std::uint32_t segment_gap_ms = 20;
  // The last this-many bytes of every response arrive as a piece of their own, `segment_gap_ms`
  // behind the rest; 0 for no such piece. It is the unit's failing shape for any answer, whatever
  // its length: 815 bytes and then 5.
  std::size_t tail_bytes = 0;
  // The server's close, this long after the last piece.
  std::uint32_t close_gap_ms = 20;
  // How long after the modem's own line the library hands an event over: its event task takes
  // one event a loop, a `vTaskDelay(10)` and 10 ms more before the dispatch (`WalterModem.cpp`,
  // `_eventProcessingTask`). The unit's records have the first ring about 14 ms behind the read
  // that met it (30 December 2026: asked at +245 ms, rings at +259 and +279).
  std::uint32_t handed_over_ms = 15;
  // The ring the library drops, counted from 0 over the connection's rings; -1 for none. Its
  // queue is sent to without waiting (core/net/socket_rotation.h, *A lost close...*).
  int ring_never_handed = -1;
  // What one answered command costs: a UART round trip.
  std::uint32_t ask_ms = 10;
  // **A read whose answer came whole and whose `OK` did not** (task p26-04): the record of
  // 31 December 2026, and what it was (`tasks/phase-26/README.md`: the library's parser lost the
  // `OK` when a read of the UART ended between the CR and the LF after the payload). Every read
  // the modem holds bytes for ends so: the library gives up after its whole time-out - past
  // whatever deadline the caller had, as its blocking call does - with its response holding the
  // answer and its count. Task p26-01 mended the parser; this is how a test has a receive that is
  // not answered, whatever the next reason for one is.
  bool loses_the_ok = false;
  // How long such a read stays out; 0 is the library's own command time-out.
  std::uint32_t lost_ok_ms = 0;
  // The modem answers a read it holds bytes for with this `+CME ERROR: n`; -1 for never. Not 4:
  // the board reads that one as *nothing buffered yet* (components/modem/walter_tls.cpp).
  int read_cme = -1;
  // **The reading of 30 December 2026, as a modem** (`tasks/phase-25/README.md`), which task
  // p26-01 found was not the cause; kept because it is the strictest modem the rule of
  // core/net/announced_reads.h can be held against: a read that asks for more than the modem held
  // when the read arrived is never answered - the count in the
  // modem's answer and the bytes behind it disagree, the library takes the `OK` for payload, and
  // the command runs out the library's whole time-out with the bytes gone. A read into a buffer
  // that is empty and stays empty for the length of the command is the exception: that one is
  // answered `+CME ERROR: 4`, as the unit's every blind poll was.
  bool unanswered_beyond_announced = false;
  // What the library's response is left holding when that happens, for the record: its type and
  // the count in it (-1 for none). Not known from any board; a test of the record's words gives
  // them.
  std::uint8_t failed_held_type = 0;
  int failed_held_count = -1;
  // v0.1.18's rule and every release's before it, kept so that the test which shows the fault
  // keeps showing it (as `as_v0_1_0` is, above): every read asks for 1500 or the caller's room
  // whatever the modem announced, and the modem is asked every 50 ms before anything has arrived.
  bool as_v0_1_18 = false;

  // -- a connection kept between two calls (task p26-02) ---------------------------------------
  // Whether a connection outlives an answer is the **server's** script (scripted_server.h,
  // `keeps_connections`): this socket asks it after every answer whether it hung up. A server
  // that did not leaves the connection open with no close on its way, and the next request sent
  // on it is answered like the first. What can go wrong with such a connection is scripted here.
  //
  // The server closes a connection nothing has been asked on for this long, counted from the
  // last byte read; 0 for never. The close is handed over as any other is - at once, or never
  // with `close_event_lost`, which is a connection that has gone and that nobody was told about.
  std::uint32_t server_idle_close_ms = 0;
  // The request numbered so (0-based, counted over this socket's life as `drop_at_request` is)
  // finds its connection gone, **when it is sent on a connection that has answered one before**:
  // the other end closed it and the modem said nothing. -1 for never.
  int kept_gone_at_request = -1;
  // What a request sent on a connection that has gone meets.
  enum class Gone : std::uint8_t {
    kSaysNothing = 0,     // the modem takes the bytes and nothing ever comes back
    kRefusesTheSend = 1,  // the modem answers the send with an error
    kClosesOnTheSend = 2, // the modem takes the bytes and then hands over the close
  };
  Gone gone = Gone::kSaysNothing;

  // What became of the connections, for a test to read: the requests each one took (answered or
  // not), in the order the connections were opened, and how many were put down by hangUp().
  std::vector<int> requests_on;
  int hang_ups = 0;
  // When each connection was open, on the world's clock: for a test that has to show that none
  // was at some moment - a sleep, a flash, a step of a session.
  struct Span {
    std::uint64_t from_ms = 0;
    std::uint64_t to_ms = 0;  // not read while `open`
    bool open = false;
  };
  std::vector<Span> spans;
  // Whether a connection was open inside the stretch from `from_ms` to `to_ms`. One closed at
  // the very millisecond the stretch begins, or opened at the one it ends, was not: a clock that
  // only moves in delays cannot tell those from *before* and *after*. With the two the same it
  // asks about that one moment.
  bool openDuring(std::uint64_t from_ms, std::uint64_t to_ms) const {
    for (const Span& span : spans) {
      const bool still = span.open;
      if (from_ms == to_ms) {
        if (span.from_ms <= from_ms && (still || span.to_ms > from_ms)) return true;
      } else if (span.from_ms < to_ms && (still || span.to_ms > from_ms)) {
        return true;
      }
    }
    return false;
  }

  bool peerClosed() const override;
  std::size_t unread() const override;
  void hangUp() override;

  // Every read asked of the modelled modem, over this socket's life: when (after the request went
  // out), for how many bytes, how many the modem held at that moment and how many came back.
  struct Read {
    std::uint32_t connection = 0;  // which connection of this socket's life, from 1
    std::uint32_t at_ms = 0;
    std::size_t asked = 0;
    std::size_t held = 0;
    std::size_t got = 0;
    bool before_a_ring = false;  // asked before the library had handed over any ring
    bool unanswered = false;
  };
  std::vector<Read> reads;

  // Where this socket writes what the modem said, as the board's does (`recordInto` of
  // components/modem/walter_tls.h). sim/fake_http.h hands it the transport's own record.
  void recordInto(core::net::CallRecord* record) { record_ = record; }

  // -- what happened -------------------------------------------------------------------------
  int opens = 0;
  int tls_failures = 0;
  int connect_failures = 0;
  int closes = 0;
  int requests = 0;        // requests that were answered (or dropped)
  std::uint64_t bytes_out = 0;  // delivered to the firmware
  std::uint8_t last_root = 0xFF;
  std::string last_host;
  std::vector<int> socket_ids;  // the id of each connection, in order
  int late_closes = 0;          // close events delivered at a later connection than their own

  // The rule the board runs, for a test to read (and to narrow to one id).
  core::net::SocketRotation& rotation() { return rotation_; }
  const core::net::SocketRotation& rotation() const { return rotation_; }

  // -- interfaces::TlsSocket -----------------------------------------------------------------
  interfaces::TlsOpen open(const char* host, std::uint16_t port, std::uint8_t root,
                           std::uint64_t deadline_ms) override;
  bool isOpen() const override { return open_; }
  bool send(const std::uint8_t* data, std::size_t size, std::uint64_t deadline_ms) override;
  interfaces::TlsRecv receive(std::uint8_t* out, std::size_t max, std::size_t* got,
                              std::uint64_t deadline_ms) override;
  void close() override;

 private:
  bool requestComplete() const;
  void answer();
  // Spends `cost` of the clock, bounded by the deadline; false when the deadline came first.
  bool spend(std::uint32_t cost, std::uint64_t deadline);

  // -- the socket layer -----------------------------------------------------------------------
  // The id this connection takes, with the rule's wait for a close the id still owes.
  int beginConnection(std::uint64_t deadline_ms);
  // Whether the connection in progress has been told its other end closed.
  bool closedNow() const;
  // The server closed: delivered now, or kept for the connection `close_event_lateness` later.
  void theServerClosed();
  // Every kept close whose connection has come.
  void deliverDueCloses();
  void deliverClose(int id);
  void endConnection();
  // -- a kept connection (task p26-02) --------------------------------------------------------
  // The request after an answered one, on the same connection: the script for one request back
  // to its beginning, with whatever the modem still held of the last answer in front.
  void beginNextRequest();
  // The server's idle close, when its time has come.
  void idleUntilNow();
  // The socket is closed at this end: AT+SQNSH, and the counts.
  void putDown();

  // -- the modelled modem (task p25-01) -------------------------------------------------------
  // What the modem and the library do as time passes, in order: a piece arriving in the modem's
  // buffer, a ring handed over by the library, the close handed over by the library.
  enum class Happens : std::uint8_t { kArrives, kRingHanded, kCloseHanded };
  struct Event {
    std::uint64_t at_ms = 0;
    Happens what = Happens::kArrives;
    std::size_t bytes = 0;
  };
  // The response into pieces and their rings, and the close behind them.
  void scheduleTheResponse();
  // Every event whose moment has come.
  void happenUntilNow();
  // The clock forward by `ms`, each event at its own moment on the way.
  void pass(std::uint32_t ms);
  // One `AT+SQNSRECV=<id>,<want>`.
  core::net::ReadAnswer askTheModem(std::uint8_t* out, std::size_t want);
  // v0.1.18's loop over the same modem (`as_v0_1_18`).
  interfaces::TlsRecv receiveAsV0118(std::uint8_t* out, std::size_t max, std::size_t* got,
                                     std::uint64_t deadline_ms);
  // The clock the board's loop is given: this world's, with the modem's events happening as it
  // waits.
  class ModemClock final : public interfaces::Clock {
   public:
    explicit ModemClock(FakeTlsSocket& socket) : socket_(socket) {}
    std::uint64_t nowMs() override { return socket_.clock_.nowMs(); }
    void delayMs(std::uint32_t ms) override { socket_.pass(ms); }
    void delayUs(std::uint32_t us) override { socket_.clock_.delayUs(us); }

   private:
    FakeTlsSocket& socket_;
  };
  class ModemAsks final : public core::net::ModemReads {
   public:
    explicit ModemAsks(FakeTlsSocket& socket) : socket_(socket) {}
    core::net::ReadAnswer ask(std::uint8_t* out, std::size_t want) override {
      return socket_.askTheModem(out, want);
    }

   private:
    FakeTlsSocket& socket_;
  };
  std::vector<Event> events_;
  std::size_t next_event_ = 0;
  std::size_t arrived_ = 0;       // bytes of the response in the modem's buffer, read or not
  bool bytes_gone_ = false;       // an unanswered read took what the modem held with it
  bool a_ring_handed_ = false;
  bool close_pending_ = false;    // the close is scheduled and has not been handed over

  ScriptedServer& server_;
  fakes::FakeClock& clock_;
  core::net::SocketRotation rotation_;
  core::net::CallRecord* record_ = nullptr;
  std::uint64_t went_out_ms_ = 0;    // when the request was whole on the wire
  bool open_ = false;
  std::string request_;
  std::vector<std::uint8_t> response_;
  std::size_t read_ = 0;
  std::size_t cut_at_ = 0;  // response_ is delivered up to here, then the connection "drops"
  bool answered_ = false;
  bool dropped_ = false;
  // Of the connection, where the two above are of the request (task p26-02).
  bool answered_on_connection_ = false;  // the other end has answered a request on it
  bool server_closed_ = false;           // the other end has closed it, handed over or not
  std::uint64_t last_read_ms_ = 0;       // when the last byte of an answer was handed out
  std::vector<std::uint8_t> carried_;    // what the modem held unread when the next request went
  int socket_id_ = 0;
  bool v010_closed_ = false;  // the one flag of the v0.1.0 rule
  std::uint32_t connections_ = 0;
  struct KeptClose {
    int id = 0;
    std::uint32_t due = 0;  // the connection number at which it is delivered
  };
  KeptClose kept_[kKeptCloses];
  std::size_t kept_count_ = 0;
};

class FakeTlsStore final : public interfaces::TlsStore {
 public:
  bool refuse_writes = false;
  bool refuse_profiles = false;
  int writes = 0;
  int profiles = 0;
  std::vector<std::uint8_t> written_slots;
  std::vector<std::pair<std::uint8_t, std::uint8_t>> configured;  // (profile, slot)
  std::vector<std::string> pems;

  bool writeRoot(std::uint8_t slot, const char* pem, std::uint64_t) override {
    if (refuse_writes) return false;
    ++writes;
    written_slots.push_back(slot);
    pems.push_back(pem != nullptr ? pem : "");
    return true;
  }
  bool configureProfile(std::uint8_t profile, std::uint8_t slot, std::uint64_t) override {
    if (refuse_profiles) return false;
    ++profiles;
    configured.push_back({profile, slot});
    return true;
  }
};

}  // namespace sim
