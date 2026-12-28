// Per-repeater login state with a lifetime (EXIT-NODES §5, §7).
//
// A session is reused within its lifetime, so the status and telemetry probes the server
// schedules in one slot and claims together cost **one** login; it is dropped when a request goes
// unanswered (the repeater may have rebooted and forgotten us) and when a job needs a higher
// class than the session has.
//
// **The cache never holds a session above its level** (task p3.5-41). A login is judged against
// the class it was for the moment the reply comes back: a session whose granted role falls short
// of the class that asked for it is stored at the class it can carry, and get() hands one out
// only when its role satisfies the class asked for, however the session was obtained. So a
// read-only session is reusable by a guest-class job and invisible to an admin-class one.
//
// Host-portable: millisecond counts in, four slots of static RAM, no allocation.

#pragma once

#include <cstddef>
#include <cstdint>

#include <agent/IMesh.h>
#include <agent/JobEnvelopes.h>
#include <agent/ReplyCodec.h>

namespace mm {

struct RepeaterSession {
  char key[kPublicKeyHexLen + 1] = {0};
  CredentialClass credentialClass = CredentialClass::None;
  uint8_t permissions = 0;
  uint32_t loggedInAtMs = 0;

  // **The path the claim of the job that opened this session carried** (task p1.21-71), so that a
  // job which reuses the session can tell whether the way back the repeater holds is still the
  // way its sends are about to go. The repeater was told that way back before this session's own
  // login; a claim that now names another path means the repeater would answer along hops this
  // job is not using, so the way back is told again before the job's first send.
  //
  // `hasPath` false is a session opened by a flood - the server knew no path - and `pathLen` 0
  // with `hasPath` true is a direct pair, whose way back is the empty path. `pathLen` is the
  // encoded `path_len` byte MeshCore uses, `(hashSize - 1) << 6 | hopCount`, so a path of the
  // same hops at another width is a different path, which it is: the hops a packet is addressed
  // to are the bytes, not the nodes.
  bool hasPath = false;
  uint8_t pathLen = 0;
  uint8_t path[kMeshPathCap] = {};

  // **The firmware level the login that opened this session was told** (task p1.38-105):
  // MeshCore's `FIRMWARE_VER_LEVEL`, the ninth byte of that login's reply, and false for a legacy
  // reply that carried none. A job that **reuses** the session has made no login of its own, so
  // until this task it knew no level and sent its console lines with no prefix: job 89129 of
  // 20 December 2026 ran its second and third attempts on a session job 89132 had opened, 43 and
  // 471 seconds old, and said *this job has not been told the repeater's firmware level*. The
  // level is the session's now, and a job on it weighs it as it would weigh its own login's.
  // Last in the struct, where the two bytes are bytes its alignment already paid for.
  bool hasFirmwareLevel = false;
  uint8_t firmwareLevel = 0;

  // Were this session's hops the same as these? The comparison the reuse above is decided by.
  bool samePathAs(const uint8_t* bytes, uint8_t len, bool has) const {
    if (has != hasPath) return false;
    if (!has) return true;
    if (len != pathLen) return false;
    const size_t width = static_cast<size_t>(len & 63) * static_cast<size_t>((len >> 6) + 1);
    if (width == 0) return true;
    if (bytes == nullptr) return false;
    for (size_t i = 0; i < width && i < sizeof path; i++) {
      if (path[i] != bytes[i]) return false;
    }
    return true;
  }

  uint8_t role() const { return permissions & kPermRoleMask; }
  bool isAdmin() const { return role() == kPermAdmin; }
  const char* tier() const { return permissionName(permissions); }
  bool satisfies(CredentialClass wanted) const { return role() >= roleNeededFor(wanted); }
};

// ------------------------------------------- the way back, remembered (task p1.33-97)
//
// **What a repeater holds about the way home, as far as this exit node knows.** A repeater stores
// an `out_path` for a key of its access list from a PATH packet that key sent it and from nothing
// else (`onPeerPathRecv`, examples/simple_repeater/MyMesh.cpp at a2921870), and it keeps that
// path **in flash** with the entry (`ClientACL::save` writes `out_path_len` and `out_path`), so a
// way back told once holds across the repeater's own reboots.
//
// Until task p1.33-97 the way back was told before **every** login that went out direct, each try,
// which cost one packet a job and no transaction. A job that makes no login at all has no login to
// hang it on, so it has to be told **when it is owed** - and what owes one is the question this
// table answers: has this exit node told this repeater this path since it started? Nothing here is
// written to flash, because a packet that was lost is indistinguishable from one that landed and
// the cheap mistake is to tell one again.
//
// The path is at most `kMaxClaimPathHops` hops of three bytes, which is the widest a claim can
// carry; `pathLen` is the encoded `path_len` byte MeshCore uses, as `RepeaterSession` keeps it.
constexpr size_t kWayBackPathCap = static_cast<size_t>(kMaxClaimPathHops) * 3;
// And it is the same number `IMesh::WayBack` hands a told path back in (task p1.34-98), because
// the row below is written from that path and from nothing else.
static_assert(kWayBackPathCap == kWayBackPathBytes, "the table holds exactly what a telling hands back");

struct WayBackTold {
  char key[kPublicKeyHexLen + 1] = {0};
  bool hasPath = false;
  uint8_t pathLen = 0;
  uint8_t path[kWayBackPathCap] = {};
  // **Jobs to this repeater in a row in which nothing was heard** (task p1.36-102). A repeater
  // that restarts answers along the path it last wrote to flash and nothing else would tell this
  // board: the entry is still there, the `out_path` with it, so every send of a job on the entry
  // goes out direct into a silence this table believes is a path. Three jobs in a row that heard
  // nothing buy one more telling of the way back - one packet, after three jobs' worth of
  // evidence - and the count goes back to 0 when it is told or when anything is heard.
  uint8_t silentJobs = 0;

