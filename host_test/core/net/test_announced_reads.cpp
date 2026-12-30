// A read asks for what the modem announced (task p25-01, core/net/announced_reads.h).
//
// Until this task the board asked `AT+SQNSRECV=<id>,1500` whatever the modem held and asked every
// 50 ms before anything had arrived, and the unit in service lost the answer to its `observations`
// post at nearly every wake: 815 bytes and 5 more reaching the modem 20 ms apart, one read for
// 1500 out in that window, nothing for thirty seconds. The loop that decides what is asked and
// when is in core/ now, and these tests run it - the board's own code - over a modem that is
// modelled: the response reaches it in pieces at their own times, each piece is announced by a
// ring the library hands over a moment later, the close follows, and each read is answered out of
// what the modem held when the read arrived (host_test/sim/fake_tls_socket.h, `modem_reads`).
//
// The failure cases first: a ring the library never hands over, with the close and without it; a
// connection that announces nothing and never closes; a read that comes back short; and a receive
// the library gives up on, whose record now says what it had asked.
#include <doctest.h>

#include <string>
#include <vector>

#include "core/net/announced_reads.h"
#include "core/net/call_record.h"
#include "core/net/socket_rotation.h"
#include "fakes/capture.h"
#include "fakes/sim_key_value.h"
#include "net_bench.h"

using bench::MemoryDownloadSink;
using bench::MemorySink;
using bench::NetBench;
using bench::patternBytes;
using core::net::CallMoment;
using core::net::CallRecord;
using core::net::CallStep;
using core::net::Options;
using core::net::Result;
using interfaces::HttpOutcome;

namespace {

bool has(const std::string& text, const char* what) { return text.find(what) != std::string::npos; }

const char kUrl[] = "https://server.example/answer";

// A NetBench whose socket runs the board's loop over the modelled modem.
struct ReadsBench : NetBench {
  ReadsBench() { socket().modem_reads = true; }

  // Serve, under kUrl's path, a body that makes the whole response - head and all - exactly
  // `total` bytes long. The head's length is the scripted server's business, so it is measured:
  // one request for a body of the same number of digits, and what the socket delivered.
  std::vector<std::uint8_t> serveAnAnswerOf(std::size_t total) {
    const std::size_t guess = total > 400 ? total - 200 : total / 2;
    server().serve("/answer", patternBytes(guess, 3));
    MemorySink probe;
    const std::uint64_t before = socket().bytes_out;
    const Result r = client.get(kUrl, Options{}, probe);
    REQUIRE(r.status == 200);
    const std::size_t head = static_cast<std::size_t>(socket().bytes_out - before) - guess;
    REQUIRE(total > head);
    const std::vector<std::uint8_t> body = patternBytes(total - head, 5);
    REQUIRE(std::to_string(body.size()).size() == std::to_string(guess).size());
    server().serve("/answer", body);
    socket().reads.clear();
    return body;
  }

  // The sizes the reads of the last request asked for, in order.
  std::vector<std::size_t> asked() {
    std::vector<std::size_t> out;
    for (const sim::FakeTlsSocket::Read& r : socket().reads) out.push_back(r.asked);
    return out;
  }
};

std::string wordsOf(const CallRecord& record) {
  fakes::CaptureOut out;
  record.describe(out, "observations");
  return out.text;
}

}  // namespace

// -- the arithmetic and the count ----------------------------------------------------------------

TEST_CASE("a read is for what was announced, capped at the caller's room and at 1500, and for nothing when nothing was") {
  CHECK(core::net::readFor(0, 1500) == 0);
  CHECK(core::net::readFor(815, 1500) == 815);
  CHECK(core::net::readFor(5, 1500) == 5);
  CHECK(core::net::readFor(1873, 1500) == 1500);
  CHECK(core::net::readFor(1873, 4096) == 1500);
  CHECK(core::net::readFor(815, 100) == 100);
  CHECK(core::net::readFor(70000, 64) == 64);
}

