// The HTTPS client's bench (task p3-02): a clock whose delays take no time, the scripted server
// behind the fake TLS socket, the firmware's own HTTP/1.1 over it (sim/fake_http.h), and the
// client and the download on top. Shared by the client's, the download's, the fetch's and the
// console's tests.
#pragma once

#include <doctest.h>

#include <cstdint>
#include <string>
#include <vector>

#include "core/net/client.h"
#include "core/net/download.h"
#include "fakes/capture.h"
#include "fakes/fake_clock.h"
#include "sim/fake_http.h"

namespace bench {

// A body into a vector.
class MemorySink final : public interfaces::HttpBodySink {
 public:
  std::vector<std::uint8_t> bytes;
  bool piece(const std::uint8_t* data, std::size_t size) override {
    bytes.insert(bytes.end(), data, data + size);
    return true;
  }
  std::string text() const { return std::string(bytes.begin(), bytes.end()); }
};

// A download's sink into a vector: held() is its size, restart() empties it.
class MemoryDownloadSink final : public core::net::DownloadSink {
 public:
  std::vector<std::uint8_t> bytes;
  int restarts = 0;
  bool refuse_restart = false;
  bool refuse_writes = false;
  std::uint32_t held() override { return static_cast<std::uint32_t>(bytes.size()); }
  bool write(const std::uint8_t* data, std::size_t size) override {
    if (refuse_writes) return false;
    bytes.insert(bytes.end(), data, data + size);
    return true;
  }
  bool restart() override {
    if (refuse_restart) return false;
    ++restarts;
    bytes.clear();
    return true;
  }
};

// Bytes that are not a repeating pattern, so a byte fetched twice or a range misplaced shows.
inline std::vector<std::uint8_t> patternBytes(std::size_t n, std::uint32_t seed = 1) {
  std::vector<std::uint8_t> out(n);
  std::uint32_t x = seed * 2654435761u + 12345u;
  for (std::size_t i = 0; i < n; ++i) {
    x = x * 1664525u + 1013904223u;
    out[i] = static_cast<std::uint8_t>(x >> 24);
  }
  return out;
}

struct NetBench {
  fakes::FakeClock clock;
  sim::FakeHttp http{clock};
  core::net::Client client{http, clock};
  core::net::Download download{client, clock};
  fakes::CaptureOut trace;

  sim::ScriptedServer& server() { return http.server; }
  const sim::ScriptedServer& server() const { return http.server; }
  sim::FakeTlsSocket& socket() { return http.socket; }

  // The requests the server saw with this path.
  int requestsTo(const std::string& path) const {
    int n = 0;
    for (const sim::SeenRequest& r : http.server.requests) {
      if (r.path == path) ++n;
    }
    return n;
  }
};

// Serve, under `path`, a body that makes the whole answer - head and all - exactly `total` bytes
// long, which is what the modem's rings and reads count (task p26-04). The head's length is the
// scripted server's business, so it is measured on a server of its own.
inline void serveAnAnswerOf(NetBench& b, const std::string& path, std::size_t total) {
  const std::size_t guess = total / 2;
  sim::ScriptedServer probe;
  probe.agent_version_required = false;
  probe.serve(path, std::vector<std::uint8_t>(guess, 'x'));
  const std::size_t head =
      probe.respond("GET " + path + " HTTP/1.1\r\nHost: server.example\r\n\r\n").size() - guess;
  REQUIRE(total > head);
  REQUIRE(std::to_string(total - head).size() == std::to_string(guess).size());
  b.server().serve(path, std::vector<std::uint8_t>(total - head, 'x'));
}

// **A receive that is never answered, as a board on this firmware meets one** (task p26-04): an
// answer of 878 bytes - the length every lost answer had at the server in November 2026
// (tasks/phase-10/FOLLOWUPS.md) - reaches the modem in one piece, its ring is handed over, the
// read for those 878 bytes goes out, and the library gives up on it after its thirty seconds with
// the whole answer in its response. The server's close arrives while it is out, unless
// `the_close_is_seen` says the library lost that event. `not_yets` makes the server slow by so
// many seconds, each of which the firmware spends one ask on that the modem has nothing for.
constexpr std::uint32_t kLostRingMs = 175;       // the ring, with a server that is not slow
constexpr std::uint32_t kNotYetEveryMs = 1010;   // the ask a second apart, and its own ten
inline void aReceiveIsNeverAnswered(NetBench& b, const std::string& path, int not_yets = 0,
                                    bool the_close_is_seen = true) {
  serveAnAnswerOf(b, path, 878);
  sim::FakeTlsSocket& socket = b.socket();
  socket.modem_reads = true;
  socket.loses_the_ok = true;
  socket.first_arrival_ms = kLostRingMs - socket.handed_over_ms +
                            static_cast<std::uint32_t>(not_yets) * kNotYetEveryMs;
  socket.close_gap_ms = 800;
  socket.close_event_lost = !the_close_is_seen;
}

inline bool has(const std::string& text, const char* what) { return text.find(what) != std::string::npos; }

}  // namespace bench