  // The same comparison `RepeaterSession::samePathAs` makes, over the shorter buffer: the hops a
  // packet is addressed to are the bytes, so a path of the same hops at another width is another
  // path.
  bool samePathAs(const uint8_t* bytes, uint8_t len, bool has) const;
};

class WayBackStore {
 public:
  // Eight repeaters. A board claims two jobs at a time and holds four sessions, but a way back
  // outlives a session by design - the repeater keeps the path in flash - so this remembers more
  // repeaters than the session cache does, and the cost of forgetting one is a single packet.
  static constexpr size_t kMaxRemembered = 8;

  // **How many jobs in a row may hear nothing before the way back is told again** (task
  // p1.36-102). Three: on a path that answers one exchange in seven, two silent jobs in a row are
  // 73 in 100 and three are 64 in 100, so two would spend a packet on nothing most times it fired
  // - and three is still cheap against a repeater that really did restart and will answer nothing
  // at all until it is told where to send.
  static constexpr uint8_t kSilentJobsBeforeTelling = 3;

  // Has this repeater been told **this** path since this exit node started? False for a key the
  // table has never held, for one whose row names another path, and for a null or empty key.
  bool holds(const char* key, const uint8_t* pathBytes, uint8_t pathLen, bool hasPath) const;

  // **Something was heard from this repeater**: the count of silent jobs goes back to 0. Safe for
  // a key the table does not hold, which is a repeater that is owed a telling anyway.
  void heard(const char* key);

  // **A job to this repeater heard nothing at all**: the count goes up by one, and stops at the
  // bound so that it cannot wrap. Only a row this table already holds is counted - a repeater
  // with no row owes a telling for want of one, and nothing here could make that truer.
  void nothingHeard(const char* key);

  // Whether those jobs have now added up: the next send to this repeater is told the way back
  // even though the row says it was told once, because a repeater that restarted says nothing
  // and a path it has forgotten reads exactly like a path that is there.
  bool owedAfterSilentJobs(const char* key) const;

  // One was told: the row for this key, or a new one - the oldest replaced when every row is
  // taken. A repeater whose path has changed replaces its own row, because its `out_path` is one
  // field and the newest telling is what it holds.
  void note(const char* key, const uint8_t* pathBytes, uint8_t pathLen, bool hasPath);

  // **A reply came home flooded, so this repeater holds no way back of ours after all**: the row
  // goes, and the next send to that repeater owes one. A repeater answers a direct request along
  // the `out_path` it holds and floods when it holds none, so a flooded reply is the evidence
  // that the belief this table carried was wrong - the packet was lost, or the entry was not
  // there when it arrived. Safe to call for a key the table does not hold.
  void forget(const char* key);

  void clear();
  size_t count() const;
  // The rows, for the console's `sessions`: the row at `i` when it is taken, else nullptr.
  // Nothing in one is a secret - a public key and the hops a packet goes by.
  const WayBackTold* slot(size_t i) const;

 private:
  int indexOf(const char* key) const;

  WayBackTold told_[kMaxRemembered];
  bool used_[kMaxRemembered] = {};
  uint8_t next_ = 0;  // the row the next unknown repeater takes: round-robin, so the oldest goes
};

class SessionStore {
 public:
  // Four repeaters at once: a claim takes two jobs, and a board paces one transaction at a time,
  // so this is already more than the loop can have in flight.
  static constexpr size_t kMaxSessions = 4;

  // The .NET agent's default (AgentOptions.SessionLifetimeSeconds): ten minutes, which is inside
  // the firmware's own transient login table and short enough that a repeater that rebooted is
  // found out by the next job rather than by the one after it.
  static constexpr uint32_t kLifetimeMs = 600000;

  // The live session for a repeater at this class, or nullptr: absent, expired, logged in at a
  // class that cannot carry this one, or granted less than this class needs. An admin session
  // serves every class; an acl or a guest one serves its own alone.
  const RepeaterSession* get(const char* key, CredentialClass wanted, uint32_t nowMs);

  // Record a login. When the granted role falls short of the class the login was for, the
  // session is stored at the class it can carry - guest, which any accepted login satisfies -
  // rather than at the class that asked.
  //
  // `pathBytes`/`pathLen`/`hasPath` are the path the job that made this login was claimed with
  // (task p1.21-71), kept so that a job reusing the session can see that the claim's path has
  // changed. They have defaults - *no path* - so a caller that does not care passes nothing and
  // every job of such a caller is then a job whose path has not changed.
  //
  // `hasFirmwareLevel`/`firmwareLevel` are what that login's reply said of the firmware (task
  // p1.38-105), kept so that a job reusing the session is told what the job that opened it was.
  // A login **replaces** what the session held: a reply that carried no level leaves none.
  const RepeaterSession* put(const char* key, CredentialClass credentialClass, uint8_t permissions, uint32_t nowMs,
                             const uint8_t* pathBytes = nullptr, uint8_t pathLen = 0, bool hasPath = false,
                             bool hasFirmwareLevel = false, uint8_t firmwareLevel = 0);

  void invalidate(const char* key);
  void clear();

  size_t live(uint32_t nowMs) const;

  // The slots, for the console's `sessions`: the session in slot `i` when it is live, else
  // nullptr. Nothing in a session is a secret - a key, a class, a role byte, a time and the
  // firmware level its login was told.
  const RepeaterSession* slot(size_t i, uint32_t nowMs) const;

 private:
  int indexOf(const char* key) const;

  RepeaterSession sessions_[kMaxSessions];
  bool used_[kMaxSessions] = {};
};

}  // namespace mm