TEST_CASE("the count of bytes announced: per connection, up by a ring, down by a read, never below nothing") {
  fakes::FakeClock clock;
  core::net::SocketRotation rotation(clock);
  rotation.useIds(1, 6);
  CHECK(rotation.announced() == 0);  // before the first connection
  rotation.wasRead(10);              // harmless there
  REQUIRE(rotation.begin(1, 1000) == 1);
  rotation.onRing(1, 815);
  rotation.onRing(1, 5);
  CHECK(rotation.announced() == 820);
  // A ring for the id this connection is not on changes nothing here.
  rotation.onRing(6, 400);
  CHECK(rotation.announced() == 820);
  rotation.wasRead(815);
  CHECK(rotation.announced() == 5);
  // A read can bring bytes whose ring was dropped: the count stops at nothing.
  rotation.wasRead(1500);
  CHECK(rotation.announced() == 0);
  rotation.onRing(1, 7);
  rotation.end();
  // The other id's connection has its own count, with the ring it was handed before it began
  // forgotten: that ring was the connection before's.
  REQUIRE(rotation.begin(6, 1000) == 6);
  CHECK(rotation.announced() == 0);
  rotation.end();
  // And a new connection on the first id starts at nothing, whatever the last one left unread.
  REQUIRE(rotation.begin(1, 1000) == 1);
  CHECK(rotation.announced() == 0);
}

// -- the unit's shape ----------------------------------------------------------------------------

TEST_CASE("815 and 5 bytes announced 20 ms apart, then the close: the reads asked are for 815 and for 5, and none is asked before the first ring") {
  ReadsBench b;
  const std::vector<std::uint8_t> body = b.serveAnAnswerOf(820);
  // The unit's record of 30 December 2026: rings for 815 and 5 handed over at +259 and +279 ms.
  b.socket().arrivals = {{244, 815}, {20, 5}};
  b.socket().handed_over_ms = 15;
  // And the modem of the reading: any read for more than it held is never answered.
  b.socket().unanswered_beyond_announced = true;

  MemorySink sink;
  const Result r = b.client.get(kUrl, Options{}, sink);
  CHECK(r.status == 200);
  CHECK(r.outcome == HttpOutcome::kOk);
  CHECK(sink.bytes == body);

  const std::vector<sim::FakeTlsSocket::Read>& reads = b.socket().reads;
  REQUIRE(reads.size() == 2);
  CHECK(reads[0].asked == 815);
  CHECK(reads[0].got == 815);
  // Its ring was handed over at +259 ms, and the wait for it steps by kReadWaitStepMs: the read
  // goes out at the step after the ring, and not before it.
  CHECK(reads[0].at_ms == 260);
  CHECK(reads[1].asked == 5);
  CHECK(reads[1].got == 5);
  CHECK(reads[1].at_ms == 280);
  for (const sim::FakeTlsSocket::Read& read : reads) {
    CHECK_FALSE(read.before_a_ring);
    CHECK_FALSE(read.unanswered);
    CHECK(read.asked <= read.held);  // never for more than the modem held
  }

  // The record of the call, which is what a report from a mast shows: two rings, two reads of the
  // rings' own sizes, and not one *nothing buffered yet*.
  const CallRecord& record = b.http.call_record;
  CHECK(record.notYets() == 0);
  const std::string words = wordsOf(record);
  INFO(words);
  CHECK(has(words, "0 receives answered \"nothing buffered yet\""));
  CHECK(has(words, "+259 ms: a ring: the modem announced 815 bytes"));
  CHECK(has(words, "+270 ms (asked at +260 ms): a receive returned 815 bytes"));
  CHECK(has(words, "+279 ms: a ring: the modem announced 5 bytes"));
  CHECK(has(words, "+290 ms (asked at +280 ms): a receive returned 5 bytes"));
  CHECK_FALSE(has(words, "a receive failed"));
}

TEST_CASE("the same answer under v0.1.18's rule: a read for 1500 is out when the bytes arrive, and nothing answers it") {
  // The fault, kept showing: what this task changes is the only difference from the case above.
  ReadsBench b;
  (void)b.serveAnAnswerOf(820);
  b.socket().arrivals = {{244, 815}, {20, 5}};
  b.socket().unanswered_beyond_announced = true;
  b.socket().as_v0_1_18 = true;

  MemorySink sink;
  const Result r = b.client.get(kUrl, Options{}, sink);
  CHECK(r.status == 0);
  CHECK(r.outcome == HttpOutcome::kClosed);  // *the connection closed before the body was complete*
  CHECK(sink.bytes.empty());
  CHECK(r.elapsed_ms >= 30000);

  // The unit's own record, to the read: four asks answered *nothing buffered yet* and a fifth,
  // for 1500, sent a few milliseconds before the first byte.
  const std::vector<sim::FakeTlsSocket::Read>& reads = b.socket().reads;
  REQUIRE(reads.size() == 5);
  CHECK(reads[4].asked == 1500);
  CHECK(reads[4].held == 0);
  CHECK(reads[4].at_ms == 240);
  CHECK(reads[4].unanswered);
  CHECK(b.http.call_record.notYets() == 4);
}

