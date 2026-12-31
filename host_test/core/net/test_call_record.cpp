// What the modem said in one call, on its receiving side (task p15-02).
//
// The fault these tests are about: at nearly every wake of the unit in service the observations
// call fails, the request having gone out whole and been stored by meshmaster.dk, the call lasting
// the modem library's 30-second command timeout, and nothing this firmware writes down saying what
// the modem did in those thirty seconds. `core/net/call_record.h` is that record, and the shape
// here is that call as a board on this firmware meets it: asks a second apart answered *nothing
// buffered yet* while the server takes its time, the ring, the read it is answered with - which
// goes unanswered - and the close arriving while it hangs.
//
// The asks are the board's own receive loop (`core/net/announced_reads.h`) over the modelled modem
// of `sim/fake_tls_socket.h`, and every call here goes through the firmware's own HTTP/1.1 and
// client. Until task p26-04 the socket quoted these moments to the record instead, in a shape no
// board on this firmware could write.
#include <doctest.h>

#include <string>
#include <vector>

#include "core/net/call_record.h"
#include "fakes/capture.h"
#include "fakes/sim_key_value.h"
#include "net_bench.h"

using bench::MemorySink;
using bench::NetBench;
using core::net::CallMoment;
using core::net::CallRecord;
using core::net::CallStep;
using core::net::Options;
using core::net::Result;
using interfaces::HttpOutcome;

namespace {

bool has(const std::string& text, const char* what) { return text.find(what) != std::string::npos; }

// The record's lines, as `agent calls` and the report print them.
std::string wordsOf(const CallRecord& record, const char* what = "observations") {
  fakes::CaptureOut out;
  record.describe(out, what);
  return out.text;
}

// How many moments of this kind are in the record.
std::size_t countOf(const CallRecord& record, CallMoment what) {
  std::size_t n = 0;
  for (std::size_t i = 0; i < record.steps(); ++i) {
    if (record.step(i).what == what) ++n;
  }
  return n;
}

// The first moment of this kind, or a kNothing one.
CallStep firstOf(const CallRecord& record, CallMoment what) {
  for (std::size_t i = 0; i < record.steps(); ++i) {
    if (record.step(i).what == what) return record.step(i);
  }
  return CallStep();
}

// The 8 November observations POST, as near as a host can be to it: the body goes out, the modem
// has nothing for the asks a silent connection is given, a ring announces the 878 bytes the server
// really sent, the read for them is never answered and the close arrives while that one command
// hangs for the library's 30 seconds.
constexpr std::uint32_t kLibraryTimeoutMs = 30000;

Result theStall(NetBench& b, std::string* body_out) {
  bench::aReceiveIsNeverAnswered(b, "/agent/v1/observations", 4);
  const std::string sent = "{\"observations\":[{\"id\":\"advert-of-a-repeater\"}]}";
  MemorySink sink;
  Options options;
  options.authorization = "Bearer a-token-nobody-may-print";
  options.sensitive = true;
  const Result r = b.client.post("https://server.example/agent/v1/observations",
                                 reinterpret_cast<const std::uint8_t*>(sent.data()), sent.size(),
                                 "application/json", options, sink);
  if (body_out != nullptr) *body_out = sent;
  return r;
}

}  // namespace

