// One connection for a wake's calls (task p26-02), at the transport: core/net/http_over_tls.h over
// the fake socket and the scripted server.
//
// Until that task every request said `Connection: close` and every call paid a TLS handshake -
// seven calls in an ordinary wake, seven handshakes. What is held here:
//
//   * no request says `Connection: close`, and a call to the host, port and root of the call
//     before it goes over the connection that one left open;
//   * a connection is left open only by an answer that ended by its own framing and did not say
//     `Connection: close` - not by one with no framing, not by HTTP/1.0, not by a failure;
//   * **a kept connection is not trusted**: one the modem said was closed is not used, a call on
//     one that fails before a byte of its answer is made once more on a new connection - once -
//     and after a byte a failure is a failure;
//   * a download's ranges go over one connection, and go on over a new one when it is lost;
//   * and task p25-01's counts stay right with several answers on a connection: what was
//     announced for one answer is never asked for in the next call's name, and a leftover is in
//     the record.
//
// `host_test/agent/test_one_connection_for_a_wake.cpp` is the wake around it.
#include <doctest.h>

#include <string>
#include <vector>

#include "core/net/call_record.h"
#include "core/net/download.h"
#include "fakes/capture.h"
#include "net_bench.h"

using bench::has;
using bench::MemoryDownloadSink;
using bench::MemorySink;
using bench::NetBench;
using bench::patternBytes;
using core::net::Budget;
using core::net::DownloadResult;
using core::net::DownloadVerdict;
using core::net::kRangeBytes;
using core::net::Options;
using core::net::Result;
using core::net::Verdict;
using interfaces::HttpConnections;
using interfaces::HttpOutcome;
using Gone = sim::FakeTlsSocket::Gone;

namespace {

const char kHello[] = "https://server.example/hello";

// A bench whose server keeps a connection open for the next request, with one small file.
struct KeptBench : NetBench {
  KeptBench() {
    server().keeps_connections = true;
    server().serve("/hello", {'h', 'i', '!'});
    server().serve("/other", {'o', 'k'});
  }
  Result get(const char* url = kHello) {
    last.bytes.clear();
    return client.get(url, Options{}, last);
  }
  HttpConnections counts() const { return http.http.connections(); }
  std::string record() const {
    fakes::CaptureOut out;
    http.call_record.describe(out, "the call");
    return out.text;
  }
  MemorySink last;
};

const char* nameOf(Gone gone) {
  switch (gone) {
    case Gone::kSaysNothing: return "the modem takes the bytes and nothing comes back";
    case Gone::kRefusesTheSend: return "the modem refuses the send";
    case Gone::kClosesOnTheSend: return "the modem hands over the close behind the bytes";
  }
  return "?";
}

}  // namespace

TEST_CASE("no request carries Connection: close") {
  // Whatever the server does with its connections, a GET, a POST and a download's ranges.
  for (bool keeps : {false, true}) {
    NetBench b;
    b.server().keeps_connections = keeps;
    b.server().serve("/hello", {'h', 'i', '!'});
    const std::vector<std::uint8_t> file = patternBytes(2 * kRangeBytes + 100, 9);
    b.server().serve("/f.bin", file, "\"f\"");
    MemorySink body;
    CHECK(b.client.get(kHello, Options{}, body).verdict == Verdict::kOk);
    const char posted[] = "{\"a\":1}";
    MemorySink answer;
    (void)b.client.post(kHello, reinterpret_cast<const std::uint8_t*>(posted), sizeof posted - 1,
                        "application/json", Options{}, answer);
    MemoryDownloadSink sink;
    const DownloadResult r = b.download.fetch("https://server.example/f.bin",
                                              static_cast<std::uint32_t>(file.size()), Budget{}, sink);
    CHECK(r.verdict == DownloadVerdict::kComplete);
    REQUIRE(b.server().requests.size() == 5);
    for (const sim::SeenRequest& seen : b.server().requests) {
      CAPTURE(seen.path);
      CHECK_FALSE(seen.has("Connection"));
    }
  }
}

