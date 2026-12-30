// The console's seam into the agent's loop (task p4-05): `agent wake` - one wake of the loop
// now, each step and the report printed - `agent jobs` - the last ten jobs as the library
// remembers them - and `agent state` - the state a sleep keeps. The loop itself is
// components/agent/'s (`agent::AgentBackend`, over the copied library), and core/ cannot name
// it (agent/ is built on core/, not the other way round), so the console takes this interface
// and main/ hands it the implementation. A build without one answers in one line.
//
// What crosses it is text into the console's own `TextOut`, written by the implementation: the
// library's own `jobs` report and this firmware's lines about the loop's state. **No token and
// no password crosses it**: a job's record is an id, a type, an outcome and two counts; the state
// is counters and durations; and the one wake `agent wake` runs posts through the same uplink
// as a wake from sleep does, whose rails (task p4-03) keep the token in the header and nowhere
// else.
#pragma once

#include <cstddef>

#include "core/update/journal.h"
#include "interfaces/text_out.h"

namespace core {
namespace console {

class AgentLoopProbe {
 public:
  virtual ~AgentLoopProbe() = default;

  // One wake of the loop, now, with the uplink the console has already found up: the six steps
  // in order, each printed as it ends, then the report. False when the loop could not run at all
  // (not configured, halted on a 401), with the reason printed.
  virtual bool wake(interfaces::TextOut& out) = 0;

  // The last ten jobs, newest first: id, type, outcome, transactions, posted.
  virtual void jobs(interfaces::TextOut& out) = 0;

  // The loop's saved state - what the next wake restores - and what the sleep keeps beside it.
  virtual void state(interfaces::TextOut& out) = 0;

  // The last eight calls to the server that did not come back 2xx, newest first (task p13-02):
  // which call, what came back, the wake's number and when. No token, no password and no byte of
  // a body crosses here either - an entry is a kind, a number and two timestamps
  // (walter_agent/call_log.h).
  virtual void calls(interfaces::TextOut& out) = 0;

  // **An agent's entry of the flash journal in words** (task p25-04): `kind::kAgentJob`, whose
  // 48 bytes are the agent's own layout (walter_agent/firmware_jobs.h). Two lines, without the
  // list's number and without a newline, as the entries beside it are described. False - and
  // nothing written - for an entry that is not one, which the list then prints as unknown.
  virtual bool describeJobEntry(const update::Entry& entry, char* first, std::size_t first_cap,
                                char* second, std::size_t second_cap) const = 0;
};

}  // namespace console
}  // namespace core