TEST_CASE("the 30-second stall, written down: the not-yets, the failed receive, the ring, the close") {
  NetBench b;
  std::string sent;
  const Result r = theStall(b, &sent);

  // What the console said on 8 November and says here: *the connection closed before the body
  // was complete* (`tasks/phase-10/FOLLOWUPS.md`'s first item quotes that sentence). The close
  // is handed over while the receive hangs, so that is what the socket layer answers - one
  // command and no more (task p15-05). Until task p15-03 this read as kSocketFailed here,
  // because the bench's socket answered a failed receive without looking at the close; the
  // board looks, and this socket has looked since (`sim/fake_tls_socket.h`).
  CHECK(r.status == 0);
  CHECK(r.outcome == HttpOutcome::kClosed);

  const CallRecord& record = b.http.call_record;
  REQUIRE(record.held());

  // Once for the call: the socket it was on, the bytes that went out, and how it ended.
  CHECK(record.socketId() == b.socket().socket_ids.back());
  CHECK(record.socketId() != 0);
  CHECK(record.bytesSent() > sent.size());  // the head and the body
  CHECK(record.outcome() == HttpOutcome::kClosed);

  // The asks that said *nothing buffered yet*: counted, not listed.
  CHECK(record.notYets() == 4);
  CHECK(countOf(record, CallMoment::kData) == 0);

  // The ring, with the length the modem announced and when it came.
  const CallStep ring = firstOf(record, CallMoment::kRing);
  REQUIRE(ring.what == CallMoment::kRing);
  CHECK(ring.value == 878);
  CHECK(ring.at_ms == 4 * bench::kNotYetEveryMs + bench::kLostRingMs);

  // The receive that failed, with its duration and with *nothing answered* rather than a code.
  const CallStep failed = firstOf(record, CallMoment::kReceiveFailed);
  REQUIRE(failed.what == CallMoment::kReceiveFailed);
  CHECK_FALSE(failed.had_cme);
  CHECK(failed.state == core::net::kCallStateNoAnswer);
  CHECK(failed.value >= kLibraryTimeoutMs);
  CHECK(failed.at_ms >= kLibraryTimeoutMs);
  // It was asked after the ring, and never before it.
  CHECK(failed.at_ms - failed.took_ms >= ring.at_ms);

  // And straight behind it what it had asked for: the ring's own length, all of it announced, and
  // a response that held the whole answer - the record of 31 December 2026 but for its length.
  REQUIRE(record.steps() > 0);
  const CallStep asked = record.step(record.steps() - 1);
  REQUIRE(asked.what == CallMoment::kAsked);
  CHECK(asked.asked == 878);
  CHECK(asked.value == 878);
  CHECK(asked.held_type == core::net::kCallHeldReceive);
  CHECK(asked.held_count == 878);

  // The close, with its time: it arrived *while* the receive was hanging, which is the whole
  // reason the record exists - nothing of this firmware could say so before.
  const CallStep closed = firstOf(record, CallMoment::kClose);
  REQUIRE(closed.what == CallMoment::kClose);
  CHECK(closed.at_ms == ring.at_ms + 800);
  CHECK(closed.at_ms < kLibraryTimeoutMs);
  const bool close_before_the_failure = closed.at_ms < failed.at_ms;
  CHECK(close_before_the_failure);

  // And in words, for `agent calls`.
  const std::string said = wordsOf(record);
  INFO(said);
  CHECK(has(said, "what the modem said in it (observations)"));
  CHECK(has(said, "4 receives answered \"nothing buffered yet\""));
  CHECK(has(said, "a ring: the modem announced 878 bytes"));
  CHECK(has(said, "a receive failed after 30"));
  CHECK(has(said, "nothing answered, the library gave up on the command"));
  CHECK(has(said, "      it asked for 878 bytes, with 878 announced and not yet read; the library's "
                  "response held a receive's answer counting 878 bytes\n"));
  CHECK(has(said, "the other end closed"));
  CHECK(has(said, "the connection closed before the body was complete"));
  // ... and nothing was asked again (task p15-05): the failed command is the last thing in the
  // call. Between p15-03 and p15-05 one more ask stood here and said *the modem held nothing*.
  CHECK_FALSE(has(said, "asked again"));
}