TEST_CASE("a call to the same host goes over the connection the call before it left open, and the counts say so") {
  KeptBench b;
  CHECK(b.get().verdict == Verdict::kOk);
  CHECK(b.last.text() == "hi!");
  CHECK(b.socket().isOpen());
  CHECK(b.http.http.keeping());
  CHECK(has(b.record(), "it went over a connection opened for it"));
  CHECK_FALSE(b.http.call_record.wentOverKept());

  CHECK(b.get("https://server.example/other").verdict == Verdict::kOk);
  CHECK(b.last.text() == "ok");
  CHECK(b.get().verdict == Verdict::kOk);
  CHECK(b.last.text() == "hi!");

  // Three calls, one handshake.
  CHECK(b.socket().opens == 1);
  CHECK(b.socket().closes == 0);
  REQUIRE(b.socket().requests_on.size() == 1);
  CHECK(b.socket().requests_on[0] == 3);
  const HttpConnections c = b.counts();
  CHECK(c.calls == 3u);
  CHECK(c.opened == 1u);
  CHECK(c.over_kept == 2u);
  CHECK(c.found_closed == 0u);
  CHECK(c.made_again == 0u);
  CHECK(b.http.call_record.wentOverKept());
  CHECK(has(b.record(), "it went over a connection kept from the call before it"));
  // The record of a call over a kept connection still names the socket it was on.
  CHECK(b.http.call_record.socketId() == b.socket().socket_ids[0]);

  // Hung up from this end: one AT+SQNSH, and no close owed by the id, because the other end was
  // not going to close - the next connection on it waits for nothing.
  b.http.hangUp();
  CHECK_FALSE(b.socket().isOpen());
  CHECK_FALSE(b.http.http.keeping());
  CHECK(b.socket().hang_ups == 1);
  CHECK(b.socket().closes == 1);
  CHECK_FALSE(b.socket().rotation().owes(b.socket().socket_ids[0]));
  // And again is nothing.
  b.http.hangUp();
  CHECK(b.socket().hang_ups == 1);

  const std::uint64_t before = b.clock.nowMs();
  CHECK(b.get().verdict == Verdict::kOk);
  CHECK(b.socket().opens == 2);
  CHECK(b.socket().rotation().owedWaits() == 0u);
  CHECK(b.clock.nowMs() - before < 2000u);
}

TEST_CASE("an answer that says Connection: close is not kept") {
  // The server every test before this task was written against: it says so in every answer.
  NetBench b;
  b.server().serve("/hello", {'h', 'i', '!'});
  MemorySink body;
  CHECK(b.client.get(kHello, Options{}, body).verdict == Verdict::kOk);
  CHECK_FALSE(b.socket().isOpen());
  CHECK_FALSE(b.http.http.keeping());
  CHECK(b.client.get(kHello, Options{}, body).verdict == Verdict::kOk);
  CHECK(b.socket().opens == 2);
  CHECK(b.socket().closes == 2);
  CHECK(b.socket().hang_ups == 0);
  CHECK(b.http.http.connections().over_kept == 0u);

  // And a server that keeps connections until it has answered two on one (nginx's
  // `keepalive_requests`): the second answer says close, and the third call opens its own.
  KeptBench k;
  k.server().requests_a_connection = 2;
  for (int i = 0; i < 5; ++i) {
    CAPTURE(i);
    CHECK(k.get().verdict == Verdict::kOk);
    CHECK(k.last.text() == "hi!");
  }
  CHECK(k.socket().opens == 3);
  CHECK(k.socket().requests_on == std::vector<int>{2, 2, 1});
  CHECK(k.counts().over_kept == 2u);
  CHECK(k.counts().made_again == 0u);
  CHECK(k.counts().found_closed == 0u);
}