TEST_CASE("an answer of 1500, 368 and 5 bytes is read whole") {
  // The claim recorded beside the failures on 18 November 2026 was 1873 bytes with a first ring
  // for 1500; this is that answer with the unit's tail of 5 behind it.
  ReadsBench b;
  const std::vector<std::uint8_t> body = b.serveAnAnswerOf(1873);
  b.socket().arrivals = {{240, 1500}, {20, 368}, {20, 5}};
  b.socket().unanswered_beyond_announced = true;

  MemorySink sink;
  const Result r = b.client.get(kUrl, Options{}, sink);
  CHECK(r.status == 200);
  CHECK(r.outcome == HttpOutcome::kOk);
  CHECK(sink.bytes == body);
  CHECK(b.asked() == std::vector<std::size_t>{1500, 368, 5});
  for (const sim::FakeTlsSocket::Read& read : b.socket().reads) {
    CHECK_FALSE(read.before_a_ring);
    CHECK(read.asked <= read.held);
  }
  CHECK(b.http.call_record.notYets() == 0);
}

TEST_CASE("two rings handed over before the read is made are read as one: for their sum") {
  // A caller that was busy - or a library that was late - finds both rings counted. The read is
  // for what is announced and unread, which is the sum, and the modem holds all of it.
  ReadsBench b;
  const std::vector<std::uint8_t> body = b.serveAnAnswerOf(820);
  b.socket().arrivals = {{240, 815}, {2, 5}};
  b.socket().handed_over_ms = 0;
  b.socket().ask_ms = 30;  // the first read is still out when the second ring comes
  b.socket().unanswered_beyond_announced = true;
  // Before the request: the 815 are read alone, and then the 5 that rang meanwhile.
  MemorySink sink;
  const Result r = b.client.get(kUrl, Options{}, sink);
  CHECK(r.status == 200);
  CHECK(sink.bytes == body);
  CHECK(b.asked() == std::vector<std::size_t>{815, 5});

  // And both rings in before anybody asks: the transport's buffer is the only bound.
  ReadsBench c;
  const std::vector<std::uint8_t> again = c.serveAnAnswerOf(820);
  fakes::FakeClock& clock = c.clock;
  sim::FakeTlsSocket& socket = c.socket();
  socket.arrivals = {{10, 815}, {10, 5}};
  socket.handed_over_ms = 0;
  socket.unanswered_beyond_announced = true;
  REQUIRE(socket.open("server.example", 443, 0, clock.nowMs() + 5000) == interfaces::TlsOpen::kOpen);
  const std::string request = "GET /answer HTTP/1.1\r\nHost: server.example\r\n\r\n";
  REQUIRE(socket.send(reinterpret_cast<const std::uint8_t*>(request.data()), request.size(),
                      clock.nowMs() + 5000));
  clock.advance(100);  // the caller away while both pieces arrive and ring
  std::uint8_t buffer[1500];
  std::size_t got = 0;
  CHECK(socket.receive(buffer, sizeof buffer, &got, clock.nowMs() + 5000) == interfaces::TlsRecv::kData);
  CHECK(got == 820);
  REQUIRE(socket.reads.size() == 1);
  CHECK(socket.reads[0].asked == 820);
  socket.close();
  (void)again;
}

// -- a ring the library drops --------------------------------------------------------------------

TEST_CASE("a ring that is never handed over, with the close: the answer is still read whole") {
  for (int dropped = 0; dropped < 2; ++dropped) {
    CAPTURE(dropped);
    ReadsBench b;
    const std::vector<std::uint8_t> body = b.serveAnAnswerOf(820);
    b.socket().arrivals = {{244, 815}, {20, 5}};
    b.socket().ring_never_handed = dropped;  // the first ring, then the second

    MemorySink sink;
    const Result r = b.client.get(kUrl, Options{}, sink);
    CHECK(r.status == 200);
    CHECK(r.outcome == HttpOutcome::kOk);
    CHECK(sink.bytes == body);
    const std::vector<sim::FakeTlsSocket::Read>& reads = b.socket().reads;
    REQUIRE_FALSE(reads.empty());
    // The read made for the dropped ring is the one with nothing announced: it asks for the
    // caller's room, after the close - when nothing more can arrive under it - **at once**, and
    // not a second later.
    CHECK(reads.back().asked == 1500);
    // The close was handed over at +299 ms (244 + 20 + 20 + 15); the step after it.
    CHECK(reads.back().at_ms == 300);
    std::size_t total = 0;
    for (const sim::FakeTlsSocket::Read& read : reads) total += read.got;
    CHECK(total == 820);
  }
}