TEST_CASE("no byte of a body, a header or a token is in the record or in its lines") {
  NetBench b;
  std::string sent;
  (void)theStall(b, &sent);
  CallRecord& record = b.http.call_record;
  const std::string said = wordsOf(record);
  INFO(said);
  // The token, the host, the path and the body: S-12, and what the whole list beside this one
  // was written to hold to (walter_agent/call_log.h).
  CHECK_FALSE(has(said, "a-token-nobody-may-print"));
  CHECK_FALSE(has(said, "Bearer"));
  CHECK_FALSE(has(said, "advert-of-a-repeater"));
  CHECK_FALSE(has(said, "server.example"));
  CHECK_FALSE(has(said, "observations\":"));
  CHECK_FALSE(has(said, "xxx"));  // the answer's own bytes
  // Not only the lines: the bytes it is stored as carry none of it either.
  fakes::SimKeyValue kv;
  CHECK(record.keep(3, &kv));
  const std::string stored = kv.raw(core::net::kCallRecordKey);
  CHECK(stored.size() == core::net::kCallRecordHexBytes - 1);
  CHECK_FALSE(has(stored, "a-token"));
  for (std::size_t i = 0; i < stored.size(); ++i) {
    const char c = stored[i];
    const bool a_hex_digit = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
    CHECK(a_hex_digit);
  }
}

TEST_CASE("a call with more moments than the record holds: the first dozen and a count of the rest") {
  NetBench b;
  // A body in one-byte pieces, so that a receive returns one byte at a time and the moments run
  // past the dozen the record keeps: the ring, and then a read a byte.
  b.server().serve("/many", std::vector<std::uint8_t>(60, 'a'));
  b.socket().modem_reads = true;
  b.socket().piece_bytes = 1;
  MemorySink sink;
  const Result r = b.client.get("https://server.example/many", Options{}, sink);
  CHECK(r.status == 200);

  const CallRecord& record = b.http.call_record;
  REQUIRE(record.held());
  // Exactly a dozen kept ...
  CHECK(record.steps() == core::net::kCallMoments);
  // ... and the rest counted, up to the cap the nibble holds.
  CHECK(record.dropped() == core::net::kCallDroppedAtMost);
  const std::string said = wordsOf(record, "a download range");
  INFO(said);
  CHECK(has(said, "more there was no room for"));
  // The first dozen and not the last: the beginning of a call is what a stall is read from.
  CHECK(record.step(0).what == CallMoment::kRing);
  CHECK(record.step(1).what == CallMoment::kData);
  CHECK(record.step(1).value == 1);
  CHECK(record.step(core::net::kCallMoments - 1).what == CallMoment::kData);
}

TEST_CASE("the record round-trips through one value of the store, and a value of another shape is refused") {
  NetBench b;
  (void)theStall(b, nullptr);
  CallRecord& made = b.http.call_record;

  fakes::SimKeyValue kv;
  REQUIRE(made.keep(3, &kv));
  CHECK(kv.writes == 1);

  CallRecord read;
  CHECK_FALSE(read.held());
  REQUIRE(read.load(&kv));
  CHECK(read.held());
  CHECK(read.callWas() == 3);
  CHECK(read.socketId() == made.socketId());
  CHECK(read.bytesSent() == made.bytesSent());
  CHECK(read.notYets() == made.notYets());
  CHECK(read.dropped() == made.dropped());
  CHECK(read.outcome() == made.outcome());
  REQUIRE(read.steps() == made.steps());
  for (std::size_t i = 0; i < made.steps(); ++i) {
    CHECK(read.step(i).what == made.step(i).what);
    CHECK(read.step(i).at_ms == made.step(i).at_ms);
    CHECK(read.step(i).value == made.step(i).value);
    CHECK(read.step(i).state == made.step(i).state);
    CHECK(read.step(i).had_cme == made.step(i).had_cme);
    CHECK(read.step(i).asked == made.step(i).asked);
    CHECK(read.step(i).held_count == made.step(i).held_count);
  }
  CHECK(wordsOf(read) == wordsOf(made));

  // A value of another shape - another firmware's, a flipped character, a version this build does
  // not know - is refused whole rather than read as half a record.
  kv.put(core::net::kCallRecordKey, "not hex at all");
  CallRecord refused;
  CHECK_FALSE(refused.load(&kv));
  CHECK_FALSE(refused.held());
  CHECK(has(wordsOf(refused), "no call has been written down yet"));

  // And forgotten is forgotten.
  CHECK(CallRecord::forget(&kv));
  CallRecord gone;
  CHECK_FALSE(gone.load(&kv));
}