TEST_CASE("an answer with no framing ends at the close and is not kept") {
  KeptBench b;
  sim::ServedFile raw;
  raw.bytes = patternBytes(5000, 4);
  raw.no_length = true;
  b.server().files["/raw"] = raw;
  CHECK(b.get().verdict == Verdict::kOk);  // a kept connection first, so that the next call is over one
  const Result r = b.get("https://server.example/raw");
  CHECK(r.verdict == Verdict::kOk);
  CHECK_FALSE(r.has_content_length);
  CHECK(b.last.bytes == raw.bytes);
  CHECK(b.socket().opens == 1);
  CHECK_FALSE(b.socket().isOpen());
  CHECK_FALSE(b.http.http.keeping());
  CHECK(b.get().verdict == Verdict::kOk);
  CHECK(b.last.text() == "hi!");
  CHECK(b.socket().opens == 2);
  CHECK(b.counts().made_again == 0u);
}

TEST_CASE("an HTTP/1.0 answer and an answer of 400 or more are not kept either") {
  {
    KeptBench b;
    b.server().raw_response = "HTTP/1.0 200 OK\r\nContent-Length: 2\r\n\r\nok";
    CHECK(b.get().verdict == Verdict::kOk);
    CHECK(b.last.text() == "ok");
    CHECK_FALSE(b.http.http.keeping());
    CHECK_FALSE(b.socket().isOpen());
  }
  {
    // *When a call fails in any way*: the server would have kept this one, and this end closes
    // it. The next call is on a new connection and is nobody's second try.
    KeptBench b;
    b.server().statuses["/gone"] = sim::StatusRule{404, "", "no"};
    CHECK(b.get().verdict == Verdict::kOk);
    const Result r = b.get("https://server.example/gone");
    CHECK(r.status == 404);
    CHECK(b.socket().opens == 1);
    CHECK_FALSE(b.http.http.keeping());
    CHECK_FALSE(b.socket().isOpen());
    CHECK(b.get().verdict == Verdict::kOk);
    CHECK(b.socket().opens == 2);
    CHECK(b.counts().made_again == 0u);
    CHECK(b.counts().found_closed == 0u);
  }
}

TEST_CASE("a call to another host, port or root closes the kept connection first") {
  KeptBench b;
  b.server().hosts.push_back(sim::ScriptedHost{"other.example", core::net::kRootIsrgX1});
  CHECK(b.get().verdict == Verdict::kOk);
  CHECK(b.socket().isOpen());

  CHECK(b.get("https://other.example/hello").verdict == Verdict::kOk);
  CHECK(b.socket().hang_ups == 1);
  CHECK(b.socket().opens == 2);
  CHECK(b.socket().last_host == "other.example");
  CHECK_FALSE(b.http.call_record.wentOverKept());

  // The same host on another port is another connection too.
  CHECK(b.get("https://other.example:8443/hello").verdict == Verdict::kOk);
  CHECK(b.socket().hang_ups == 2);
  CHECK(b.socket().opens == 3);
  // And back: one connection at a time, so never two open.
  CHECK(b.get("https://other.example:8443/hello").verdict == Verdict::kOk);
  CHECK(b.socket().opens == 3);
  CHECK(b.counts().over_kept == 1u);
  CHECK(b.counts().found_closed == 0u);
  CHECK(b.counts().made_again == 0u);
  CHECK(b.socket().requests_on == std::vector<int>{1, 1, 2});
}