TEST_CASE("a ring that is never handed over and a close that never is: the answer is read a second later, by the one ask a second") {
  ReadsBench b;
  const std::vector<std::uint8_t> body = b.serveAnAnswerOf(820);
  b.socket().arrivals = {{244, 815}, {20, 5}};
  b.socket().ring_never_handed = 1;    // the ring for the last 5 bytes
  b.socket().close_event_lost = true;  // and the close with it: the library's queue was full

  MemorySink sink;
  const Result r = b.client.get(kUrl, Options{}, sink);
  CHECK(r.status == 200);
  CHECK(r.outcome == HttpOutcome::kOk);
  CHECK(sink.bytes == body);
  const std::vector<sim::FakeTlsSocket::Read>& reads = b.socket().reads;
  REQUIRE(reads.size() == 2);
  CHECK(reads[0].asked == 815);
  CHECK(reads[0].at_ms == 260);
  // A second of silence after the read before it came back (260 + 10), and then the ask.
  CHECK(reads[1].asked == 1500);
  CHECK(reads[1].got == 5);
  CHECK(reads[1].at_ms == 260 + 10 + core::net::kUnannouncedAskMs);
}

TEST_CASE("a body that runs to the close ends on one ask after it, answered that the modem holds nothing") {
  ReadsBench b;
  const std::vector<std::uint8_t> body = patternBytes(700, 9);
  b.server().serve("/answer", body);
  b.server().files["/answer"].no_length = true;
  MemorySink sink;
  const Result r = b.client.get(kUrl, Options{}, sink);
  CHECK(r.status == 200);
  CHECK(r.outcome == HttpOutcome::kOk);
  CHECK(sink.bytes == body);
  const std::vector<sim::FakeTlsSocket::Read>& reads = b.socket().reads;
  REQUIRE(reads.size() == 2);
  CHECK(reads[0].got == reads[0].asked);
  // Asked at once after the close, with nothing announced; the modem says it holds nothing, and
  // that is the end. One *nothing buffered yet* in the record, where a call collected several.
  CHECK(reads[1].asked == 1500);
  CHECK(reads[1].got == 0);
  CHECK(b.http.call_record.notYets() == 1);
}

// -- nothing at all ------------------------------------------------------------------------------

TEST_CASE("nothing announced and no close: at most one ask a second, and the call ends at its own deadline") {
  ReadsBench b;
  (void)b.serveAnAnswerOf(820);
  b.socket().stall = true;  // the request is taken and nothing ever comes back

  MemorySink sink;
  const Result r = b.client.get(kUrl, Options{}, sink);
  CHECK(r.status == 0);
  CHECK(r.outcome == HttpOutcome::kTimeout);
  // The piece's own deadline, and not the library's thirty seconds nor the call's sixty.
  CHECK(r.elapsed_ms >= core::net::kDefaultPieceMs);
  CHECK(r.elapsed_ms < core::net::kDefaultPieceMs + 2000);

  const std::vector<sim::FakeTlsSocket::Read>& reads = b.socket().reads;
  // One a second: fourteen in a piece's fifteen seconds, where v0.1.18 made about 250.
  CHECK(reads.size() >= 13);
  CHECK(reads.size() <= 15);
  REQUIRE_FALSE(reads.empty());
  CHECK(reads[0].at_ms >= core::net::kUnannouncedAskMs);  // none in the first second
  for (std::size_t i = 1; i < reads.size(); ++i) {
    CAPTURE(i);
    CHECK(reads[i].at_ms - reads[i - 1].at_ms >= core::net::kUnannouncedAskMs);
  }
  for (const sim::FakeTlsSocket::Read& read : reads) CHECK(read.got == 0);
  CHECK(b.http.call_record.notYets() == reads.size());
}

// -- a read that comes back short ----------------------------------------------------------------

