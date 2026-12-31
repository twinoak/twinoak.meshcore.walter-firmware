// The dial of 27 December 2026, on a whole Walter (task p24-01).
//
// Wake 722 of the unit in service: `socketDial` into a host that answered nothing, which the
// modem's library gave up on at its own 30 seconds - the same 30 seconds the modem had been given
// for the connection, so the modem's `ERROR` arrived just after the library had stopped
// listening, finished a command that had no caller, and left every later call into the library
// waiting for ever. The take-down was one of them. The unit never slept.
//
// Here the modem leaves that one call unanswered (sim/modem_library.h) under the agent's own
// calls, and the wake is held to the rule: the open fails, **no further call reaches the
// library in that boot**, the reset line is pulsed once, the wake reaches its sleep - and
// `agent calls`, the wake's record and the journal say which call it was.
#include <doctest.h>

#include <string>

#include "agent/agent_bench.h"
#include "core/cycle/modem_unanswered.h"
#include "core/net/call_record.h"

using bench::AgentBench;
using core::cycle::Ending;
using core::cycle::Pass;

namespace {

bool has(const std::string& text, const std::string& what) {
  return text.find(what) != std::string::npos;
}

int unansweredEntries(AgentBench& bench, std::string* call) {
  int found = 0;
  core::update::Cursor cursor;
  core::update::Entry e;
  bool more = bench.v().journal.first(&cursor, &e);
  while (more && found < 1024) {
    core::cycle::UnansweredPayload p;
    if (core::cycle::decodeUnanswered(e, &p)) {
      if (found == 0 && call != nullptr) *call = p.call;
      ++found;
    }
    more = bench.v().journal.previous(&cursor, &e);
  }
  return found;
}

const char kSaid[] = "the modem did not answer a call and was reset by its line: nothing more is "
                     "asked of it before the next boot";

}  // namespace

TEST_CASE("a dial that is not answered: the open fails, nothing more reaches the library in that boot, the line is pulsed once and the wake ends in the restart that puts the modem down") {
  AgentBench bench(nullptr, false);
  bench.modemWorks();
  sim::ModemLibrary& library = bench.world.modem.library;
  library.unanswered = "socketDial";
  const Pass& pass = bench.oneWake();

  // The dial was made once, and it was the last thing the library was asked in that boot: not
  // the close of the socket it was for, not a second call's dial, not the take-down.
  CHECK(library.count("socketDial") == 1);
  CHECK(library.left_unanswered == 1);
  REQUIRE_FALSE(library.reached.empty());
  CHECK(library.reached.back() == "socketDial");
  CHECK(library.reached_after_unanswered == 0);
  CHECK(bench.world.http.socket.socket_ids.empty());  // no connection was ever made
  CHECK(bench.world.http.server.requests.empty());

  // The modem was reset by its line, once, and is down; nothing asked it to be.
  CHECK(bench.world.modem_line.pulses == 1);
  CHECK(bench.world.modem.line_resets == 1);
  CHECK_FALSE(bench.world.modem.radioOn());
  CHECK(bench.world.modem.take_downs == 0);

  // **The wake reached its end**, which is the whole of what 27 December did not do - and its
  // end, since task p25-03, is the restart into the one boot that puts the modem down by a call
  // and sleeps (core/cycle/modem_put_down.h).
  CHECK(pass.ending == Ending::kPutDown);
  CHECK(bench.v().sleeper.sleeps == 0);
  CHECK(bench.v().restart.asked == 1);

  // What the unit says of it. The wake's record:
  CHECK(pass.reached == interfaces::Reached::kModemUnanswered);
  char line[224] = {};
  (void)core::cycle::recordLine(pass, line, sizeof line);
  CHECK(has(std::string(line), "nothing sent: a modem call was not answered"));
  // The journal: the call by its name.
  std::string call;
  CHECK(unansweredEntries(bench, &call) == 1);
  CHECK(call == "socketDial");
  // `agent calls`: the line of the call it happened in.
  const std::string said = bench.v().runLine("agent calls");
  INFO(said);
  CHECK(has(said, std::string("nothing answered, ") + kSaid));
  CHECK(has(said, std::string("it ended as: ") + kSaid));
  // And `lte`.
  const std::string lte = bench.v().runLine("lte");
  INFO(lte);
  CHECK(has(lte, "the modem did not answer `socketDial` (out for 30000 ms"));

  // The wake after it is an ordinary one: the modem answers, the calls go out.
  library.unanswered = nullptr;
  const Pass& next = bench.oneWake();
  CHECK(next.ending == Ending::kSlept);
  CHECK(library.reached_after_unanswered == 0);
  CHECK(bench.world.modem_line.pulses == 1);
  CHECK(bench.put_down_boots == 1);
  CHECK(bench.world.modem.take_downs == 2);  // the boot between the two, and this wake
  CHECK_FALSE(bench.world.http.server.requests.empty());
  CHECK(next.reached == interfaces::Reached::kAnswered);
}

TEST_CASE("the second dial of a wake is the one not answered: the first call stands, and the wake still ends") {
  AgentBench bench(nullptr, false);
  bench.modemWorks();
  sim::ModemLibrary& library = bench.world.modem.library;
  library.unanswered = "socketDial";
  library.unanswered_after = 1;
  // A wake has a second dial only against a server that closes after every answer (task p26-02).
  bench.world.http.server.keeps_connections = false;
  const Pass& pass = bench.oneWake();

  CHECK(library.count("socketDial") == 2);
  CHECK(library.reached.back() == "socketDial");
  CHECK(library.reached_after_unanswered == 0);
  CHECK(bench.world.http.server.requests.size() == 1);  // the call before it was a whole one
  CHECK(bench.world.modem_line.pulses == 1);
  CHECK(pass.ending == Ending::kPutDown);
}

TEST_CASE("a dial the modem refuses is not a dial it did not answer: the calls after it are made") {
  AgentBench bench(nullptr, false);
  bench.modemWorks();
  sim::ModemLibrary& library = bench.world.modem.library;
  library.refused = "socketDial";
  const Pass& pass = bench.oneWake();

  CHECK(library.left_unanswered == 0);
  CHECK(library.not_asked == 0);
  // More than one dial: the wake's other calls each tried their own.
  CHECK(library.count("socketDial") > 1);
  // And the way down was asked for and answered.
  CHECK(library.reached.back() == "setOpState");
  CHECK(bench.world.modem.take_downs == 1);
  CHECK(bench.world.modem_line.pulses == 0);
  CHECK(pass.ending == Ending::kSlept);
  CHECK(pass.reached != interfaces::Reached::kModemUnanswered);
  CHECK(unansweredEntries(bench, nullptr) == 0);
  const std::string said = bench.v().runLine("agent calls");
  CHECK_FALSE(has(said, "did not answer"));
}