TEST_CASE("a kept connection the modem said was closed is not used: the next call opens a new one and nothing failed") {
  KeptBench b;
  b.socket().server_idle_close_ms = 5000;
  CHECK(b.get().verdict == Verdict::kOk);
  CHECK(b.socket().isOpen());
  b.clock.advance(6000);

  const std::uint64_t before = b.clock.nowMs();
  const Result r = b.get();
  CHECK(r.verdict == Verdict::kOk);
  CHECK(r.outcome == HttpOutcome::kOk);
  CHECK(b.last.text() == "hi!");
  CHECK(b.socket().opens == 2);
  const HttpConnections c = b.counts();
  CHECK(c.found_closed == 1u);
  CHECK(c.made_again == 0u);
  CHECK(c.over_kept == 0u);
  // The request went out once: the server saw two, one a call.
  CHECK(b.server().requests.size() == 2);
  // It cost what a call on a new connection costs and no more.
  CHECK(b.clock.nowMs() - before < 2000u);
  const std::string said = b.record();
  INFO(said);
  CHECK(has(said, "it went over a connection opened for it"));
  CHECK_FALSE(has(said, "made again"));

  // Inside the idle time the connection is used.
  b.clock.advance(1000);
  CHECK(b.get().verdict == Verdict::kOk);
  CHECK(b.socket().opens == 2);
  CHECK(b.counts().over_kept == 1u);
}

TEST_CASE("a call on a kept connection that fails before a byte of its answer is made once more on a new connection, and not a third time") {
  for (Gone gone : {Gone::kSaysNothing, Gone::kRefusesTheSend, Gone::kClosesOnTheSend}) {
    CAPTURE(nameOf(gone));
    KeptBench b;
    b.socket().gone = gone;
    b.socket().kept_gone_at_request = 1;  // the second request finds its connection gone
    CHECK(b.get().verdict == Verdict::kOk);
    const std::uint64_t before = b.clock.nowMs();
    const Result r = b.get();
    CHECK(r.verdict == Verdict::kOk);
    CHECK(b.last.text() == "hi!");
    // On a new connection, and the caller was told nothing but the answer.
    CHECK(b.socket().opens == 2);
    CHECK(b.socket().requests_on == std::vector<int>{2, 1});
    const HttpConnections c = b.counts();
    CHECK(c.calls == 2u);
    CHECK(c.opened == 2u);
    CHECK(c.over_kept == 1u);
    CHECK(c.made_again == 1u);
    // The second try is inside the call's own deadline: the bound on a call has not moved.
    CHECK(b.clock.nowMs() - before <= core::net::kDefaultTotalMs);
    // One line in the record, with the first try's end in the transport's words.
    const std::string said = b.record();
    INFO(said);
    CHECK(has(said, "made again: on the kept connection no byte of an answer came in"));
    CHECK(has(said, "it went over a connection opened for it"));
    CHECK(b.http.call_record.wasMadeAgain());
    // And the connection the second try opened is kept like any other.
    CHECK(b.get().verdict == Verdict::kOk);
    CHECK(b.socket().opens == 2);
  }

  // **Not a third time.** The second try is on a new connection and its failure is the call's:
  // a server that goes silent after the first call costs two tries and no more.
  KeptBench b;
  CHECK(b.get().verdict == Verdict::kOk);
  b.socket().stall = true;
  const std::uint64_t before = b.clock.nowMs();
  const Result r = b.get();
  CHECK(r.verdict != Verdict::kOk);
  CHECK(r.outcome == HttpOutcome::kTimeout);
  CHECK(b.socket().opens == 2);
  CHECK(b.counts().made_again == 1u);
  CHECK(b.clock.nowMs() - before <= core::net::kDefaultTotalMs);
  CHECK_FALSE(b.socket().isOpen());
  CHECK_FALSE(b.http.http.keeping());
  CHECK(has(b.record(), "made again"));
}

TEST_CASE("a call that fails after a byte of its answer is not made again") {
  KeptBench b;
  b.server().serve("/big", patternBytes(4000, 2));
  CHECK(b.get().verdict == Verdict::kOk);
  // The second request's answer is cut after 10 bytes of its body, on the kept connection.
  b.socket().drop_at_request = 1;
  b.socket().drop_after_body_bytes = 10;
  const Result r = b.get("https://server.example/big");
  CHECK(r.verdict != Verdict::kOk);
  CHECK(r.outcome == HttpOutcome::kClosed);
  CHECK(b.last.bytes.size() == 10u);
  CHECK(b.socket().opens == 1);
  CHECK(b.counts().made_again == 0u);
  CHECK(b.counts().over_kept == 1u);
  CHECK(b.requestsTo("/big") == 1);
  CHECK_FALSE(has(b.record(), "made again"));
  // The connection is closed by the failure, and the next call opens its own.
  CHECK_FALSE(b.socket().isOpen());
  CHECK_FALSE(b.http.http.keeping());
  CHECK(b.get().verdict == Verdict::kOk);
  CHECK(b.socket().opens == 2);
}