TEST_CASE("a read that returns fewer bytes than it asked for moves the count by what came, and the rest is asked for next") {
  ReadsBench b;
  const std::vector<std::uint8_t> body = b.serveAnAnswerOf(820);
  b.socket().arrivals = {{244, 815}, {20, 5}};
  b.socket().piece_bytes = 300;  // the modem hands over at most 300 a read, whatever is asked

  MemorySink sink;
  const Result r = b.client.get(kUrl, Options{}, sink);
  CHECK(r.status == 200);
  CHECK(sink.bytes == body);
  // 815 announced: 815 asked and 300 came, so 515 asked and 300 came - and by then the 5 have
  // rung, so the third read is for the 215 left and those 5. Never a read for more than is
  // announced and unread, and the count is what the modem holds at every one of them.
  CHECK(b.asked() == std::vector<std::size_t>{815, 515, 220});
  std::size_t total = 0;
  for (const sim::FakeTlsSocket::Read& read : b.socket().reads) {
    CHECK(read.asked <= read.held);
    total += read.got;
  }
  CHECK(total == 820);
  CHECK(b.http.call_record.notYets() == 0);
}

// -- a receive the library gives up on -----------------------------------------------------------

TEST_CASE("a failed receive's record prints the three new figures: what it asked, what was announced and unread, and what the library's response held") {
  // The one blind read this task leaves in the path of an answer: a server that takes more than a
  // second, so that the ask a second apart is out when the first byte arrives. With the modem of
  // the reading that read is never answered - and its record says so in three figures no record
  // before this task had.
  ReadsBench b;
  (void)b.serveAnAnswerOf(820);
  b.socket().arrivals = {{1005, 815}, {20, 5}};
  b.socket().unanswered_beyond_announced = true;
  b.socket().failed_held_type = core::net::kCallHeldReceive;  // a `+SQNSRECV: <id>,<n>` was parsed
  b.socket().failed_held_count = 820;                         // ... and it said 820

  MemorySink sink;
  const Result r = b.client.get(kUrl, Options{}, sink);
  CHECK(r.status == 0);
  CHECK(r.outcome == HttpOutcome::kClosed);

  const CallRecord& record = b.http.call_record;
  REQUIRE(record.steps() >= 2);
  std::size_t failed_at = record.steps();
  for (std::size_t i = 0; i < record.steps(); ++i) {
    if (record.step(i).what == CallMoment::kReceiveFailed) failed_at = i;
  }
  REQUIRE(failed_at + 1 < record.steps());
  // Straight after the failure it is about.
  const CallStep asked = record.step(failed_at + 1);
  CHECK(asked.what == CallMoment::kAsked);
  CHECK(asked.asked == 1500);
  CHECK(asked.value == 0);  // announced and unread when it was asked: nothing, it was the blind one
  CHECK(asked.held_type == core::net::kCallHeldReceive);
  CHECK(asked.held_a_count);
  CHECK(asked.held_count == 820);

  const std::string words = wordsOf(record);
  INFO(words);
  CHECK(has(words, "+31000 ms (asked at +1000 ms): a receive failed after 30000 ms: nothing answered, "
                   "the library gave up on the command\n"));
  CHECK(has(words, "      it asked for 1500 bytes, with 0 announced and not yet read; the library's "
                   "response held a receive's answer counting 820 bytes\n"));
  // Every line inside the console's 200 bytes, the newline included (task p9-04).
  std::size_t line_began = 0;
  for (std::size_t i = 0; i < words.size(); ++i) {
    if (words[i] != '\n') continue;
    CHECK(i - line_began < 200);
    line_began = i + 1;
  }

  // **Kept over a sleep, to the character**: it is one more moment of the same stored value.
  fakes::SimKeyValue store;
  CallRecord kept;
  kept.copyFrom(record);
  REQUIRE(kept.keep(3, &store));
  CallRecord back;
  REQUIRE(back.load(&store));
  CHECK(wordsOf(back) == words);
}

