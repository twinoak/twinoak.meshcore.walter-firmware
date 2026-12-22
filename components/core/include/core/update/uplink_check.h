// The third condition of the Walter's own trial (task p2-04; spec/SYSTEM.md S-6: "a new image is
// confirmed only after it has booted, spoken to the RAK and reached the server"): one exchange
// with the backend over the uplink. Phase 3 brings the modem and the server; until then this is
// an interface with two implementations - the fake in the tests, and in the firmware the one
// below, which says that no server is configured.
//
// What the condition is, when there is a server: kUplinkCondition names it. The strongest
// statement available without an agent (spec/SYSTEM.md §8: nothing talks to MeshMaster yet) is
// to reach the configured server's TLS port and complete a handshake with its chain verified -
// which proves the modem attaches, the network routes, and the unit can still talk to the one
// host it exists to talk to. Phase 3's HTTPS client (tasks/phase-3/02) implements it over the
// modem and replaces UnconfiguredUplink in main/.
//
// The rule that keeps a factory image from rejecting itself: an uplink that answers
// kNotConfigured makes the third condition *not applicable*, and the trial confirms on the first
// two. A unit that has nothing to reach cannot be failed for not reaching it, and failing it for
// that would brick the first update of every unit. Tested in
// host_test/core/update/test_self_update.cpp.
//
// **What "nothing to reach" is changed on 22 December 2026** (task p20-01). It used to be an
// empty host, because `server.url` was unset until a person typed one; the key has the default
// `https://meshmaster.dk` since that task, so **the host is now always configured** and an empty
// one is only a URL this firmware cannot take apart (a port over 65535). What a unit out of the
// factory still has not got is a **token**, and an implementation whose attempt is a call that
// carries one - the agent's heartbeat (walter_agent/agent_uplink_check.h) - can make no attempt
// without it: it would answer *nothing was sent* at every look and the window would end in a
// rollback. So `tokenIs()` below tells the check whether this unit has one, the console says so
// at boot and at every `set server.token`, and an agent with no token answers *not configured*:
// the condition does not apply and a unit nobody has provisioned confirms its update on the first
// two conditions, exactly as it did before the default. An implementation that makes its own
// attempt and needs no token (core/update/tls_check.h) ignores it and reaches the default host.
#pragma once

#include <cstdint>

namespace core {
namespace update {

enum class UplinkCondition : std::uint8_t {
  kTlsHandshake = 1,  // reach the configured server's TLS port and complete a verified handshake
};

// The condition the firmware applies when a server is configured. TO BE SET ON THE BENCH, with
// the window (self_update.h): the first unit that attaches says how long a handshake takes.
constexpr UplinkCondition kUplinkCondition = UplinkCondition::kTlsHandshake;

// The server the trial must reach **before the console has said anything**: empty, which means
// "not configured", so the condition does not apply. It is the state of one of these objects
// between its constructor and `Console::begin()` and nothing more. **The server is the
// `server.url` setting** (core/settings/keys.h, task p3-03): the console takes the URL apart and
// hands the host and the port to setServer() at boot and at every change, and since task p20-01
// that key has a default - so every unit is given `meshmaster.dk` here at its first boot, and
// what a unit out of the factory lacks is the token `tokenIs()` carries.
constexpr const char* kSelfUpdateServerHost = "";
constexpr std::uint16_t kSelfUpdateServerPort = 443;

enum class UplinkVerdict : std::uint8_t {
  kReached = 0,        // the exchange completed: the third condition is met
  kFailed,             // the attempt failed (no attach, no route, no handshake); try again later
  kNotConfigured,      // no server is configured: the condition does not apply
  // **Nothing was sent.** An implementation that does not make the attempt itself - the agent's,
  // where the attempt is a heartbeat the wake posts and this is a reading of what it came to
  // (walter_agent/agent_uplink_check.h) - answers this while there is nothing new to report. It
  // is not a failure: *the server was not reached* and *nothing was ever asked* are two findings
  // and v0.1.6 was condemned by the second (task p14-05). The trial leaves the condition where it
  // was, counts no attempt, and looks again.
  kNotTried,
};

const char* describe(UplinkVerdict verdict);

class UplinkCheck {
 public:
  virtual ~UplinkCheck() = default;
  // One attempt. May take as long as an LTE attach; the trial window allows for it.
  virtual UplinkVerdict check() = 0;
  // What it would try, for a console line: "a TLS handshake with <host>:<port>".
  virtual const char* serverHost() const = 0;
  virtual std::uint16_t serverPort() const = 0;

  // A person has set `server.url` at the console (task p3-03). The host must stay alive as long
  // as this object does, which the settings store's own buffer does
  // (core/settings/settings.h); an empty host is "not configured" again, and the condition stops
  // applying. Takes effect at the next trial: a trial already running was begun against the
  // server the unit had then.
  virtual void setServer(const char* host, std::uint16_t port) = 0;

  // **Whether this unit has a `server.token`** (task p20-01), said by the console at boot and at
  // every `set server.token` and `erase confirm` - never the token itself, which no object of
  // this firmware but the settings store and the uplink's own header ever holds (S-12). Only an
  // implementation whose attempt *is* a call carrying the token needs it; the two that make a
  // handshake of their own do not, so the base does nothing and they do not override it.
  virtual void tokenIs(bool there) { (void)there; }
};

// The firmware's implementation until phase 3: kSelfUpdateServerHost is empty, so there is
// nothing to reach and the condition does not apply. A non-empty host with no modem driver in
// the build is a mistake this class refuses to paper over: it answers kFailed then, so that a
// build which names a server it cannot reach rolls its update back rather than confirming it
// blind. Since task p20-01 a console hands it the `server.url` default, so that is what it
// answers in a build with no modem - which no release is, and no unit has ever run. Tested on the
// host.
class UnconfiguredUplink final : public UplinkCheck {
 public:
  explicit UnconfiguredUplink(const char* host = kSelfUpdateServerHost,
                              std::uint16_t port = kSelfUpdateServerPort)
      : host_(host != nullptr ? host : ""), port_(port) {}
  UplinkVerdict check() override { return host_[0] == 0 ? UplinkVerdict::kNotConfigured : UplinkVerdict::kFailed; }
  const char* serverHost() const override { return host_; }
  std::uint16_t serverPort() const override { return port_; }
  void setServer(const char* host, std::uint16_t port) override {
    host_ = host != nullptr ? host : "";
    port_ = port;
  }

 private:
  const char* host_;
  std::uint16_t port_;
};

}  // namespace update
}  // namespace core
