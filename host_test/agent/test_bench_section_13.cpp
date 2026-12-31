// The two examples of `docs/bench.md` §13 are what this firmware prints (task p26-04).
//
// The section shows a person what the record of a failed call looks like, and of the call beside it
// that worked, so that they know which lines to write down. Until this task the examples were
// typed by hand and had gone stale: a record of hundreds of receives answered *nothing buffered
// yet*, which no firmware since v0.1.19 can write. So they are read out of the document here, and
// each block has to be in what `agent calls` prints after the wake below, line for line.
#include <doctest.h>

#include <filesystem>
#include <fstream>
#include <functional>
#include <string>
#include <vector>

#include "agent/agent_bench.h"
#include "sim/quiet_repeater.h"

using bench::AgentBench;

namespace {

// The fenced block of docs/bench.md marked ```<name>, with the fence's own indentation taken off.
std::string blockOf(const std::string& name) {
  const std::filesystem::path path = std::filesystem::path(TWINOAK_REPO_ROOT) / "docs" / "bench.md";
  std::ifstream in(path);
  REQUIRE_MESSAGE(in.good(), "cannot read docs/bench.md");
  std::string out;
  std::string line;
  std::size_t indent = 0;
  bool inside = false;
  int found = 0;
  while (std::getline(in, line)) {
    if (!line.empty() && line.back() == '\r') line.pop_back();
    const std::size_t first = line.find_first_not_of(' ');
    if (first != std::string::npos && line.compare(first, 3, "```") == 0) {
      inside = line.substr(first) == "```" + name;
      indent = first;
      found += inside ? 1 : 0;
      continue;
    }
    if (inside) out += (line.size() > indent ? line.substr(indent) : std::string()) + "\n";
  }
  CHECK_MESSAGE(found == 1, "docs/bench.md has " << found << " block(s) marked " << name);
  return out;
}

// The wake of the examples: the config, the heartbeat, the claim and the job's result are
// answered, each in two pieces as this server's answers come, and the `observations` post is
// answered too - and the library never hears the end of it.
std::string whatItPrints(AgentBench& bench) {
  bench.modemWorks();
  bench.alreadyHeard();
  sim::FakeTlsSocket& socket = bench.world.http.socket;
  socket.modem_reads = true;
  socket.tail_bytes = 5;
  bench.server().on_call = [&socket](const std::string& path) {
    if (path != "/agent/v1/observations") return;
    socket.tail_bytes = 0;
    socket.loses_the_ok = true;
  };
  // ... whose answer is 820 bytes with its head, as meshmaster.dk's was to the unit in service on
  // 31 December 2026 - one of the eight lengths. This server's own is 151, so it is made up to
  // that with a header.
  sim::ScriptedServer& server = bench.world.http.server;
  const std::function<bool(const sim::SeenRequest&, sim::ScriptedReply*)> before = server.on_request;
  server.on_request = [before](const sim::SeenRequest& request, sim::ScriptedReply* reply) {
    const bool answered = before(request, reply);
    if (request.path == "/agent/v1/observations") {
      const std::string name = "X-Filler: ";
      reply->headers.push_back(name + std::string(820 - 151 - name.size() - 2, 'x'));
    }
    return answered;
  };
  for (std::uint8_t i = 0; i < 3; ++i) {
    sim::SimRak::Advert a;
    a.pubkey.assign(32, static_cast<std::uint8_t>(0xA0 + i));
    a.age_s = 30;
    a.snr_q4 = 21;
    a.rssi = -91;
    a.path_len = 0;
    a.app_data = {0x82, 'R', 'i', 's', 's', 'k', 'o', 'v'};
    bench.world.simrak->observations.push_back(a);
  }
  bench.server().queue(bench::ownJob(31, agent::kStateType, "{}").json());
  (void)bench.oneWake();
  return bench.v().runLine("agent calls");
}

}  // namespace

TEST_CASE("the records of docs/bench.md section 13 are what the firmware prints, line for line") {
  sim::QuietRepeater repeater;
  AgentBench bench(&repeater, false);
  const std::string said = whatItPrints(bench);
  for (const char* name : {"the failed call", "the failed call and the one that worked"}) {
    const std::string block = blockOf(name);
    CHECK_FALSE(block.empty());
    const bool printed = said.find(block) != std::string::npos;
    CHECK_MESSAGE(printed, "docs/bench.md, the block marked `" << name << "`, says\n"
                                                                << block << "\nand `agent calls` printed\n"
                                                                << said);
  }
}