TEST_CASE("a call on a new connection is never made again") {
  {
    // Nothing ever arrives.
    KeptBench b;
    b.socket().stall = true;
    const Result r = b.get();
    CHECK(r.outcome == HttpOutcome::kTimeout);
    CHECK(b.socket().opens == 1);
    CHECK(b.counts().made_again == 0u);
  }
  {
    // The connection drops before a byte of the answer.
    KeptBench b;
    b.socket().drop_after_response_bytes = 0;
    const Result r = b.get();
    CHECK(r.verdict != Verdict::kOk);
    CHECK(b.socket().opens == 1);
    CHECK(b.counts().made_again == 0u);
    CHECK(b.server().requests.size() == 1);
  }
  {
    // The call *after* a failed one is on a new connection as well, and is not repeated either.
    KeptBench b;
    CHECK(b.get().verdict == Verdict::kOk);
    b.server().statuses["/hello"] = sim::StatusRule{500, "", "no"};
    CHECK(b.get().status == 500);
    b.socket().stall = true;
    CHECK(b.get().outcome == HttpOutcome::kTimeout);
    CHECK(b.socket().opens == 2);
    CHECK(b.counts().made_again == 0u);
  }
}

TEST_CASE("a download of seven ranges opens one connection") {
  KeptBench b;
  const std::vector<std::uint8_t> file = patternBytes(6 * kRangeBytes + 777, 11);
  b.server().serve("/f.bin", file, "\"f\"");
  MemoryDownloadSink sink;
  const DownloadResult r = b.download.fetch("https://server.example/f.bin",
                                            static_cast<std::uint32_t>(file.size()), Budget{}, sink);
  CHECK(r.verdict == DownloadVerdict::kComplete);
  CHECK(sink.bytes == file);
  CHECK(r.ranges == 7);
  CHECK(r.retries == 0);
  CHECK(b.socket().opens == 1);
  CHECK(b.socket().requests_on == std::vector<int>{7});
  CHECK(b.counts().over_kept == 6u);

  // The same file from a server that closes after every answer: seven connections, as before.
  NetBench closes;
  closes.server().serve("/f.bin", file, "\"f\"");
  MemoryDownloadSink second;
  const DownloadResult old = closes.download.fetch("https://server.example/f.bin",
                                                   static_cast<std::uint32_t>(file.size()), Budget{}, second);
  CHECK(old.verdict == DownloadVerdict::kComplete);
  CHECK(closes.socket().opens == 7);
  // What six handshakes cost on the modelled link.
  MESSAGE("seven ranges: " << b.clock.nowMs() << " ms over one connection, " << closes.clock.nowMs()
                           << " ms over seven");
  CHECK(b.clock.nowMs() + 6 * 700 < closes.clock.nowMs());
}