TEST_CASE("the words for what the library's response held: nothing, a +CME ERROR, another type, and the caps") {
  struct Case {
    std::uint8_t type;
    int count;
    std::size_t asked;
    std::uint32_t unread;
    const char* says;
  };
  const Case cases[] = {
      {core::net::kCallHeldNothing, -1, 815, 820,
       "      it asked for 815 bytes, with 820 announced and not yet read; the library's response held nothing\n"},
      {core::net::kCallHeldCmeError, -1, 5, 5,
       "      it asked for 5 bytes, with 5 announced and not yet read; the library's response held a +CME ERROR\n"},
      {7, -1, 1500, 3000,
       "      it asked for 1500 bytes, with 3000 announced and not yet read; the library's response held type 7\n"},
      {23, -1, 64, 70000,
       "      it asked for 64 bytes, with 65535 or more announced and not yet read; the library's response held type 15 or higher\n"},
      {core::net::kCallHeldReceive, 0, 815, 815,
       "      it asked for 815 bytes, with 815 announced and not yet read; the library's response held a receive's answer counting 0 bytes\n"},
      {core::net::kCallHeldReceive, 9000, 815, 815,
       "      it asked for 815 bytes, with 815 announced and not yet read; the library's response held a receive's answer counting 4095 or more bytes\n"},
  };
  for (const Case& c : cases) {
    CAPTURE(c.says);
    CallRecord record;
    record.begin();
    record.onSocket(6);
    record.wentOut(1000, 6222);
    record.rang(1259, 815);
    record.receiveFailed(31245, 30000, core::net::kCallStateNoAnswer, -1);
    record.receiveAsked(c.asked, c.unread, c.type, c.count);
    record.wasClosed(31300);
    record.ended(HttpOutcome::kClosed);
    const std::string words = wordsOf(record);
    INFO(words);
    CHECK(has(words, c.says));
    // The moments either side of it are untouched by its own layout.
    CHECK(has(words, "+259 ms: a ring: the modem announced 815 bytes\n"));
    CHECK(has(words, "+30300 ms: the other end closed\n"));
    CHECK(record.steps() == 4);
  }
}

TEST_CASE("a record with no room left for what the failed receive asked counts it with the rest") {
  CallRecord record;
  record.begin();
  record.wentOut(0, 100);
  for (std::size_t i = 0; i < core::net::kCallMoments - 1; ++i) record.gotData(10 + i, 100, 5);
  record.receiveFailed(30100, 30000, core::net::kCallStateNoAnswer, -1);  // the twelfth
  record.receiveAsked(1500, 0, 0, -1);                                    // no room
  record.ended(HttpOutcome::kSocketFailed);
  CHECK(record.steps() == core::net::kCallMoments);
  CHECK(record.dropped() == 1);
  CHECK(record.step(core::net::kCallMoments - 1).what == CallMoment::kReceiveFailed);
}

// -- a download ----------------------------------------------------------------------------------

TEST_CASE("a download through the modelled modem arrives whole and is not slower than under v0.1.18's rule") {
  // `core/update/fetch.cpp` reads through the same socket, so its ranges go through the same
  // loop. Three ranges of 64 KB and a fourth of 777 bytes, each reaching the modem in segments of
  // 1500 bytes 20 ms apart - about 600 kbit/s, twice what LTE-M gives - with the modem that
  // answers every read (a download's reads fill, as the claim's 1500 of 1873 did).
  const std::vector<std::uint8_t> big = patternBytes(3 * core::net::kRangeBytes + 777, 7);
  std::uint64_t took[2] = {0, 0};
  std::size_t reads[2] = {0, 0};
  std::size_t nothings[2] = {0, 0};
  for (int old_rule = 0; old_rule < 2; ++old_rule) {
    CAPTURE(old_rule);
    ReadsBench b;
    b.socket().as_v0_1_18 = old_rule == 1;
    b.server().serve("/big.bin", big, "\"b1\"");
    MemoryDownloadSink sink;
    const std::uint64_t began = b.clock.nowMs();
    const core::net::DownloadResult r =
        b.download.fetch("https://server.example/big.bin", static_cast<std::uint32_t>(big.size()),
                         core::net::Budget{}, sink);
    took[old_rule] = b.clock.nowMs() - began;
    CHECK(r.verdict == core::net::DownloadVerdict::kComplete);
    CHECK(sink.bytes == big);
    CHECK(r.ranges == 4);
    CHECK(r.retries == 0);
    reads[old_rule] = b.socket().reads.size();
    for (const sim::FakeTlsSocket::Read& read : b.socket().reads) {
      if (read.got == 0) ++nothings[old_rule];
      if (old_rule == 0) CHECK(read.asked <= read.held);
    }
  }
  MESSAGE("the download of " << big.size() << " bytes in four ranges: " << took[0]
          << " ms with reads sized by the rings (" << reads[0] << " reads, " << nothings[0]
          << " answered nothing held), " << took[1] << " ms under v0.1.18's rule (" << reads[1]
          << " reads, " << nothings[1] << " answered nothing held)");
  // **Not slower by more than the ring's own way to this firmware**: a range's first and last
  // bytes are read when their rings have been handed over, which is `handed_over_ms` after they
  // reached the modem, where a blind read could meet them on arrival. Once a range, 15 ms in two
  // seconds; and half the commands, none of them answered *nothing held*.
  CHECK(took[0] <= took[1] + 4 * 20);
  CHECK(nothings[0] == 0);
  CHECK(reads[0] < reads[1]);
}
