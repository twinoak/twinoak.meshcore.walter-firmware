// `journal` reads an agent's entry (task p25-04).
//
// On 30 December 2026 the report of the unit in service had, beside the second switch of its own
// firmware, `kind 0x0007, 48 byte(s) - nothing in this build reads it`. It was this firmware's own
// record of the job whose result it owed (walter_agent/firmware_jobs.h, `kind::kAgentJob`), and
// the one entry that said why two applies read *failed* on the server. The list says it now: which
// job, of which product, in what state, for which version.
#include <doctest.h>

#include <cstdint>
#include <cstring>
#include <string>

#include "agent/agent_bench.h"
#include "core/update/journal.h"

using agent::ApplyOutcome;
using agent::JobEntry;
using agent::JobEntryState;
using agent::ProvisionOutcome;
using bench::AgentBench;

namespace {

namespace jnl = core::update;

bool has(const std::string& text, const std::string& what) {
  return text.find(what) != std::string::npos;
}

JobEntry entryOf(long long job, JobEntryState state, std::uint8_t product, ApplyOutcome outcome,
                 const char* version) {
  JobEntry e;
  e.job_id = job;
  e.state = state;
  e.product = product;
  e.outcome = outcome;
  e.slot = 1;
  e.at_epoch = 1798638556u;
  for (std::size_t i = 0; i < sizeof e.hash16; ++i) e.hash16[i] = static_cast<std::uint8_t>(0xA0 + i);
  for (std::size_t i = 0; version[i] != 0 && i + 1 < sizeof e.to_version; ++i) e.to_version[i] = version[i];
  return e;
}

void append(AgentBench& bench, const JobEntry& e) {
  std::uint8_t bytes[agent::kJobEntryBytes];
  agent::encode(e, bytes);
  REQUIRE(bench.v().journal.append(jnl::kind::kAgentJob, bytes, sizeof bytes) ==
          jnl::JournalError::kNone);
}

}  // namespace

TEST_CASE("the journal's list prints an agent's entry in words: which job, of which product, in what state and for which version") {
  AgentBench bench(nullptr, false);
  struct Case {
    JobEntry entry;
    const char* first;
  };
  JobEntry not_taken = entryOf(110200, JobEntryState::kNotTaken, agent::kProductForWalter,
                               ApplyOutcome::kNone, "0.1.18");
  not_taken.http_status = 400;
  const Case cases[] = {
      {entryOf(110139, JobEntryState::kOwed, agent::kProductForWalter, ApplyOutcome::kNone, "0.1.18"),
       "job 110139, the Walter's own update, its result is owed to the server; version 0.1.18\n"},
      {entryOf(110139, JobEntryState::kPosted, agent::kProductForWalter, ApplyOutcome::kCommitted, "0.1.18"),
       "job 110139, the Walter's own update, its result was posted: committed; 0.1.18 runs after it\n"},
      {entryOf(110139, JobEntryState::kEnded, agent::kProductForWalter, ApplyOutcome::kRolledBack, "0.1.17"),
       "job 110139, the Walter's own update, ended: rolledBack; 0.1.17 runs after it\n"},
      {not_taken,
       "job 110200, the Walter's own update, the server did not take its result (http 400); version 0.1.18\n"},
      {entryOf(7, JobEntryState::kEnded, agent::kProductForRadio, ApplyOutcome::kStuck, ""),
       "job 7, an update of the radio, ended: stuck\n"},
      {entryOf(8, JobEntryState::kPosted, agent::kProductForSession, ApplyOutcome::kCommitted, "0.1.6"),
       "job 8, a session of the radio as a scanner, its result was posted: restored; version 0.1.6\n"},
      // The base's fifth ending is a number no apply has: such an entry was read by nothing.
      {entryOf(9, JobEntryState::kEnded, agent::kProductForBase,
               static_cast<ApplyOutcome>(ProvisionOutcome::kFailed), ""),
       "job 9, the radio's base, ended: failed\n"},
  };
  for (const Case& c : cases) {
    append(bench, c.entry);
    const std::string said = bench.v().runLine("journal");
    INFO(said);
    CHECK(has(said, c.first));
    const bool base = c.entry.product == agent::kProductForBase;
    CHECK(has(said, base ? "       slot 1, device id a0a1a2a3a4a5a6a7, at epoch 1798638556\n"
                         : "       slot 1, image sha256 a0a1a2a3a4a5a6a7..., at epoch 1798638556\n"));
    CHECK_FALSE(has(said, "nothing in this build reads it"));
  }
  // What a report carries is the same list.
  JobEntry untimed = cases[0].entry;
  untimed.at_epoch = 0;
  append(bench, untimed);
  CHECK(has(bench.v().runLine("journal"), "image sha256 a0a1a2a3a4a5a6a7...\n"));
}

TEST_CASE("an entry of a kind nothing reads, and an agent's entry that does not decode, still print as they did") {
  AgentBench bench(nullptr, false);
  std::uint8_t bytes[jnl::kPayloadMax] = {};
  REQUIRE(bench.v().journal.append(0x7ABC, bytes, 5) == jnl::JournalError::kNone);
  std::string said = bench.v().runLine("journal");
  INFO(said);
  CHECK(has(said, ": kind 0x7abc, 5 byte(s) - nothing in this build reads it\n"));
  // State 0 is no entry of the agent's, whatever its kind says.
  REQUIRE(bench.v().journal.append(jnl::kind::kAgentJob, bytes, sizeof bytes) ==
          jnl::JournalError::kNone);
  said = bench.v().runLine("journal");
  CHECK(has(said, ": kind 0x0007, 48 byte(s) - nothing in this build reads it\n"));
}

TEST_CASE("the longest an agent's entry can say is printed whole") {
  AgentBench bench(nullptr, false);
  JobEntry e = entryOf(9223372036854775807LL, JobEntryState::kNotTaken, 200, ApplyOutcome::kRolledBack,
                       "255.255.255");
  e.http_status = 65535;
  e.slot = 255;
  e.at_epoch = 0xFFFFFFFFu;
  append(bench, e);
  const std::string said = bench.v().runLine("journal");
  INFO(said);
  CHECK(has(said, "job 9223372036854775807, a product this build has no name for, the server did "
                  "not take its result (http 65535): rolledBack; version 255.255.255\n"));
  CHECK(has(said, "slot 255, image sha256 a0a1a2a3a4a5a6a7..., at epoch 4294967295\n"));
}