TEST_CASE("a download of seven ranges whose connection is lost in the middle goes on over a new one") {
  const std::vector<std::uint8_t> file = patternBytes(6 * kRangeBytes + 777, 12);
  const std::uint32_t size = static_cast<std::uint32_t>(file.size());

  SUBCASE("lost between two ranges, and the modem says nothing: the range is made again by the transport") {
    for (Gone gone : {Gone::kSaysNothing, Gone::kRefusesTheSend, Gone::kClosesOnTheSend}) {
      CAPTURE(nameOf(gone));
      KeptBench b;
      b.server().serve("/f.bin", file, "\"f\"");
      b.socket().gone = gone;
      b.socket().kept_gone_at_request = 3;
      MemoryDownloadSink sink;
      const DownloadResult r = b.download.fetch("https://server.example/f.bin", size, Budget{}, sink);
      CHECK(r.verdict == DownloadVerdict::kComplete);
      CHECK(sink.bytes == file);
      CHECK(r.ranges == 7);
      CHECK(r.retries == 0);  // not the download's retry: the range never failed
      CHECK(sink.restarts == 0);
      CHECK(b.socket().opens == 2);
      CHECK(b.socket().requests_on == std::vector<int>{4, 4});
      CHECK(b.counts().made_again == 1u);
      // No byte was served twice.
      CHECK(b.server().requests.size() == 7);
    }
  }
  SUBCASE("lost in the middle of a range: the download's own retry, from the byte it had reached") {
    KeptBench b;
    b.server().serve("/f.bin", file, "\"f\"");
    b.socket().drop_at_request = 3;
    b.socket().drop_after_body_bytes = 1000;
    MemoryDownloadSink sink;
    const DownloadResult r = b.download.fetch("https://server.example/f.bin", size, Budget{}, sink);
    CHECK(r.verdict == DownloadVerdict::kComplete);
    CHECK(sink.bytes == file);
    CHECK(r.retries == 1);
    CHECK(sink.restarts == 0);
    CHECK(b.socket().opens == 2);
    CHECK(b.counts().made_again == 0u);
  }
  SUBCASE("the server closes after every third answer: three connections and nothing retried") {
    KeptBench b;
    b.server().requests_a_connection = 3;
    b.server().serve("/f.bin", file, "\"f\"");
    MemoryDownloadSink sink;
    const DownloadResult r = b.download.fetch("https://server.example/f.bin", size, Budget{}, sink);
    CHECK(r.verdict == DownloadVerdict::kComplete);
    CHECK(sink.bytes == file);
    CHECK(r.retries == 0);
    CHECK(b.socket().opens == 3);
    CHECK(b.socket().requests_on == std::vector<int>{3, 3, 1});
    CHECK(b.counts().made_again == 0u);
    CHECK(b.counts().found_closed == 0u);
  }
  SUBCASE("the server closes the idle connection and the modem says so: a new one, and nothing made again") {
    // Not reachable inside one fetch - a download does not idle - so: one range's worth, a
    // pause longer than the server's patience, and the rest.
    KeptBench b;
    b.server().serve("/f.bin", file, "\"f\"");
    b.socket().server_idle_close_ms = 3000;
    CHECK(b.get().verdict == Verdict::kOk);
    b.clock.advance(4000);
    MemoryDownloadSink sink;
    const DownloadResult r = b.download.fetch("https://server.example/f.bin", size, Budget{}, sink);
    CHECK(r.verdict == DownloadVerdict::kComplete);
    CHECK(sink.bytes == file);
    CHECK(b.socket().opens == 2);
    CHECK(b.counts().found_closed == 1u);
    CHECK(b.counts().made_again == 0u);
  }
}

// -- task p25-01's counts, with several answers on a connection --------------------------------

namespace {

// The modelled modem (sim/fake_tls_socket.h, `modem_reads`): every read is the board's own loop
// asking for what was announced.
struct KeptReadsBench : KeptBench {
  KeptReadsBench() { socket().modem_reads = true; }

  // Every read so far asked for no more than the modem held, got what it asked, and was not made
  // before a ring.
  void everyReadWasForWhatWasAnnounced() {
    for (const sim::FakeTlsSocket::Read& read : socket().reads) {
      CAPTURE(read.connection);
      CAPTURE(read.at_ms);
      CHECK(read.asked <= read.held);
      CHECK(read.got == read.asked);
      CHECK_FALSE(read.before_a_ring);
      CHECK_FALSE(read.unanswered);
    }
  }
  std::size_t readOn(std::uint32_t connection) {
    std::size_t total = 0;
    for (const sim::FakeTlsSocket::Read& read : socket().reads) {
      if (read.connection == connection) total += read.got;
    }
    return total;
  }
};

// An answer whose framing ends it after "hi", with `junk` bytes behind it that answer nothing.
std::string hiAnd(std::size_t junk) {
  return "HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nhi" + std::string(junk, 'x');
}
const std::size_t kHiBytes = hiAnd(0).size();

}  // namespace