TEST_CASE("a receive the modem answered with a code keeps the code, and a ring with no answer behind it") {
  NetBench b;
  b.server().serve("/agent/v1/heartbeat", {'o', 'k'});
  b.socket().modem_reads = true;
  b.socket().ask_ms = 180;
  // `+CME ERROR: 3`, *operation not allowed*. It was 4 here until task p26-04, which no board
  // can write down as a failed receive: that one is read as *nothing buffered yet*
  // (components/modem/walter_tls.cpp) and is counted.
  b.socket().read_cme = 3;
  MemorySink sink;
  const Result r = b.client.get("https://server.example/agent/v1/heartbeat", Options{}, sink);
  // The close behind this scripted answer is handed over while the receive is out, so the socket
  // layer answers *closed* - which is what this case is not about: it is about the `+CME ERROR`
  // number of the receive that failed.
  CHECK(r.outcome == HttpOutcome::kClosed);

  const CallRecord& record = b.http.call_record;
  const CallStep failed = firstOf(record, CallMoment::kReceiveFailed);
  REQUIRE(failed.what == CallMoment::kReceiveFailed);
  CHECK(failed.had_cme);
  CHECK(failed.cme == 3);
  CHECK(failed.state == 1);
  CHECK(failed.value >= 180);
  const std::string said = wordsOf(record, "heartbeat");
  INFO(said);
  CHECK(has(said, "+CME ERROR: 3"));
  CHECK(has(said, "the library's response held a +CME ERROR\n"));
  CHECK_FALSE(has(said, "nothing answered"));

  // `+CME ERROR: 0` is a code of its own (equipment failure), which is why the byte it is kept in
  // is biased by one: a 0 there has to mean *the modem answered no code at all*.
  CallRecord by_hand;
  by_hand.begin();
  by_hand.wentOut(1000, 40);
  by_hand.receiveFailed(1100, 100, 1, 0);
  by_hand.ended(HttpOutcome::kSocketFailed);
  REQUIRE(by_hand.steps() == 1);
  CHECK(by_hand.step(0).had_cme);
  CHECK(by_hand.step(0).cme == 0);
  CHECK(has(wordsOf(by_hand), "+CME ERROR: 0"));
}

TEST_CASE("a call that never got its request out is still the record, with no moment in it") {
  NetBench b;
  // No such host in the script: the dial is refused before a byte goes out.
  MemorySink sink;
  const Result r = b.client.get("https://nowhere.example/agent/v1/config", Options{}, sink);
  CHECK(r.status == 0);

  const CallRecord& record = b.http.call_record;
  // Held, so that the record kept beside `agent calls`'s newest entry is always that call's and
  // never an older call's.
  REQUIRE(record.held());
  CHECK(record.steps() == 0);
  CHECK(record.bytesSent() == 0);
  CHECK(record.notYets() == 0);
  CHECK(record.outcome() == HttpOutcome::kConnectFailed);
  const std::string said = wordsOf(record, "config");
  INFO(said);
  CHECK(has(said, "0 bytes sent"));
  CHECK(has(said, "on no socket"));
  CHECK(has(said, "the modem said nothing at all after that"));
}

TEST_CASE("every figure the record caps says so rather than reading as exact") {
  CallRecord record;
  record.begin();
  record.onSocket(6);
  record.wentOut(0, 200000);                 // a request longer than the field holds
  for (int i = 0; i < 3; ++i) record.notYet();
  record.rang(70000, 900);                   // past 65 535 ms after the request went out
  record.ended(HttpOutcome::kTimeout);
  CHECK(record.bytesSent() == core::net::kCallBytesAtMost);
  REQUIRE(record.steps() == 1);
  CHECK(record.step(0).at_ms == core::net::kCallMomentAtMost);
  const std::string said = wordsOf(record, "a lease");
  INFO(said);
  CHECK(has(said, "65535 or more bytes sent"));
  CHECK(has(said, "+65535 ms or more"));
  CHECK(has(said, "3 receives answered"));
}