TEST_CASE("several answers on one connection: every read asks for what was announced for its own answer, and the count is nothing between two calls") {
  KeptReadsBench b;
  b.server().serve("/long", patternBytes(4000, 6));
  b.socket().unanswered_beyond_announced = true;  // the modem of 30 December 2026
  b.socket().tail_bytes = 5;                      // and the unit's failing shape
  for (int i = 0; i < 4; ++i) {
    CAPTURE(i);
    const bool long_one = i % 2 == 1;
    const Result r = b.get(long_one ? "https://server.example/long" : kHello);
    CHECK(r.verdict == Verdict::kOk);
    CHECK(b.last.bytes.size() == (long_one ? 4000u : 3u));
    // Between two calls nothing is announced and unread: the next call's first read can only be
    // for bytes its own answer's ring announced.
    CHECK(b.socket().unread() == 0u);
    CHECK(b.socket().rotation().announced() == 0u);
    CHECK_FALSE(has(b.record(), "belong to no call"));
  }
  CHECK(b.socket().opens == 1);
  CHECK(b.counts().over_kept == 3u);
  CHECK(b.socket().library == nullptr);
  b.everyReadWasForWhatWasAnnounced();
  for (const sim::FakeTlsSocket::Read& read : b.socket().reads) CHECK(read.connection == 1u);
}

TEST_CASE("bytes behind the last byte of an answer, in the same read, are shown in the record and are no call's answer") {
  KeptReadsBench b;
  CHECK(b.get().verdict == Verdict::kOk);  // a kept connection
  b.server().raw_response = hiAnd(7);
  b.socket().arrivals = {{240, kHiBytes + 7}};  // one piece, one ring, one read
  const Result r = b.get();
  CHECK(r.verdict == Verdict::kOk);
  CHECK(b.last.text() == "hi");
  const std::string said = b.record();
  INFO(said);
  CHECK(has(said, "7 bytes that belong to no call came behind the last byte of the answer, in the same read"));
  // Not kept: the next call opens its own connection and reads its own answer.
  CHECK_FALSE(b.http.http.keeping());
  CHECK_FALSE(b.socket().isOpen());
  b.server().raw_response.clear();
  b.socket().arrivals.clear();
  CHECK(b.get().verdict == Verdict::kOk);
  CHECK(b.last.text() == "hi!");
  CHECK(b.socket().opens == 2);
  CHECK(b.counts().made_again == 0u);
  CHECK_FALSE(has(b.record(), "belong to no call"));
  b.everyReadWasForWhatWasAnnounced();
}

TEST_CASE("bytes announced and not read when an answer ends are shown in the record, and are not asked for in the next call's name") {
  KeptReadsBench b;
  b.server().raw_response = hiAnd(300);
  // The answer and what is behind it as two pieces 30 ms apart: the read for the first is for
  // exactly the answer, and the second is announced while that read is out.
  b.socket().arrivals = {{240, kHiBytes}, {5, 300}};
  b.socket().ask_ms = 40;
  const Result r = b.get();
  CHECK(r.verdict == Verdict::kOk);
  CHECK(b.last.text() == "hi");
  const std::string said = b.record();
  INFO(said);
  CHECK(has(said, "300 bytes that belong to no call were announced and not read when the answer ended"));
  CHECK_FALSE(b.http.http.keeping());
  CHECK_FALSE(b.socket().isOpen());
  const std::size_t reads_before = b.socket().reads.size();
  CHECK(b.readOn(1) == kHiBytes);

  b.server().raw_response.clear();
  b.socket().arrivals.clear();
  b.socket().ask_ms = 10;
  CHECK(b.get().verdict == Verdict::kOk);
  CHECK(b.last.text() == "hi!");
  CHECK(b.socket().opens == 2);
  // Nothing more was read from the first connection, and the second call's reads are its own.
  CHECK(b.readOn(1) == kHiBytes);
  REQUIRE(b.socket().reads.size() > reads_before);
  for (std::size_t i = reads_before; i < b.socket().reads.size(); ++i) {
    CHECK(b.socket().reads[i].connection == 2u);
  }
  b.everyReadWasForWhatWasAnnounced();
}

TEST_CASE("bytes announced on a kept connection after its answer ended: the connection is not used, the next call's record says why, and its reads are its own") {
  KeptReadsBench b;
  b.server().raw_response = hiAnd(120);
  // The 120 bytes arrive half a second behind the answer: nothing is wrong when the call ends,
  // and the connection is kept.
  b.socket().arrivals = {{240, kHiBytes}, {500, 120}};
  CHECK(b.get().verdict == Verdict::kOk);
  CHECK(b.last.text() == "hi");
  CHECK(b.http.http.keeping());
  CHECK_FALSE(has(b.record(), "belong to no call"));
  b.clock.advance(1000);

  b.server().raw_response.clear();
  b.socket().arrivals.clear();
  const Result r = b.get();
  CHECK(r.verdict == Verdict::kOk);
  CHECK(b.last.text() == "hi!");
  CHECK(b.socket().opens == 2);
  CHECK(b.socket().hang_ups == 1);
  const HttpConnections c = b.counts();
  CHECK(c.over_kept == 0u);
  CHECK(c.made_again == 0u);
  CHECK(c.found_closed == 0u);
  const std::string said = b.record();
  INFO(said);
  CHECK(has(said, "120 bytes that belong to no call were announced on the kept connection before this call, so it was not used"));
  CHECK(has(said, "it went over a connection opened for it"));
  // The 120 bytes were never read by anybody.
  CHECK(b.readOn(1) == kHiBytes);
  b.everyReadWasForWhatWasAnnounced();
}

TEST_CASE("a record written before this task reads as it did: no word about a connection, and the new moments are two of its own") {
  // The kept bit and the two new kinds are additions to the 79 bytes: a record with neither says
  // nothing new, and a record of this task's says its lines once each.
  core::net::CallRecord record;
  record.begin();
  record.onSocket(2);
  record.wentOut(1000, 200);
  record.ended(HttpOutcome::kOk);
  fakes::CaptureOut plain;
  record.describe(plain, "config");
  CHECK(has(plain.text, "it went over a connection opened for it"));
  CHECK_FALSE(has(plain.text, "made again"));
  CHECK_FALSE(has(plain.text, "belong to no call"));

  record.begin();
  record.madeAgain(15020, HttpOutcome::kTimeout);
  record.onSocket(1);
  record.leftOver(core::net::LeftOver::kPastTheEnd, 9);
  record.wentOut(2000, 200);
  record.ended(HttpOutcome::kOk);
  CHECK(record.wasMadeAgain());
  CHECK_FALSE(record.wentOverKept());
  fakes::CaptureOut out;
  record.describe(out, "config");
  INFO(out.text);
  CHECK(has(out.text, "made again: on the kept connection no byte of an answer came in 15020 ms ("));
  CHECK(has(out.text, "9 bytes that belong to no call came behind the last byte of the answer, in the same read"));
  // Every line ends inside the console's 200 bytes.
  std::size_t from = 0;
  while (from < out.text.size()) {
    std::size_t end = out.text.find('\n', from);
    if (end == std::string::npos) end = out.text.size();
    CHECK(end - from < 200u);
    from = end + 1;
  }

  // A record copied - the one kept beside a failed call's entry - carries all of it.
  record.overKept(1);
  core::net::CallRecord back;
  back.copyFrom(record);
  CHECK(back.wentOverKept());
  CHECK(back.wasMadeAgain());
  CHECK(back.socketId() == 1);
}
