#include <agent/JobRunner.h>

#include <cinttypes>
#include <cstdio>
#include <cstring>

#include <agent/CliReplies.h>
#include <agent/Iso8601.h>
#include <agent/JobResults.h>
#include <agent/Log.h>

namespace mm {

namespace {

// The scratch every job shares is the runner's own since task p1.5-15 (JobRunner::Scratch): one
// instance, statically allocated by the board as part of `jobs`, and no longer a translation
// unit's statics. The names below are the ones the buffers had as file statics - the host tests
// hold this file's text, and these names are in it - so each is the scratch's member under its
// old name, and nothing else in this file is a macro.
#define g_jobs (scratch_.jobs)
#define g_data (scratch_.data())
#define g_body (scratch_.body)
#define g_log (scratch_.log)
#define g_neighbours (scratch_.neighbours)
#define g_readings (scratch_.readings)
#define g_hops (scratch_.hops)
#define g_pathHops (scratch_.pathHops)
#define g_pathPtrs (scratch_.pathPtrs)
#define g_pathBytes (scratch_.pathBytes)
#define g_homeHops (scratch_.homeHops)
#define g_homePtrs (scratch_.homePtrs)
#define g_wayBack (scratch_.wayBack)
#define g_claimPath (scratch_.claimPath)
#define g_roundTrip (scratch_.roundTrip)
#define g_snapshot (scratch_.snapshot)
#define g_acl (scratch_.acl)
#define g_cliReply (scratch_.cliReply)
#define g_regionListing (scratch_.regionListing)
#define g_regionValue (scratch_.regionValue)
#define g_command (scratch_.command)
#define g_applyOutcome (scratch_.applyOutcome)
#define g_secretLine (scratch_.secretLine)
#define g_cliPrefix (scratch_.cliPrefix)
#define g_line (scratch_.line)
constexpr size_t kDataCap = JobRunner::kDataCap;
constexpr size_t kBodyCap = JobRunner::kBodyCap;
// How long a line that expects no reply is given to leave the radio before the next is queued:
// the region loader resolves a line's parent by indent against a stack, so order matters, and
// MeshCore's outbound queue is pumped by the loop this waits in.
constexpr uint32_t kLineSettleMs = 250;

int hexValue(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

// The claim's path hops as bytes, and the hash size they are written at (the hop hashes are hex,
// so their length says it). Returns the hop count, or 0 when the path cannot be read - which is
// also a known path of zero hops, a direct neighbour; `job.hasPath` tells the two apart.
uint8_t hopsToBytes(const char hops[][kMaxHopHexLen + 1], int count, uint8_t* out, size_t cap, uint8_t& hashSize) {
  hashSize = 0;
  if (count <= 0) return 0;
  const size_t width = std::strlen(hops[0]);
  if (width == 0 || width % 2 != 0 || width > 6) return 0;
  hashSize = static_cast<uint8_t>(width / 2);
  size_t n = 0;
  for (int i = 0; i < count; i++) {
    if (std::strlen(hops[i]) != width || n + hashSize > cap) return 0;
    for (size_t b = 0; b < hashSize; b++) {
      const int hi = hexValue(hops[i][b * 2]);
      const int lo = hexValue(hops[i][b * 2 + 1]);
      if (hi < 0 || lo < 0) return 0;
      out[n++] = static_cast<uint8_t>((hi << 4) | lo);
    }
  }
  return static_cast<uint8_t>(count);
}

uint8_t pathToBytes(const ClaimedJob& job, uint8_t* out, size_t cap, uint8_t& hashSize) {
  hashSize = 0;
  if (!job.hasPath || job.pathCount <= 0) return 0;
  return hopsToBytes(job.pathHops, job.pathCount, out, cap, hashSize);
}

// **The way home a claim named** (task p1.34-98), as bytes: `path.home`, in the order travelled.
// 0 with `hashSize` 0 is a claim that named none this firmware can read, and a claim that named
// an **empty** list is 0 with `job.hasPathHome` true - the way home of no hops, which a repeater
// stores as *direct*.
uint8_t homeToBytes(const ClaimedJob& job, uint8_t* out, size_t cap, uint8_t& hashSize) {
  hashSize = 0;
  if (!job.hasPathHome || job.pathHomeCount <= 0) return 0;
  return hopsToBytes(job.pathHomeHops, job.pathHomeCount, out, cap, hashSize);
}

// **The hops of a path, as a job's log names them** (task p1.34-99): `lead` and then the hashes as
// hex with a `/` between, in the order travelled - `direct via 89b8/6933`, ` way back 89b8/6933`.
// Lowercase, because every hop this firmware prints anywhere is lowercase hex and so is every hop
// of `pathUsed` and `path.home` on the wire.
//
// **A path of no hops appends nothing at all**, `lead` included: a pair with no repeater between
// has no hop to name, and `direct` is the whole of what there is to say about it - which is what
// every job's log said before this task and what a reader of an old one still reads. Nothing is
// written past `cap`, and a hop that would not fit stops the list where it is rather than being
// cut in half.
void appendHops(char* out, size_t cap, const char* lead, const char hops[][8], int count) {
  if (out == nullptr || cap == 0 || count <= 0) return;
  size_t n = std::strlen(out);
  const size_t leadLen = std::strlen(lead);
  if (n + leadLen + 1 >= cap) return;
  std::memcpy(out + n, lead, leadLen);
  n += leadLen;
  out[n] = '\0';
  for (int i = 0; i < count; i++) {
    const size_t len = std::strlen(hops[i]);
    if (n + len + (i > 0 ? 1u : 0u) + 1 > cap) return;
    if (i > 0) out[n++] = '/';
    std::memcpy(out + n, hops[i], len);
    n += len;
    out[n] = '\0';
  }
}

// The same, over a path held as MeshCore's own bytes: the encoded `path_len` byte - six bits of
// hop count, two of hop width - and the hashes behind it. This is the shape a way back told and a
// reply's own path are kept in (`IMesh::WayBack::path`, `MeshReply::home`).
void appendPathBytes(char* out, size_t cap, const char* lead, const uint8_t* path, uint8_t pathLen) {
  const int size = (pathLen >> 6) + 1;
  int count = pathLen & 63;
  if (path == nullptr || count <= 0) return;
  if (count > kMaxClaimPathHops) count = kMaxClaimPathHops;
  char hops[kMaxClaimPathHops][8];
  for (int i = 0; i < count; i++) toHexLower(&path[static_cast<size_t>(i) * size], static_cast<size_t>(size), hops[i]);
  appendHops(out, cap, lead, hops, count);
}

bool startsWithOk(const char* text) { return text != nullptr && text[0] == 'O' && text[1] == 'K'; }

bool sameKey(const char* a, const char* b) {
  if (a == nullptr || b == nullptr) return false;
  for (;; a++, b++) {
    const char x = (*a >= 'A' && *a <= 'F') ? static_cast<char>(*a - 'A' + 'a') : *a;
    const char y = (*b >= 'A' && *b <= 'F') ? static_cast<char>(*b - 'A' + 'a') : *b;
    if (x != y) return false;
    if (x == '\0') return true;
  }
}

}  // namespace

void JobRunner::begin(IMesh& mesh, IUplink& server, IPlatform& platform, void (*pump)()) {
  mesh_ = &mesh;
  server_ = &server;
  platform_ = &platform;
  clock_ = &platform.clock();
  pump_ = pump;
}

void JobRunner::setIdentity(const char* publicKeyHex) { publicKey_ = publicKeyHex; }

void JobRunner::randomBytes(uint8_t* out, size_t len) {
  for (size_t i = 0; i < len; i += 4) {
    const uint32_t r = platform_->random();
    for (size_t b = 0; b < 4 && i + b < len; b++) out[i + b] = static_cast<uint8_t>(r >> (8 * b));
  }
}

void JobRunner::idle(uint32_t ms) {
  const uint32_t deadline = millis() + ms;
  while (static_cast<int32_t>(millis() - deadline) < 0) {
    mesh_->loop();
    if (pump_ != nullptr) pump_();
    platform_->delayMs(1);
  }
}

bool JobRunner::leaseRanOut(const ClaimedJob& job) const {
  return leaseLapsed(job.leaseUntil, clock_->hasTime(), clock_->now());
}

uint32_t JobRunner::requestWaitMs(const ClaimedJob& job) const {
  // The per-hop timeout scaled by the hops (EXIT-NODES §7); a flood waits as a three-hop
  // request would, because nobody knows how far it went.
  const int hops = mesh_->hasPath() ? mesh_->pathHopCount() : 3;
  return static_cast<uint32_t>(job.perHopMs) * static_cast<uint32_t>(hops + 1);
}

uint32_t JobRunner::loginWaitMs(const ClaimedJob& job) const {
  const uint32_t request = requestWaitMs(job);
  const uint32_t login = static_cast<uint32_t>(job.loginMs);
  return login > request ? login : request;
}

bool JobRunner::spend(const ClaimedJob& job, Context& ctx, bool escape) {
  if (!escape && leaseRanOut(job)) return false;
  // A job this mesh answers without the air (IMesh::answersLocally, task p1.10-40) skips the gate
  // altogether: no wait, no `took` - so it is given no slot and takes none from the job after it -
  // and no transaction, because a transaction is an exchange with a repeater **over the mesh**
  // (EXIT-NODES §7) and this was not one. The lease above still holds, because a lease is the
  // server's claim on the repeater and says nothing about the air.
  if (mesh_->answersLocally()) return true;
  uint32_t wait = gate_.waitMs(millis());
  if (wait > 0) {
    // A budget of two a minute means most of a job is waiting. Never wait past the lease: the
    // server has moved the job on by then, and the air is better spent on the next one. The one
    // exception is the line that ends a region load, which goes out whatever the lease says.
    if (!escape && clock_->hasTime() && job.leaseUntil != 0 && clock_->now() + (wait + 999) / 1000 > job.leaseUntil) {
      g_log.add("the budget's next slot is past the lease");
      return false;
    }
    g_log.add("waiting %lu s for the airtime budget", static_cast<unsigned long>((wait + 999) / 1000));
    gate_.addWait(wait);
    idle(wait);
  }
  if (!escape && leaseRanOut(job)) return false;
  gate_.took(millis());
  ctx.transactions++;
  return true;
}

// ------------------------------------------------------------------ the tags this job sent

void JobRunner::Context::rememberTag(uint32_t tag) {
  if (tag == 0 || sentTag(tag)) return;
  sentTags[sentTagNext] = tag;
  sentTagNext = static_cast<uint8_t>((sentTagNext + 1) % kSentTagCap);
  if (sentTagCount < kSentTagCap) sentTagCount++;
}

bool JobRunner::Context::sentTag(uint32_t tag) const {
  if (tag == 0) return false;
  for (uint8_t i = 0; i < sentTagCount; i++) {
    if (sentTags[i] == tag) return true;
  }
  return false;
}

// ------------------------------------------------------------------ the way back (task p1.21-71)

// **A reply does not come back the way the request went, unless the repeater is told it.**
//
// A request goes out direct along the path the server holds. A repeater answers a direct request
// along the `out_path` it has stored for that client and **floods** the reply when it has none
// (examples/simple_repeater/MyMesh.cpp at a2921870: a login's reply 596-619 through
// `mesh::chooseReplyRoute`, a request's 684-697, a console reply 744-756), and it stores one only
// from a PATH packet the client sends it (`onPeerPathRecv`, 766-782). This firmware sent none, and
// with a path from the server nothing of ours is flooded for the repeater to answer with a path
// return either - so every reply to an exit node was a flood, repeated by every repeater that
// heard it, and a trace said nothing about the way a reply would take. On 22 November 2026 a
// trace of TwinOak Ebeltoft through Risskov read 7 to 12 dB on all six receptions
// (meshmaster.dk's job 40632) and a status read two minutes later had two logins unanswered
// (40633); Ebeltoft answered three requests in each of seven hours that morning and its
// `sentDirect` moved by five in all.
//
// So the repeater is told the way back before it is asked anything: `IMesh::tellTheWayBack()`,
// whose default tells none. It is **one packet inside the login's own slot** of the airtime
// budget and counts **no transaction** - EXIT-NODES §7 prices a login as one exchange and it
// stays one - and it is **not a command**, so nothing retries it and nothing awaits an answer to
// it. How to know the repeater took it is that the next reply came direct, which is what
// `noteReplyRoute` below reads and what every answered exchange of a job's log now says.
void JobRunner::tellTheWayBack(Context& ctx, const char* what) {
  // A send that floods is preceded by nothing: there is no path to tell a way back along, and
  // the reply to a flood comes home as a path return of the repeater's own anyway.
  if (!mesh_->hasPath()) return;
  // And a job this mesh answers without the air has no hops to clear and no reply to route
  // (IMesh::answersLocally, task p1.10-40).
  if (mesh_->answersLocally()) return;
  const char* why = ctx.wayBackOwed && ctx.wayBackWhy != nullptr ? ctx.wayBackWhy : "";
  ctx.wayBackOwed = false;
  ctx.wayBackWhy = nullptr;
  const IMesh::WayBack told = mesh_->tellTheWayBack();
  if (told.how == IMesh::WayBack::How::NotTold) {
    if (!ctx.wayBackNoted) {
      ctx.wayBackNoted = true;
      g_log.add("this mesh tells no way back: replies come home however the repeater chooses");
    }
    return;
  }
  if (told.how == IMesh::WayBack::How::Failed) {
    g_log.add("%s: the way back could not be sent", what);
    return;
  }
  ctx.waysBackTold++;
  // **What the result says this job told** (task p1.34-99): the path exactly as it went out and
  // which of the three it was, kept over the one the telling before it wrote - the last way back
  // told is the one the repeater holds, and that is what `pathHome` reports.
  ctx.hasWayBackTold = true;
  ctx.wayBackToldFrom = told.from;
  ctx.wayBackToldLen = told.pathLen;
  std::memcpy(ctx.wayBackToldPath, told.path, sizeof ctx.wayBackToldPath);
  // The relay of the *previous* way back, if one is still owed an answer: the mesh holds two
  // sends and a second way back takes the first one's slot (task p1.34-99).
  noteWayBackAir(ctx);
  ctx.wayBackAirPending = true;
  // **Remembered, by key and by path** (task p1.33-97): a job that makes no login has no login to
  // tell one before, so what owes one is this table - and a packet that left here is what writes
  // a row. The repeater keeps the path in flash with the entry, so nothing of this has to be told
  // twice while this exit node is up.
  if (ctx.job != nullptr) {
    // **The row holds what really went out** (task p1.34-98), which the mesh hands back: the way
    // out reversed, the own path of a flooded reply of this job, or the claim's `path.home`. So
    // the question the row answers is *has this repeater been told this way back*, and a claim
    // whose `home` changes is told again where one whose `home` is the same is not.
    waysBack_.note(ctx.job->repeaterKey, told.path, told.pathLen, true);
  }
  // One line, with the reason in it: the job's log is bounded and a second sentence costs a job
  // its earliest evidence (JobLog, and task p1.10-47's own note about this).
  //
  // **The hops by name since task p1.34-99**: `way back 89b8/6933 (flood), 1435 ms to clear`. A
  // count of hops said nothing about *which* repeaters were asked to carry a reply home, which is
  // the whole question job 83257 of 17 December could not be read for - so the count is gone and
  // the hops themselves are here, which is strictly more than the count ever was. A way back of no
  // hops - the empty path of a direct pair - has none to name and says so. The word in the
  // parentheses is `wayHomeName`'s, which is the very word the result's `pathHomeFrom` carries, so
  // the log and the result say the same thing in the same language.
  char hops[96] = {0};
  appendPathBytes(hops, sizeof hops, "", told.path, told.pathLen);
  g_log.add("way back%s %s (%s%s), %lu ms to clear", why, hops[0] != '\0' ? hops : "no hops",
            wayHomeName(told.from),
            told.narrowHomeIgnored ? "; the way home is 1 byte a hop, so the way out reversed went instead (D-33)"
                                   : "",
            static_cast<unsigned long>(told.clearMs));
  // The hops have to be clear before the send that follows it, or the two race each other at the
  // first repeater. The figure is the mesh's own, from the packet's airtime and the delay a hop
  // adds; it is inside the slot this transaction already holds.
  if (told.clearMs > 0) idle(told.clearMs);
}

void JobRunner::tellTheWayBackIfOwed(Context& ctx, const char* what) {
  if (!ctx.wayBackOwed) return;
  tellTheWayBack(ctx, what);
}

// ------------------------------------- what the air heard of a send (task p1.34-99)
//
// **An exit node hears its own first hop relay a packet**, because that hop's radio is the one it
// is in earshot of. `IMesh::relayHeard` is the mesh's answer about one send - whether its hash was
// held at all, whether a frame carrying it came back, and how long after - and the window is this
// file's: the wait the send was given, or `kWayBackRelayWindowMs` for a way back, which awaits
// nothing.
//
// It is **evidence and nothing else**. Nothing here waits, retries or fails on it, and a mesh that
// says `listened` false - a flood, a pair of no hops, a host's mesh, the Walter's link - moves no
// count and adds no word to the log, so such a job reads exactly as it did before this task.

void JobRunner::noteAir(Context& ctx, IMesh::AirSend which, uint32_t windowMs, bool answered, char* shape,
                        size_t cap) {
  const IMesh::RelayHeard heard = mesh_->relayHeard(which);
  if (!heard.listened) return;
  const bool inTime = heard.heard && heard.afterMs <= windowMs;
  ctx.air.sent++;
  ctx.air.asked++;
  if (answered) ctx.air.answered++;
  if (inTime) ctx.air.relayHeard++;
  // The clause the job's log carries, inside the same parentheses as the hops: `(direct via 6933,
  // relayed)` or `(direct via 6933, relay not heard)`.
  if (shape == nullptr) return;
  const size_t n = std::strlen(shape);
  const char* clause = inTime ? ", relayed" : ", relay not heard";
  if (n + std::strlen(clause) + 1 > cap) return;
  std::snprintf(shape + n, cap - n, "%s", clause);
}

void JobRunner::noteWayBackAir(Context& ctx) {
  if (!ctx.wayBackAirPending) return;
  ctx.wayBackAirPending = false;
  const IMesh::RelayHeard heard = mesh_->relayHeard(IMesh::AirSend::WayBack);
  if (!heard.listened) return;
  // A way back is a packet sent direct through a hop, so it counts in `sent`; it is **not** one of
  // `asked`, because nothing answers a way back and nothing waits for one (IMesh::tellTheWayBack).
  ctx.air.sent++;
  if (heard.heard && heard.afterMs <= kWayBackRelayWindowMs) ctx.air.relayHeard++;
}

void JobRunner::noteReplyRoute(Context& ctx, const char* shape, char* how, size_t cap) {
  const ReplyRoute route = mesh_->reply().route;
  std::snprintf(how, cap, "%s, reply %s", shape, replyRouteName(route));
  // **And the hops it came home through** (task p1.34-99): `reply flooded via 89b8/6933`. A
  // flooded reply arrives with the hops that forwarded it on its own path, appended one at a time
  // in the order travelled; a direct one has had each hop take itself off the front and names
  // none, so only a flood has anything to add here. The hops are evidence for a reader of the
  // job's page: they are the way this reply really came home, beside the way the request went out
  // which the same line already says. What a way back is told along is still `wayHome()`'s and
  // task p1.34-98's - this names a path and tells nobody about it.
  appendPathBytes(how, cap, " via ", mesh_->reply().home, mesh_->reply().homeLen);
  if (route != ReplyRoute::Flood) return;
  // **And this repeater holds no way back of ours after all** (task p1.33-97): a repeater answers
  // a direct request along the `out_path` it holds and floods when it holds none, so a flooded
  // reply unsays what the table believed - the packet was lost, or the entry was not there when it
  // arrived. The row goes, so the **next** job to this repeater owes one too, and not only the
  // next send of this one.
  if (ctx.job != nullptr) waysBack_.forget(ctx.job->repeaterKey);
  // Nothing to tell a way back along, and nothing to tell: a flooded send whose reply taught no
  // path leaves this job with no hops to name.
  if (!mesh_->hasPath()) return;
  // **One more telling, and exactly one.** A way back told twice is the same way back, and a
  // repeater that ignored two will ignore three; what bounds this is the job and not a count of
  // tries. The two cases it covers:
  //
  //   - a way back **was** told and the reply came home flooded all the same. Either the repeater
  //     did not hold this exit node's key when the packet arrived - a guest's very first login is
  //     what writes that entry, and a PATH packet from a key the access list does not hold is
  //     dropped before it is decrypted (`searchPeersByHash`,
  //     examples/simple_repeater/MyMesh.cpp 626-634 at the pin) - or the packet was lost on the
  //     air. The login that came back wrote the entry, so the second telling lands;
  //   - **a path a flood taught**: a discover, or a login with no path from the server. The reply
  //     came back as a path return and this job now holds hops it never had when it sent; the way
  //     back goes before its next direct send.
  if (ctx.wayBackRetold) return;
  ctx.wayBackRetold = true;
  ctx.wayBackOwed = true;
  ctx.wayBackWhy = ctx.waysBackTold > 0 ? " again (the reply came flooded)" : " along the path a flood taught";
}

// ------------------------------------------------------------------ the login

// **Only a login reply answers a login** (task p1.10-47; meshmaster.dk's task p4.32-186 is the
// server's half, which protects an exit node nobody has flashed).
//
// A login reply starts with the **repeater's** clock and carries no tag of ours: `handleLoginReq`
// writes `getCurrentTimeUnique()` into the four bytes `handleRequest` reflects the sender's
// timestamp into (examples/simple_repeater/MyMesh.cpp at a2921870, lines 133-135 against 214). So
// a login is awaited with tag 0 - *the next response from this peer* - and until this task
// whatever came next was taken as the login's answer. On a job whose request had just timed out,
// what comes next is that **request's late reply**. meshmaster.dk, 12 November 2026: every one of
// the ten times an active ACL association was parked as *the ACL entry is gone* has this log
// (jobs 24142, 21783, 8293, 19065), and in 24142 the same key had been answered *logged in as
// read-write* three minutes before:
//
//     session reused (acl, read-write, 147 s old);
//     neighbours page at 0 try 1: no reply (direct);
//     no reply on a reused session: logging in again once;
//     login (acl) try 1: refused
//
// So a response that is not a login reply no longer ends the wait: it is dropped, the job's log
// says a reply to something else arrived, and the wait goes on to its end. Then it is *no reply* -
// which is what stock firmware answers a login it will not take anyway - and the second try
// follows as for any silence. Two tests of what a login reply is, and the first is the one a
// parse cannot make:
//
//   - **a tag this job sent** (`Context::sentTag`): a response carrying one is that request's
//     reply, whatever it parses as. A neighbour page of a repeater with no neighbours is
//     `total(i16)` and `returned(i16)`, four zero bytes, zero-padded to the cipher block by
//     `Utils::encrypt` - and `parseLoginReply` reads a first byte of zero as *login ok*, the
//     fourth as the permissions and the ninth as the firmware level, so that page arrives as
//     *logged in as guest, firmware level 0*. A status reply can do the same: its first field is
//     the battery in millivolts, little-endian, so one reading in 256 (4096 mV, 3840 mV) has a
//     low byte of zero, and the two bytes after it are the transmit queue length, whose high
//     byte is the role - guest on any queue below 256;
//   - **bytes that are not a login reply at all**: another kind (a trace, a CLI text) or a
//     response `parseLoginReply` does not know.
//
// Here, in the library, and not only in `AgentMesh`: the Walter has its own `IMesh`, and the rule
// has to hold with one that hands every response through. Nothing is lost by dropping these,
// because **nothing of MeshCore at the pin refuses a login**: `handleLoginReq` answers
// RESP_SERVER_LOGIN_OK or `return 0`, and so do `simple_room_server` and `simple_sensor`. The
// companion's `PUSH_CODE_LOGIN_FAIL` (examples/companion_radio/MyMesh.cpp:703-708) is emitted for
// exactly the response this drops - which is the .NET agent's half of the same bug.
bool JobRunner::awaitLoginReply(const ClaimedJob& job, Context& ctx, const char* what, LoginReply& out) {
  // A bound on the drops of one wait, not on the wait itself: eight late replies while one login
  // is awaited is a repeater talking about something else, and the login was not answered.
  constexpr int kDropsPerWait = 8;
  const uint32_t deadline = millis() + loginWaitMs(job);
  for (int dropped = 0; dropped < kDropsPerWait; dropped++) {
    const int32_t left = static_cast<int32_t>(deadline - millis());
    if (left <= 0) return false;
    if (!mesh_->awaitReply(0, static_cast<uint32_t>(left), pump_)) return false;
    const MeshReply& reply = mesh_->reply();
    const bool ours = reply.kind == MeshReply::Kind::Response && ctx.sentTag(reply.tag);
    if (!ours && reply.kind == MeshReply::Kind::Response && parseLoginReply(reply.data, reply.len, out)) {
      // This reply, and nothing else that arrived in this wait, is the login's: so these four
      // bytes, and no others, are the repeater's own clock (meshmaster.dk's task p4.37-210).
      noteRepeaterClock(job, ctx, what, reply.tag);
      // **This repeater has answered something of this job's**, at whatever tier the login was
      // answered: it is what makes a silence to a console line afterwards worth the line that ends
      // a region load, rather than three transactions into the silence of a board off the air
      // (task p1.33-96).
      ctx.heardFromTheRepeater = true;
      return true;
    }
    if (ours) {
      g_log.add("%s: the late reply to a request this job sent arrived instead; dropped, and the login's wait goes "
                "on (task p1.10-47)",
                what);
      LOG_I("jobs: job %lld: %s: a late reply to one of this job's own requests was dropped", job.id, what);
    } else {
      g_log.add("%s: a reply that is not a login reply arrived instead; dropped, and the login's wait goes on "
                "(task p1.10-47)",
                what);
      LOG_I("jobs: job %lld: %s: a reply that is not a login reply was dropped", job.id, what);
    }
  }
  return false;
}

// **The clock a login showed, kept** (meshmaster.dk's task p4.37-210, EXIT-NODES §7 *What a
// login reply says besides yes*). `handleLoginReq` writes `getRTCClock()->getCurrentTimeUnique()`
// into the four bytes every response begins with, so a login reply's `tag` - the one field of a
// reply this firmware has always read and always thrown away - is the repeater's own clock in
// Unix seconds. It costs no request and no airtime, and it is the only reading there is of a
// repeater whose battery-backed clock started again from an old date after a power loss.
//
// **Two numbers, no arithmetic here**: the repeater's as the reply gave it, and this board's own
// at that moment, which the server subtracts one from the other and stores. The log says the
// difference because a bench reads the log, and that sentence is no part of the result.
//
// The two refusals are for want of a number and not by policy:
//
//   - a job the mesh **answers without the air** (IMesh::answersLocally, task p1.10-40) logs in
//     to a door at this end, which answers the login itself: the four bytes are the door's and
//     the repeater behind it was never asked what time it thinks it is;
//   - a board whose own clock is **not set** has no second number to put beside the first, and
//     one of the pair alone is a 400 on the result (API §3).
//
// A job that made no login of its own - a reused session, a `trace`, a job nothing was sent for -
// never reaches here, which is the third absence and needs no test of its own.
// **It says nothing in the job's log**, which is the one decision here that is not the spec's.
// That log is 2 048 bytes and whole entries fall off the front of it when it fills (JobLog), and
// a long job - a 34-line `config.read`, an `acl.set` confirmed by a blank login - spends the
// whole of it on what it did. A line per answered login would push that evidence out to say
// again what the result already carries as two numbers, which is the one place the server reads
// it. So the reading goes to the **console**, where a bench reads it, and the job's log is left
// exactly as long as it was.
void JobRunner::noteRepeaterClock(const ClaimedJob& job, Context& ctx, const char* what, uint32_t fromReply) {
  if (mesh_->answersLocally()) {
    // Every job of a unit's own repeater does this, so it is debug and not info.
    LOG_D("jobs: job %lld: %s: the door at this end answered it, so there is no repeater's clock to report", job.id,
          what);
    return;
  }
  // The pair is a measurement of the repeater's clock against this board's, and the server shows
  // the difference as the repeater's. A time kept across a reset and not yet checked against the
  // network is no more to hold a reading against than no time is (task p1.39-108).
  if (!clock_->fromNetwork()) {
    LOG_I("jobs: job %lld: %s: this board's own clock is not set from the network (%s), so the repeater's clock is "
          "not reported",
          job.id, what, clock_->sourceName());
    return;
  }
  ctx.hasRepeaterClock = true;
  ctx.repeaterClockS = fromReply;
  ctx.agentClockS = clock_->now();
  // The difference is the console's, for a bench; the result carries the two numbers and nothing
  // worked out from them.
  const long long difference = static_cast<long long>(ctx.repeaterClockS) - static_cast<long long>(ctx.agentClockS);
  LOG_I("jobs: job %lld: %s: the repeater's clock says %lu and ours %lu, which is %lld s %s; both go in the result",
        job.id, what, static_cast<unsigned long>(ctx.repeaterClockS), static_cast<unsigned long>(ctx.agentClockS),
        difference < 0 ? -difference : difference, difference < 0 ? "behind" : "ahead");
}

const char* JobRunner::loginMaterial(const ClaimedJob& job) {
  // Which material a class logs in with - the password, the blank login of `acl`, `none` and the
  // guest door, or nothing at all at `admin` - is agent/LoginSequence.h's decision, on a host, so
  // that every branch of it is walked natively (test/test_rotation_probe) rather than held on
  // this file's text. This puts its one line into the job's log, and no log line ever takes the
  // value as an argument.
  //
  // The door is **part of the question** (task p1.10-41): a job this mesh answers without the air
  // is answered at admin by the board at the other end of the seam, whatever the login carried,
  // so the material is the empty string at every class and a job for a unit's own repeater needs
  // no stored password. Asked here, where the material is chosen, and not after it: the answer at
  // `admin` with no password is otherwise `nullptr`, and `ensureSession` refuses the job on it.
  char note[kLoginNoteCap] = {0};
  const char* material = loginMaterialFor(job, mesh_->answersLocally(), note, sizeof note);
  if (note[0] != '\0') g_log.add("%s", note);
  return material;
}

JobRunner::LoginResult JobRunner::loginOnce(const ClaimedJob& job, Context& ctx, const char* material,
                                            const char* what) {
  if (!spend(job, ctx)) return LoginResult::Timeout;
  // **The way back, before the login** (task p1.21-71): the login's own reply then takes it, and
  // a path that changed is told before anything has to come back along the old one.
  //
  // **Once a job, and not before each try** (task p1.38-105). Until that task every try of a
  // login was preceded by one, so jobs 89130 to 89132 of 20 December 2026 were each *the way back
  // and a login, twice*: four packets where two asked anything. A way back told twice is the same
  // way back, nothing answers one and nothing waits for one, so the first try's telling is the
  // job's - and what brings another is evidence and never a count of tries: a reply that came
  // home flooded all the same (`noteReplyRoute`, once a job), or one that could not be sent at
  // all, which told nobody anything.
  //
  // **A login that floods is preceded by nothing**, at any try: there is no path to tell a way
  // back along, and the reply to a flood comes home as a path return of the repeater's own. When
  // that reply teaches this job hops it did not have, `noteReplyRoute` owes one before the job's
  // next direct send, as it always did.
  if (ctx.waysBackTold == 0 || ctx.wayBackOwed) tellTheWayBack(ctx, what);
  const uint32_t started = millis();
  uint32_t tag = 0;
  const FloodMode mode = scopeTheNextSend();
  const SendResult sent = mesh_->sendLogin(material, tag);
  noteSend(sent, mode);
  if (sent == SendResult::Failed) {
    g_log.add("%s: the packet could not be built", what);
    return LoginResult::Failed;
  }
  char shape[96];
  describeSend(sent, mode, shape, sizeof shape);
  // Only a login reply ends this wait (task p1.10-47, awaitLoginReply above): a late reply to
  // something else is dropped and the wait goes on, so what comes back here is a login reply or
  // the silence that is all a login can be refused with.
  LoginReply login;
  const bool answered = awaitLoginReply(job, ctx, what, login);
  // **What the air heard of this login and of the way back before it** (task p1.34-99), now that
  // the wait that is their window has ended. It appends the relay's own word to `shape`, so both
  // lines below carry it.
  noteAir(ctx, IMesh::AirSend::Command, loginWaitMs(job), answered, shape, sizeof shape);
  noteWayBackAir(ctx);
  if (!answered) {
    // Stock firmware answers a login it will not take with **silence** (`handleLoginReq`
    // returns 0): a key its ACL does not hold on a blank login, a password that is neither of
    // its two on a password login. It cannot be told from a repeater that is off the air.
    g_log.add("%s: no reply (%s)", what, shape);
    return LoginResult::NoReply;
  }
  // How the reply came home, beside how the request went out (task p1.21-71).
  char came[160];
  noteReplyRoute(ctx, shape, came, sizeof came);
  flood_.answered();
  if (!ctx.hasRtt) {
    ctx.hasRtt = true;
    ctx.rttMs = static_cast<int>(millis() - started);
  }
  const uint8_t permissions = login.hasAclPermissions ? login.aclPermissions : login.role();
  // The session keeps the level this reply told (task p1.38-105), for the job that reuses it.
  const RepeaterSession* stored =
      sessions_.put(job.repeaterKey, job.credentialClass, permissions, millis(), g_claimPath, ctx.claimPathLen,
                    ctx.hasClaimPath, login.hasFirmwareLevel, login.firmwareLevel);
  const uint8_t granted = stored != nullptr ? stored->role() : login.role();
  char level[24] = {0};
  if (login.hasFirmwareLevel) {
    std::snprintf(level, sizeof level, ", firmware level %u", static_cast<unsigned>(login.firmwareLevel));
    // Kept for the owner-info request, which no repeater below kOwnerInfoVerLevel knows (task
    // p4.30-181). Set whatever the login came to: a reply answered below the class the job asked
    // for still told us the level, and the job that follows it on the same repeater may use it.
    ctx.hasFirmwareLevel = true;
    ctx.firmwareLevel = login.firmwareLevel;
    ctx.levelIsTheSessions = false;  // read by this job's own login now, and the result may say so
  } else if (ctx.levelIsTheSessions) {
    // A login of this job's own answered with no level, over a session that had one (task
    // p1.38-105): the session it replaces is gone and its level with it, so this job is back to
    // not having been told.
    ctx.hasFirmwareLevel = false;
    ctx.firmwareLevel = 0;
    ctx.levelIsTheSessions = false;
  }
  if (stored == nullptr || !stored->satisfies(job.credentialClass)) {
    // **Guest is enough to read with** (meshmaster.dk's task p4.30-180, EXIT-NODES §7). The
    // answer is still the evidence it was - an `acl` login answered at guest says the entry our
    // grant wrote is gone or demoted, and the result carries the tier so the server reads it
    // exactly as it reads the `unauthorized` - but `handleRequest` checks no permission at all
    // for the status request ("guests can also access this now") or for the neighbour request, so
    // the read the job was created for is still there to be made. AAR_LH, 10 November 2026: two
    // *Read the neighbours* of a repeater whose pair was still being proved were lost at this
    // line to a request the firmware would have answered. `telemetry` is not one of the two: a
    // guest sender gets `perm_mask = 0x00` and the base channels only, and a read that dropped
    // the sensors would look like the sensors had gone.
    if (stored != nullptr && guestIsEnough(job.type, job.credentialClass, granted)) {
      ctx.hasSession = true;
      ctx.sessionRole = granted;
      ctx.sessionWasFresh = true;
      ctx.ranBelowClass = true;
      ctx.ranBelowClassRole = granted;
      g_log.add("%s: logged in as %s, below the %s this job asked for%s: the ACL entry of this exit node's key is "
                "gone or demoted, and the result says so - but this firmware answers a %s request to any login, so "
                "the read runs at %s (task p4.30-180)",
                what, permissionName(granted), permissionName(roleNeededFor(job.credentialClass)), level, job.type,
                permissionName(granted));
      return LoginResult::Ok;
    }
    // A login judged against the class it was for, the moment it comes back (task p3.5-41):
    // answered below what the job needs is the refusal it is, and the level travels in the
    // result so the server can tell a demoted entry from one that is gone (task p4.1-60).
    ctx.grantedBelowClass = true;
    ctx.grantedRole = granted;
    const char* with = job.credentialClass == CredentialClass::Admin   ? "admin password"
                       : job.credentialClass == CredentialClass::Guest ? "guest password"
                                                                       : "login from this exit node's own key";
    g_log.add("logged in as %s, but this job needs %s: the repeater accepted the %s at a lower level than %s%s",
              permissionName(granted), permissionName(roleNeededFor(job.credentialClass)), with,
              permissionName(roleNeededFor(job.credentialClass)), level);
    return LoginResult::Refused;
  }
  ctx.hasSession = true;
  ctx.sessionRole = granted;
  ctx.sessionWasFresh = true;
  g_log.add("%s: logged in as %s%s%s (%s)", what, permissionName(granted), level, login.legacy ? " (a legacy reply)" : "",
            came);
  return LoginResult::Ok;
}

// Where a failed job failed, as the result reports it (meshmaster.dk's task p4.17-136): the two
// words of `JobFailedAt` over the stage the job reached, and nothing at all for the three cases
// the server reads without one.
//
//   ok                      the field is for a failure
//   CredentialClass::None   a trace logs in to nobody, so there is no step to name
//   Stage::None             nothing was asked of the repeater: a type this mesh declines, a
//                           claim whose lease had run out, a class with no material. Naming a
//                           login that never went out would tell the owner's page that a stored
//                           password is suspect on the strength of a packet nobody sent
//
// What is left is the distinction the field exists for: `unreachable` after a login nobody
// answered is a password worth doubting, and `unreachable` after a request lost twice on an
// answered login is not.
const char* JobRunner::failedAtOf(const ClaimedJob& job, const Context& ctx, Outcome outcome) {
  if (outcome == Outcome::Ok) return nullptr;
  if (job.credentialClass == CredentialClass::None) return nullptr;
  switch (ctx.stage) {
    case Context::Stage::Login: return kFailedAtLogin;
    case Context::Stage::Request: return kFailedAtRequest;
    case Context::Stage::None: break;
  }
  return nullptr;
}

// The login sequence's exchange over this runner (agent/LoginSequence.h): a login with the job's
// material is loginOnce(), the blank login between the tries is probeReachable(), and the log is
// the job's. The sequence decides what a silence means; this puts each login on the air once.
class JobRunner::LoginOnTheAir : public LoginExchange {
 public:
  LoginOnTheAir(JobRunner& runner, const ClaimedJob& job, Context& ctx, const char* material)
      : runner_(runner), job_(job), ctx_(ctx), material_(material) {}

  LoginTry login(int attempt) override {
    // **Which try of how many** (task p1.38-105), in the words a request and a line say theirs.
    char what[48];
    std::snprintf(what, sizeof what, "login (%s) try %d of %d", credentialClassName(job_.credentialClass), attempt,
                  kMaxTries);
    return runner_.loginOnce(job_, ctx_, material_, what);
  }

  ProbeAnswer probe(uint8_t& role) override {
    if (!runner_.probeReachable(job_, ctx_)) return ProbeAnswer::NoReply;
    role = ctx_.probeAnsweredRole;
    return ProbeAnswer::Answered;
  }

  void log(const char* line) override { runner_.scratch_.log.add("%s", line); }

 private:
  JobRunner& runner_;
  const ClaimedJob& job_;
  Context& ctx_;
  const char* material_;
};

Outcome JobRunner::ensureSession(const ClaimedJob& job, Context& ctx) {
  if (job.credentialClass == CredentialClass::None) return Outcome::Ok;  // a trace asks nobody

  // **A job on the access list logs in to nobody** (task p1.33-97; meshmaster.dk's task
  // p4.64-296). A repeater answers a status, a telemetry or a neighbour request from **any** key
  // its access list holds with no login at all, and runs a console line for a key at **admin**
  // with none (`handleRequest` and `onPeerDataRecv`, examples/simple_repeater/MyMesh.cpp at
  // a2921870): so for a pair whose granted level meets the job's need the login every probe used
  // to pay was airtime for nothing. The server says the word, to an exit node whose heartbeat
  // says `accessList` and to no other; this is where it is obeyed.
  //
  // No session is opened and **none is reused**: a session this job did not make would make the
  // result's `login: none` a lie, and the cache is where the next job that does log in looks.
  // `ctx.hasSession` stays false, which is what keeps the retry's re-login out of `exchange` and
  // the restore out of `restoreAcl` - nothing was raised, so nothing is put back.
  if (job.loginNone) {
    // Set before the level is weighed, because it is true either way: **no login was made**. A
    // claim refused here carries `login: none` into its result for exactly that reason - the
    // server may not read the missing `loggedInAs` of such a result as a login that fell short,
    // and the one word that says so is this one (meshmaster.dk's `AccessListJobs`).
    ctx.noLogin = true;
    if (!entryMeetsTheNeed(job, publicKey_)) {
      // The server said a word this pair cannot keep: nothing goes on the air, and `ctx.stage`
      // stays `None` so the result names no step it failed at.
      g_log.add("the claim says this job logs in to nobody, but a '%s' needs level %u on the repeater's access list "
                "and this claim carries %d%s: nothing is sent (task p1.33-97)",
                job.type, static_cast<unsigned>(levelNeededOnTheEntry(job.type)),
                job.hasAclLevel ? job.aclLevel : -1,
                // The one type whose payload is part of the question (task p1.36-102): of the
                // `setperm` lines only the removal of this exit node's own key may go with no
                // login, because only that one runs nothing when it is sent a second time.
                std::strcmp(job.type, "acl.set") == 0
                    ? ", and of the setperm lines only the removal of this exit node's own key may be sent with none"
                    : "");
      LOG_W("jobs: job %lld %s: the claim says login none at a level below what the type needs; nothing was sent",
            job.id, job.type);
      return Outcome::Unauthorized;
    }
    ctx.noLogin = true;
    // The level the entry is granted at, which is what a console line is judged against here:
    // `adminSession` asks for admin and the claim has just said the access list holds this key
    // there. No session is stored for it - `hasSession` is what says a login was made.
    ctx.sessionRole = static_cast<uint8_t>(job.aclLevel & kPermRoleMask);
    // **And the repeater's firmware level, where the claim says it** (task p1.36-103;
    // meshmaster.dk's task p4.66-301). `ctx.firmwareLevel` is otherwise filled from this job's own
    // login reply, which a `none` job has not got - so its console lines went bare, unprotected on
    // exactly the paths such a claim is written for. The claim carries the level the repeater's
    // last answered login told the server, and a job that makes no login takes it **for what a
    // login would have told it**; `nextCliPrefix` weighs it exactly as it weighs a login's.
    //
    // Only here, and so only for a job that makes no login: a job that logs in takes its own
    // login's answer, which is the level of the firmware *now*.
    if (job.hasFirmwareLevel) {
      ctx.hasFirmwareLevel = true;
      ctx.firmwareLevel = job.firmwareLevel;
    }
    // **The way back, when it is owed** (task p1.33-97): before the first send to this repeater
    // along this path since this exit node started. A login is no longer there to hang it on, and
    // a reply the repeater cannot address is flooded by every repeater that hears it.
    //
    // **And after three jobs in a row to this repeater in which nothing was heard** (task
    // p1.36-102). A repeater that restarts answers along the path it last wrote to flash and
    // nothing else would tell this board: the entry comes back from `ClientACL::load` with its
    // `out_path`, so this table's belief stays true-looking while every send goes into a silence.
    // Three jobs is the evidence: two silent jobs in a row are 73 in 100 on Brædstrup's path and
    // say nothing, three are 64 in 100 and are still the cheapest thing left to try.
    if (!waysBack_.holds(job.repeaterKey, g_wayBack, ctx.wayBackLen, ctx.hasWayBack)) {
      ctx.wayBackOwed = true;
      ctx.wayBackWhy = " (the first send to this repeater along this path)";
    } else if (waysBack_.owedAfterSilentJobs(job.repeaterKey)) {
      ctx.wayBackOwed = true;
      ctx.wayBackWhy = " again (three jobs in a row to this repeater heard nothing)";
    }
    g_log.add("no login (%s %s, on the access list): the repeater answers this job's own packet, so it is the first "
              "thing on the air (task p1.33-97)",
              credentialClassName(job.credentialClass), permissionName(ctx.sessionRole));
    return Outcome::Ok;
  }

  // From here the job is at its login, whichever way it gets one: a failure before anything is
  // requested is a failure at the login, and the result says so (task p1.7-28). A session reused
  // counts - a login was answered, earlier, and that is what this job stands on.
  ctx.stage = Context::Stage::Login;
  const uint32_t now = millis();
  if (const RepeaterSession* live = sessions_.get(job.repeaterKey, job.credentialClass, now)) {
    ctx.hasSession = true;
    ctx.sessionRole = live->role();
    ctx.sessionWasFresh = false;
    // **And the firmware level that session's login was told is this job's** (task p1.38-105).
    // A job on a reused session makes no login of its own, so until this task it had not been told
    // one and its console lines went bare - on exactly the path where a reply arrives late enough
    // to be taken for the next line's. `nextCliPrefix` and the owner-info request weigh it as they
    // weigh a login's answer; the **result** still says a level only where a login of this job's
    // own carried one (`levelIsTheSessions`), because the server reads that member as fresh
    // evidence of a login and this job made none.
    char level[24] = {0};
    if (live->hasFirmwareLevel) {
      ctx.hasFirmwareLevel = true;
      ctx.firmwareLevel = live->firmwareLevel;
      ctx.levelIsTheSessions = true;
      std::snprintf(level, sizeof level, ", firmware level %u", static_cast<unsigned>(live->firmwareLevel));
    }
    g_log.add("session reused (%s, %s, %lu s old%s)", credentialClassName(live->credentialClass), live->tier(),
              static_cast<unsigned long>((now - live->loggedInAtMs) / 1000), level);
    // **A reused session whose path has changed** (task p1.21-71). The way back the repeater
    // holds was told from the path the session was opened along; this claim names another, so a
    // reply along the old one would come back by hops this job is not using. It is told again
    // before the job's first send, and nothing is told when the path is the one it was.
    const bool pathMoved = !live->samePathAs(g_claimPath, ctx.claimPathLen, ctx.hasClaimPath);
    // **And a claim whose way home moved** (task p1.34-98). The path is what the session was
    // opened along; `path.home` is what the repeater was told to answer **back** along, and a
    // claim that names another one owes a telling of its own. The question goes to the table of
    // ways back told, which holds what really went out - and it is asked **only** of a claim that
    // names a way home at all, so a claim of today's shape reads exactly as it read before this
    // task.
    const bool homeMoved =
        job.hasPathHome && !waysBack_.holds(job.repeaterKey, g_wayBack, ctx.wayBackLen, ctx.hasWayBack);
    if (pathMoved || homeMoved) {
      ctx.wayBackOwed = true;
      ctx.wayBackWhy = pathMoved ? " again (the claim's path changed)" : " again (the claim's way home changed)";
    }
    return Outcome::Ok;
  }

  const char* material = loginMaterial(job);
  if (material == nullptr) return Outcome::Unauthorized;

  // The three tries (task p1.38-105; two until then), and on the one path that needs it the blank
  // login after the first of them (task p1.3-13): a job carrying the `new` candidate of an
  // unverified rotation. The policy is agent/LoginSequence.h's, on a host; this puts its logins
  // on the air.
  const bool probes = probesBetweenTries(job.credentialCandidate, material);
  LoginOnTheAir exchange(*this, job, ctx, material);
  // The tries and the probe among them are **one** flooded transaction: the first flood of it is
  // scoped, the ones after it unscoped while `flood.unscoped` is `retry`, and one of the three
  // counts moves when it ends (agent/FloodScope.h).
  const FloodTransaction transaction(flood_);
  const LoginVerdict verdict = loginSequence(exchange, probes);
  // **The blank login at admin, answered below admin** (task p1.33-97): the server left this
  // claim no password because the access list grants this key admin, so the answer is the
  // entry's own level - and a level below admin says the grant is gone or demoted. That is what
  // `loggedInAs` carries, exactly as the `afterSilence` login's answer does; the data the result
  // already carries says the same thing in its own words.
  if (verdict.outcome == Outcome::Unauthorized && ctx.grantedBelowClass && blankLoginAtAdmin(job)) {
    ctx.loggedInAs = permissionName(ctx.grantedRole);
  }
  if (verdict.silentAfterReachable) {
    ctx.silentAfterReachable = true;
    LOG_W("jobs: job %lld: the repeater answered a blank login at %s and then said nothing to the new candidate; "
          "reported unauthorized (silentAfterReachable)",
          job.id, probeAnsweredAs(verdict));
  }
  return verdict.outcome;
}

bool JobRunner::probeReachable(const ClaimedJob& job, Context& ctx) {
  ctx.probeAnsweredRole = 0;
  if (!spend(job, ctx)) {
    g_log.add("reachability probe (blank login): not sent, the lease ran out");
    return false;
  }
  tellTheWayBackIfOwed(ctx, "reachability probe (blank login)");
  uint32_t tag = 0;
  const FloodMode mode = scopeTheNextSend();
  const SendResult sent = mesh_->sendLogin("", tag);
  noteSend(sent, mode);
  if (sent == SendResult::Failed) {
    g_log.add("reachability probe (blank login): the packet could not be built");
    return false;
  }
  char how[96];
  describeSend(sent, mode, how, sizeof how);
  // The same rule as every other login of this file (task p1.10-47): a response that is not a
  // login reply is dropped and the wait goes on, so this probe is answered or silent and never
  // *refused* - the word would have made a late reply to something else into evidence about a
  // password, which is the reading task p4.7-95's silence-after-a-reachable-probe stands on.
  LoginReply login;
  const bool heard = awaitLoginReply(job, ctx, "reachability probe (blank login)", login);
  noteAir(ctx, IMesh::AirSend::Command, loginWaitMs(job), heard, how, sizeof how);
  noteWayBackAir(ctx);
  if (!heard) {
    g_log.add("reachability probe (blank login): no reply (%s)", how);
    g_log.add("the blank login was not answered either: nothing is known about the password - the repeater is off "
              "the air, or it has a guest password set and no entry for this exit node's key (task p4.7-95)");
    LOG_I("jobs: job %lld: reachability probe (blank login): no reply; nothing is known about the password", job.id);
    return false;
  }
  flood_.answered();
  // No session is stored from this reply, whatever it says: the next job is a candidate job and
  // logs in afresh, and a session another login opened would make its verdict a lie.
  const uint8_t permissions = login.hasAclPermissions ? login.aclPermissions : login.role();
  ctx.probeAnsweredRole = static_cast<uint8_t>(permissions & kPermRoleMask);
  const char* tier = permissionName(ctx.probeAnsweredRole);
  char came[160];
  noteReplyRoute(ctx, how, came, sizeof came);
  g_log.add("reachability probe (blank login): answered at %s%s (%s)", tier, login.legacy ? " (a legacy reply)" : "",
            came);
  g_log.add("the repeater is on the air: it answered the blank login at %s, so a silence to the new candidate right "
            "after it is a refusal (task p4.7-95)",
            tier);
  LOG_I("jobs: job %lld: reachability probe (blank login): answered at %s; the repeater is on the air", job.id, tier);
  return true;
}

// ------------------------- whether a console line may go out again (task p1.36-102)
//
// A job that logs in to **nobody** asks the contract's own table (agent/CliReplies.h), and
// `exchange` below then sends the line `kMaxTries` times: there is no login whose answer could say
// what a silence was, so the one packet worth paying for is the same packet again.
//
// **A job that logs in asks the same table, less the lines that write** (task p1.38-105). Until
// that task it kept the rule its caller gave it and nothing else, which for a `cli`, an
// `advert.request` and a `clock.sync` was *once* - so on 20 December 2026, while no pair had risen
// to admin and every command was therefore a job that logs in, an `advert` whose login had just
// been answered had one try on a path that answers one exchange in three. Now a line that only
// asks, and the two adverts, go `kMaxTries` times there too. **What a job that logs in sends once
// it still sends once**: `set …`, `time …` and `setperm …` (`cliLineWritesAValue`), and every
// line the table does not name. The caller's own rule still stands where it says *again* - a
// `config.read`'s lines, the `setperm` of somebody else's key - so nothing that went twice goes
// once.
bool JobRunner::mayBeSentAgain(const Context& ctx, const char* command, bool whenLoggedIn) const {
  const bool byTheTable = cliLineMayBeRepeated(command, publicKey_);
  if (ctx.noLogin) return byTheTable;
  return whenLoggedIn || (byTheTable && !cliLineWritesAValue(command));
}

// ------------------------------------------------------------------ one exchange

template <typename Send>
Outcome JobRunner::exchange(const ClaimedJob& job, Context& ctx, const char* what, bool retry, bool text, Send send,
                            bool escape) {
  // **Three tries in every job** (task p1.38-105; `kMaxTries`). A job that logs in had two until
  // then - EXIT-NODES §5's bounded retry - and one that logs in to nobody three (task p1.36-102),
  // and while a pair has not risen every command is a job that logs in. `retry` is already *this
  // packet may go out again* - for a console line that is the contract's table, through
  // `mayBeSentAgain` - and a packet that may not goes once, as it always did.
  const int attempts = retry ? kMaxTries : 1;
  const FloodTransaction transaction(flood_);
  for (int attempt = 1; attempt <= attempts; attempt++) {
    // **Which try of how many**, for every line of the job's log about this one (task p1.38-105):
    // `try 2 of 3`. A packet that goes once says `try 1` and no more, as it did - the closing line
    // of a region load is three such exchanges, and *of 1* three times over would be a lie.
    char nth[24];
    if (attempts > 1) {
      std::snprintf(nth, sizeof nth, "try %d of %d", attempt, attempts);
    } else {
      std::snprintf(nth, sizeof nth, "try %d", attempt);
    }
    // Set per attempt and not once: the re-login below puts the stage back to Login, so a job
    // that lost its session mid-request and could not get another reports `login`, and one that
    // got another and then lost the second try reports `request` (task p1.7-28).
    ctx.stage = Context::Stage::Request;
    if (!spend(job, ctx, escape)) return Outcome::Timeout;
    // A way back owed from an earlier reply of this job - or from a session whose path changed -
    // goes before this send, so this reply comes home along the hops it is about to take.
    tellTheWayBackIfOwed(ctx, what);
    const uint32_t started = millis();
    uint32_t tag = 0;
    const FloodMode mode = scopeTheNextSend();
    const SendResult sent = send(tag);
    noteSend(sent, mode);
    if (sent == SendResult::Failed) {
      g_log.add("%s %s: the packet could not be built", what, nth);
      return Outcome::Failed;
    }
    // The tag this attempt went out with, kept for the rest of the job (task p1.10-47): a
    // response carrying it later is this request's reply, however late, and must not be taken
    // for the answer to the re-login below. A CLI line is not one of them - its reply is a
    // TXT_MSG that carries no tag at all, and the timestamp it drew is the repeater's replay
    // mark and never a response's four bytes.
    if (!text) ctx.rememberTag(tag);
    char shape[96];
    describeSend(sent, mode, shape, sizeof shape);
    // A console reply belongs to its line (task p1.10-49, awaitCliReply below): a text that does
    // not carry the prefix this attempt went out with is a late reply to another line, dropped
    // while the wait goes on. The reply that is this line's is in `g_cliReply` by then, with its
    // prefix taken off.
    const bool answered =
        text ? awaitCliReply(job, ctx, what, nth) : mesh_->awaitReply(tag, requestWaitMs(job), pump_);
    // **What the air heard of this send and of the way back before it** (task p1.34-99): the wait
    // that has just ended is this send's window, and the way back's is the five seconds of
    // `kWayBackRelayWindowMs`.
    noteAir(ctx, IMesh::AirSend::Command, requestWaitMs(job), answered, shape, sizeof shape);
    noteWayBackAir(ctx);
    if (answered) {
      char came[160];
      noteReplyRoute(ctx, shape, came, sizeof came);
      flood_.answered();
      ctx.heardFromTheRepeater = true;  // task p1.33-96, as an answered login is
      ctx.hasRtt = true;
      ctx.rttMs = static_cast<int>(millis() - started);
      g_log.add("%s %s: ok (%s, %lu ms)", what, nth, came, static_cast<unsigned long>(ctx.rttMs));
      return Outcome::Ok;
    }
    g_log.add("%s %s: no reply (%s)", what, nth, shape);
    if (attempt == 1 && retry && !ctx.sessionWasFresh && ctx.hasSession) {
      // An old session and no answer: the repeater may have rebooted and forgotten us.
      sessions_.invalidate(job.repeaterKey);
      ctx.hasSession = false;
      g_log.add("no reply on a reused session: logging in again once");
      const Outcome again = ensureSession(job, ctx);
      if (again != Outcome::Ok) return again;
    }
  }
  return Outcome::Unreachable;
}

Outcome JobRunner::request(const ClaimedJob& job, Context& ctx, const char* what, uint8_t reqType,
                           const uint8_t* data, uint8_t len) {
  // The tries are `exchange`'s: three in every job (task p1.38-105; two for a job that logs in
  // until then). Nothing follows the last of them - a request that was not answered three times
  // is `unreachable`, and a `none` job spends no further packet asking why.
  const auto send = [&](uint32_t& tag) { return mesh_->sendRequest(reqType, data, len, tag); };
  return exchange(job, ctx, what, true, false, send);
}

// ------------------------------------------------------------------ a console reply belongs to its line
//
// **A console reply carries no tag, so the line carries one of its own** (task p1.10-49;
// agent/CliReplies.h holds the reading of the firmware). Until this task the first text of CLI
// data from the peer while one was awaited was the answer, whatever it answered - so on this
// mesh, where replies arrive later than this board waits (task p1.10-47, and meshmaster.dk's
// task 187 has the numbers), the reply to `get name` could arrive while `get radio` was awaited
// and be stored as the radio. A configuration read is thirty such lines in a row, and nothing
// would show a swapped value either: a `get` answers a value and not the key it belongs to.
//
// `handleCommand` reflects a two-character prefix and a `|`, so `a7|get name` is answered
// `a7|> …`. Every console line of a job now carries one, counted out **one per line**, and only a
// reply that starts with it is the answer; another prefix or none is a late reply, dropped with a
// line in the job's log while the wait goes on. Where the prefix cannot be used - a repeater whose
// firmware level neither a login nor the claim has told this job, a line the firmware reads before
// it reads a prefix, a line whose reply fills the repeater's reply window - the line goes exactly
// as it did before, which is what `cliLineTakesPrefix` and `kCliPrefixVerLevel` decide.
//
// **One per line and not one per try** (task p1.36-103). Until that task each try of a line drew a
// prefix of its own, so the reply to try 1 arriving while try 2 was awaited was dropped as another
// line's. On a path where an answer takes eleven seconds (job 87186 of 19 December 2026: 11 315 ms)
// that is the answer the job wants, and since task p1.36-102 a line goes out again only where
// running it twice leaves the repeater as running it once does - so the reply to **any** try of a
// line is that line's answer, and every try of it carries the one prefix. Two `cliLine` calls of
// the same text still draw two, which is what the two rounds of task p1.10-48 stand on.
//
// Nobody has seen a swapped value. 47 and 48 are the two that were seen; this is the third.

void JobRunner::nextCliPrefix(const ClaimedJob& job, Context& ctx, const char* command, bool escape) {
  g_cliPrefix[0] = '\0';
  // An escape line ends a mode the repeater is in, and `handleCommand` answers it **before** it
  // reads a prefix (the region loader's branch returns at MyMesh.cpp:1366): the region
  // terminator is one space, which `cliLineTakesPrefix` would refuse anyway, and any other line
  // the server marks as one is refused here for the same reason.
  if (escape || !cliLineTakesPrefix(command)) return;
  // Nothing looser than the level this job was told (agent/CliReplies.h) - by its own login, by
  // the session it runs on where another job's login opened it (task p1.38-105), or by its claim
  // where it makes none (task p1.36-103): not knowing is a line sent as it was sent before this
  // task, never a guess.
  if (!ctx.hasFirmwareLevel) {
    if (!ctx.cliPrefixNoted) {
      ctx.cliPrefixNoted = true;
      g_log.add("this job has not been told the repeater's firmware level, so its console lines carry no prefix: a "
                "reply that arrives late cannot be told from this line's own (task p1.10-49)");
    }
    return;
  }
  // **Told, and told a level below the bar** (task p1.36-103). The two are one branch of the
  // firmware's reading and two different things to read in a job's log: a job the claim told
  // `firmwareLevel` 0 has been told, and what it was told is that this repeater does not reflect
  // the prefix.
  if (ctx.firmwareLevel < kCliPrefixVerLevel) {
    if (!ctx.cliPrefixNoted) {
      ctx.cliPrefixNoted = true;
      g_log.add("this repeater's firmware is level %u, below %u, so this job's console lines carry no prefix: a reply "
                "that arrives late cannot be told from this line's own (task p1.10-49)",
                static_cast<unsigned>(ctx.firmwareLevel), static_cast<unsigned>(kCliPrefixVerLevel));
    }
    return;
  }
  if (!ctx.hasCliPrefixSeq) {
    ctx.hasCliPrefixSeq = true;
    uint8_t seed = 0;
    randomBytes(&seed, 1);
    ctx.cliPrefixSeq = seed;
  }
  cliPrefixFor(ctx.cliPrefixSeq++, g_cliPrefix, sizeof g_cliPrefix);
  if (!ctx.cliPrefixNoted) {
    ctx.cliPrefixNoted = true;
    g_log.add("every console line of this job carries the firmware's two-character prefix, so only a reply that "
              "carries this line's own is its answer (task p1.10-49)");
    LOG_I("jobs: job %lld: console lines carry a prefix: firmware level %u", job.id,
          static_cast<unsigned>(ctx.firmwareLevel));
  }
}

bool JobRunner::awaitCliReply(const ClaimedJob& job, Context& ctx, const char* what, const char* nth) {
  // A bound on the drops of one wait, as a login's has (task p1.10-47): eight late console
  // replies while one line is awaited is a repeater answering something else, and this line was
  // not answered. The drops do not extend the wait.
  constexpr int kDropsPerWait = 8;
  const uint32_t deadline = millis() + requestWaitMs(job);
  for (int dropped = 0; dropped < kDropsPerWait; dropped++) {
    const int32_t left = static_cast<int32_t>(deadline - millis());
    if (left <= 0) return false;
    if (!mesh_->awaitText(static_cast<uint32_t>(left), pump_)) return false;
    // The prefix is this **line's**, not this try's (task p1.36-103), so a reply to an earlier try
    // of it carries the prefix being matched and is taken: the line is one a lost answer may be
    // asked for again, which is the whole of why it went out twice.
    const char* mine = cliReplyBehindPrefix(mesh_->reply().text, g_cliPrefix);
    if (mine != nullptr) {
      std::snprintf(g_cliReply, sizeof g_cliReply, "%s", mine);
      // **The repeater's clock, off the first console reply of a job that made no login** (task
      // p1.36-102). A CLI reply's own first four bytes are `getCurrentTimeUnique()` on the
      // repeater, as a login reply's are (`parseCliReply`), and a `none` job has no login reply at
      // all - so this is its only reading, and it is the reason `clock.sync` no longer needs a
      // login of its own. The **first** reply and not the last: it is one clock either way, and
      // the first costs nothing to keep. A job that logged in reports its login's, which is the
      // answer that also says at what level it is logged in.
      if (ctx.noLogin && !ctx.hasRepeaterClock) {
        noteRepeaterClock(job, ctx, what, mesh_->reply().tag);
        if (ctx.hasRepeaterClock) {
          g_log.add("the repeater's clock is read off this reply: a job with no login has no login reply to read it "
                    "from (task p1.36-102)");
        }
      }
      return true;
    }
    // No byte of the dropped reply is printed: a console reply can be the echo of a `password`
    // line, and no reply's bytes are ever a log line's argument.
    g_log.add("%s %s: a console reply that does not carry this line's prefix arrived instead; dropped, and the "
              "wait goes on (task p1.10-49)",
              what, nth);
    LOG_I("jobs: job %lld: %s %s: a console reply that was not this line's was dropped", job.id, what, nth);
  }
  return false;
}

// ------------------------------------------------------------------ a region load is closed
//
// **A repeater in region-load mode reads every console line as a region name and answers none**
// (task p1.33-96; meshmaster.dk's task p4.64-294, and agent/ConfigApply.h carries the contract and
// the reading of `MyMesh::handleCommand`). One blank line ends the mode and is answered
// `OK - loaded N regions`; outside the mode the firmware answers that same line like any unknown
// command, so the line is safe to send at any time and **its answer says which it was**.
//
// Ebeltoft answered no console line between 29 November and 17 December 2026 for want of it: an
// apply of its regions ended *applied 0 of 1*, the blank line that ends a load went out once and
// was lost, and 60 console lines after it were read as region names. The line now goes out until
// it is answered, three times at most, in three places - the apply's two (ConfigApply.cpp) and
// `openTheConsole` below, which is where a claim's ask and the check after a silence live.

void JobRunner::closeRegionLoad(const ClaimedJob& job, Context& ctx, const char* why) {
  // The tries and the waits between them are one flooded transaction's retries
  // (agent/FloodScope.h): nestable, so each try's own transaction nests inside this one and three
  // tries do not read as three floods nobody answered.
  const FloodTransaction transaction(flood_);
  for (int attempt = 1; attempt <= kRegionLoadMaxTries; attempt++) {
    // Each try is a transaction with a sender timestamp of its own - an equal one is a retry the
    // repeater runs nothing for - with no prefix (`nextCliPrefix` gives an escape line none, and
    // `handleCommand` answers this line before it reads one) and past the lease, because until the
    // line arrives that console answers nothing at all.
    const Outcome sent = cliLine(job, ctx, "the line that ends a region load", kRegionLoadTerminator, false, nullptr,
                                 false, /*escape=*/true);
    if (sent != Outcome::Ok) continue;  // a try that taught nothing: the next one goes out
    trimInPlace(g_cliReply);
    bool hasCount = false;
    int count = 0;
    // **No byte of the reply is printed**: this line carries no prefix, so a late reply to the
    // line before it is what `awaitCliReply` hands back - and in a `password.set` that could be
    // the echo of the password line. The count is parsed and the count is what the log says.
    if (regionLoadClosedBy(g_cliReply, hasCount, count)) {
      ctx.regionLoad.closed(attempt, hasCount, count);
      if (hasCount) {
        g_log.add("a region load was open here and is now closed (%s): answered at try %d, %d region(s) loaded "
                  "(task p1.33-96)",
                  why, attempt, count);
      } else {
        g_log.add("a region load was open here and is now closed (%s): answered at try %d (task p1.33-96)", why,
                  attempt);
      }
      LOG_W("jobs: job %lld: a region load was open on this repeater and is now closed at try %d", job.id, attempt);
      return;
    }
    ctx.regionLoad.none(attempt);
    g_log.add("no region load is open here (%s), answered at try %d (task p1.33-96)", why, attempt);
    return;
  }
  ctx.regionLoad.unanswered();
  g_log.add("the line that ends a region load (%s) was sent %d times and answered none of them: whether a load is "
            "open is not known, and this job's own lines go out all the same (task p1.36-102)",
            why, kRegionLoadMaxTries);
  LOG_W("jobs: job %lld: the line that ends a region load was not answered in %d tries: not known, and the job's own "
        "lines follow",
        job.id, kRegionLoadMaxTries);
}

void JobRunner::openTheConsole(const ClaimedJob& job, Context& ctx) {
  if (ctx.closeAsked || !job.closeRegionLoad) return;
  ctx.closeAsked = true;
  closeRegionLoad(job, ctx, "the claim says one may be open");
  // **And then the job's own lines, whatever that came to** (task p1.36-102). Nothing is said here
  // either way: the closing line's own sentence is already in this job's log, and the job going on
  // is what the next line of the log shows.
}

Outcome JobRunner::cliLine(const ClaimedJob& job, Context& ctx, const char* what, const char* command, bool retry,
                           uint32_t* timestampUsed, bool sensitive, bool escape) {
  g_cliReply[0] = '\0';
  // **The claim's ask** (task p1.33-96), in the one place every console line of every handler
  // passes through: the line that ends a load first where the claim asked for one, and then this
  // line whatever came of it (task p1.36-102). The closing line itself is `escape` and does not
  // ask for itself.
  if (!escape) openTheConsole(job, ctx);
  // Each attempt is its own sender timestamp, strictly above the last: the mesh draws it from the
  // one series every tag and every line of this board come from and hands it back (IMesh::sendCli,
  // task p1.5-15), because the repeater answers an equal one with nothing and runs nothing, and
  // drops a lower one. A CLI reply carries no tag, so the timestamp stands in for one here - and
  // the prefix, which the repeater reflects, stands in for one on the way back (task p1.10-49).
  // **One prefix for this line, and every try of it carries it** (task p1.36-103). Drawn here and
  // not inside the send below, which drew one per attempt: a line only goes out again where running
  // it twice leaves the repeater as running it once does (task p1.36-102), so the reply to an
  // earlier try is this line's answer and not another line's. After `openTheConsole`, because the
  // closing line it may send is a `cliLine` of its own and draws its own (none: it is an escape).
  nextCliPrefix(job, ctx, command, escape);
  const auto send = [&](uint32_t& tag) {
    const char* line = command;
    if (g_cliPrefix[0] != '\0') {
      std::snprintf(g_line, sizeof g_line, "%s%s", g_cliPrefix, command);
      line = g_line;
    }
    const SendResult sent = mesh_->sendCli(line, sensitive, tag);
    if (timestampUsed != nullptr) *timestampUsed = tag;
    return sent;
  };
  // **The tries, and nothing after them** (task p1.36-102). `retry` is *this line may go out
  // again* - three tries in every job since task p1.38-105 - and a line that was not answered in
  // them is the end of it. Until this task a `none` job's silence earned
  // a blank login to learn why and any job's silence earned the line that ends a region load,
  // three times: on a path that answers one exchange in seven each of those was another packet to
  // be lost, and job 87187 of 19 December reported a console that reads every line as a region
  // name because three of them went missing in a row.
  const Outcome got = exchange(job, ctx, what, retry, true, send, escape);
  // `g_line` carried the bytes of a `password` or `set guest.password` line, as `g_secretLine`
  // did: gone the moment the exchange is over, and under the same rule.
  if (sensitive) wipeBytes(g_line, sizeof g_line);
  return got;
}

Outcome JobRunner::adminSession(const ClaimedJob& job, Context& ctx) {
  const Outcome session = ensureSession(job, ctx);
  if (session != Outcome::Ok) return session;
  // A job that logs in to nobody has no session to read a level off (task p1.33-97): what stands
  // in for one is the level the claim says the access list grants this key, and `ensureSession`
  // has already refused the job where that level is below what a console line needs. So the
  // comparison below is the same comparison, made once and earlier.
  if (ctx.noLogin) return Outcome::Ok;
  if (ctx.sessionRole != kPermAdmin) {
    g_log.add("logged in as %s: this firmware answers CLI commands to admin only, so nothing is sent",
              permissionName(ctx.sessionRole));
    return Outcome::Unauthorized;
  }
  return Outcome::Ok;
}

// ------------------------------------------------------------------ a line that cannot be asked twice
//
// **`setperm <our own key> <level>` is sent once, and its silence is checked with a blank login**
// (task p1.10-48; meshmaster.dk's tasks p4.32-188 and p4.32-189 are the server's half).
//
// The line runs on a session whose key is, at that moment, admin, and on stock firmware the
// session *is* the ACL entry: `ClientACL::applyPermissions` writes the `ClientInfo` the login
// filled (src/helpers/ClientACL.cpp:129-154 at a2921870). So once the line has run the key is at
// `<level>`, and `onPeerDataRecv` runs a console line only for a sender that `isAdmin()`,
// dropping every further line from this key without a word
// (examples/simple_repeater/MyMesh.cpp:702). The retry of EXIT-NODES §5 is therefore
// unanswerable, and until this task the job ended `unreachable` with the line having done its
// work: meshmaster.dk, 12 November 2026, 32 grants confirmed and 20 failed this way after an
// answered admin login (jobs 4558, 4568, 4590, 4644, 21870, 26068), and the restore after an
// admin job the same - association 3 found *elevated* seven times in 39 days.
//
// What the line did is read back instead, with a **blank login**: this board's own key, no secret
// at all, one transaction, and a reply that carries the entry's own permission byte
// (`handleLoginReq`: a blank password is the ACL lookup alone, and `reply_data[7]` is
// `client->permissions`, MyMesh.cpp:104-112 and 135-144).
//
//   answered at the level asked for   the line ran, and its "OK" was lost: confirmed, by the
//                                     login and not by an "OK"
//   answered at admin                 the line did not arrive. The session is admin again, so
//                                     the line is sent once more and checked once more. **Two
//                                     rounds at most**
//   answered at guest, level 0        the confirmation that the key is off: `applyPermissions`
//                                     **deletes** a guest-role entry, so the blank login falls
//                                     through to the password compare and a repeater with no
//                                     guest password answers it at guest
//   no answer                         not confirmed. A repeater with a guest password answers a
//                                     key it does not hold with silence, and so does one that is
//                                     off the air: nothing is known, and the result says the line
//                                     went out and could not be confirmed
//
// Level 0 has a reason of its own to need this. `applyPermissions` deletes the entry by moving
// the later ones down, while `onPeerDataRecv` holds a pointer into the slot the sender had
// *before* `handleCommand` ran (`client = acl.getClientByIdx(i)`, MyMesh.cpp:670) and addresses
// the reply to whatever sits in it afterwards (MyMesh.cpp:751). Unless our own entry was the last
// one in the table, the "OK" is addressed to another client and cannot reach us at all. That is
// how the pinned source reads; nobody has tried it on a board, and `test/support/FakeMesh.h` is
// the second reading of it.

bool JobRunner::readOwnEntryLevel(const ClaimedJob& job, Context& ctx, const char* what, uint8_t& role) {
  role = 0;
  if (!spend(job, ctx)) {
    g_log.add("%s: not sent, the lease ran out", what);
    return false;
  }
  // A way back owed from an earlier reply of this job, or from a job that made no login at all
  // and has just been met with silence (task p1.33-97): the reply to this login is one more thing
  // the repeater has to be able to address. Nothing is owed on the two callers this had before
  // that task, where the job's own login told one already.
  tellTheWayBackIfOwed(ctx, what);
  uint32_t tag = 0;
  const FloodMode mode = scopeTheNextSend();
  const SendResult sent = mesh_->sendLogin("", tag);
  noteSend(sent, mode);
  if (sent == SendResult::Failed) {
    g_log.add("%s: the packet could not be built", what);
    return false;
  }
  char how[96];
  describeSend(sent, mode, how, sizeof how);
  // The wait every login of this file shares (task p1.10-47), and nowhere does it matter more:
  // the reply this one may have to drop is the very "OK" whose loss it is checking, and a text
  // frame read as a login reply would have made its bytes into the entry's level. `ctx.stage` is
  // deliberately left where the line put it - this login is the *check* and not the job's own,
  // so a job that fails here still reports the step it failed at (task p1.7-28).
  LoginReply login;
  const bool heard = awaitLoginReply(job, ctx, what, login);
  noteAir(ctx, IMesh::AirSend::Command, loginWaitMs(job), heard, how, sizeof how);
  noteWayBackAir(ctx);
  if (!heard) {
    g_log.add("%s: no reply (%s)", what, how);
    return false;
  }
  flood_.answered();
  // No session is stored from this reply, whatever it says: a grant keeps none and a restore
  // stores its own at the level it put back.
  const uint8_t permissions = login.hasAclPermissions ? login.aclPermissions : login.role();
  role = static_cast<uint8_t>(permissions & kPermRoleMask);
  g_log.add("%s: answered at %s%s (%s)", what, permissionName(role), login.legacy ? " (a legacy reply)" : "", how);
  LOG_I("jobs: job %lld: %s: answered at %s", job.id, what, permissionName(role));
  return true;
}

JobRunner::OwnEntryWrite JobRunner::writeOwnEntry(const ClaimedJob& job, Context& ctx, const char* command, int level,
                                                  const char* what) {
  OwnEntryWrite wrote;
  // The rounds and the checks between them are one flooded transaction's retries
  // (agent/FloodScope.h): nestable, so each line's own transaction nests inside this one.
  const FloodTransaction transaction(flood_);
  const uint8_t asked = static_cast<uint8_t>(level & kPermRoleMask);
  for (int round = 1; round <= 2; round++) {
    // **Sent once for a job that logs in.** `retry` false, because the retry is the whole fault:
    // it can be answered only if the line never arrived, which is the one case the check below
    // finds out about anyway - and then the line goes again, deliberately, with the session known
    // to be admin.
    //
    // **And three times for a job that logs in to nobody, with no check at all** (task p1.36-102).
    // The one such line is `setperm <our own key> 0`, the revoke, and the contract's table lets it
    // be repeated for the reason the check existed: once it has run this key is no longer admin,
    // so `onPeerDataRecv` drops the second and the third without running anything and the repeater
    // is exactly where the first left it. Three sends of one packet beat a packet, a login and a
    // packet on a path that answers one in seven - and the blank login a `none` job would make
    // here is the very login this pile took off every other job of such a claim.
    const Outcome sent = cliLine(job, ctx, what, command, mayBeSentAgain(ctx, command, false));
    wrote.sent = sent;
    if (sent != Outcome::Ok && sent != Outcome::Unreachable) return wrote;  // nothing went out
    wrote.wentOut = true;
    trimInPlace(g_cliReply);
    if (sent == Outcome::Ok) {
      g_log.add("the repeater answered '%s'", g_cliReply);
      wrote.confirmed = startsWithOk(g_cliReply);
      return wrote;
    }
    if (ctx.noLogin) {
      g_log.add("%s: no answer to any of its tries, and no login is made to find out what became of it: the server "
                "settles this against the next read (task p1.36-102)",
                what);
      return wrote;
    }
    g_log.add("%s: no answer, and this line cannot be asked twice - if it ran, this key is no longer admin and the "
              "repeater drops a retry from it without a word. What it did is read back with a blank login instead "
              "(task p1.10-48)",
              what);
    uint8_t role = 0;
    if (!readOwnEntryLevel(job, ctx, "the entry check (blank login)", role)) {
      g_log.add("the blank login was not answered either: a repeater with a guest password answers a key it does "
                "not hold with silence, and so does one that is off the air - nothing is known, and the line went "
                "out and could not be confirmed (task p1.10-48)");
      return wrote;
    }
    if (role == asked) {
      wrote.confirmed = true;
      wrote.byLogin = true;
      if (level == 0) {
        g_log.add("the blank login was answered at guest, which is what a repeater answers a key its access list "
                  "does not hold: this exit node's key is off it, so the line ran - confirmed by the login and not "
                  "by an \"OK\" (task p1.10-48)");
      } else {
        g_log.add("the blank login was answered at %s, which is the level the line asked for: the line ran and its "
                  "\"OK\" was lost - confirmed by the login and not by an \"OK\" (task p1.10-48)",
                  permissionName(asked));
      }
      return wrote;
    }
    if (role == kPermAdmin) {
      if (round == 1) {
        g_log.add("the blank login was answered at admin: the line did not arrive, and the session is admin again - "
                  "sending it once more (task p1.10-48)");
        continue;
      }
      g_log.add("the blank login was answered at admin again: the line did not arrive twice, so it is not confirmed "
                "(task p1.10-48)");
      return wrote;
    }
    g_log.add("the blank login was answered at %s, which is neither %s nor admin: the line is not confirmed "
              "(task p1.10-48)",
              permissionName(role), permissionName(asked));
    return wrote;
  }
  return wrote;
}

// ------------------------------------------- the restore, and the removal that stands in for it
//                                             (tasks p4.1-60 and p1.10-50)
//
// The claim's `acl` level is what this exit node's own key should be at on the repeater once the
// session is over, and since meshmaster.dk's task p4.33-191 it can be **0**: *you should hold
// nothing here*. An admin-password login writes our key into the ACL **at admin** and saves it to
// flash (`handleLoginReq`), so where there is no grant of ours to put back nothing has ever taken
// that entry off - a guest association whose exit node carries the daily configuration read, a
// flow that stopped before its grant, a one-off admin job through an exit node with no
// association at all. The session's last command is then `setperm <own key> 0` rather than a
// restore: the same one line, sent once and read back the same way (task p1.10-48), and the
// session goes with the entry.
//
// 1 when the entry is where the claim says it should be, 0 when the line could not be confirmed,
// -1 when there was nothing to send. A `config.read` reports that as `aclRestored` - what became
// of this exit node's own entry after the read, which for a level of 0 is whether the key came
// off (meshmaster.dk's `ConfigReadResult`).

int JobRunner::restoreAcl(const ClaimedJob& job, Context& ctx, Outcome outcome) {
  if (ctx.aclRestoreDone) return -1;
  // Nothing is sent unless the claim carried a level below admin - a grant to put back, or the 0
  // of a key that should hold nothing - and the session in force is admin: by the admin password,
  // which rewrote our entry to admin on stock firmware, or by a blank login answered admin
  // because an earlier session died before its restore.
  //
  // **The claim's level is the whole gate, and that is what a local job turns on** (task
  // p1.10-41, checking task p4.1-60's rule once more): the local door answers every login at
  // admin, so `ctx.sessionRole` is admin for such a job too - but a unit's own repeater is handed
  // no grant (meshmaster.dk's task p4.27-173), `hasAclLevel` is false, and the first clause ends
  // it. Nothing is restored on a repeater the unit *is*, and no `setperm` goes over its console.
  // A local job that somehow does carry a level is restored exactly as an over-the-air one is:
  // the level the server granted is the level the server expects to find. A level of 0 is the one
  // exception, and it is the next clause but one.
  //
  // **And nothing is put back where nothing was raised** (task p1.33-97): a job that logged in to
  // nobody raised nothing at all - no password login rewrote our entry to admin, because no login
  // was made - so a `setperm` after it would be a line changing the very thing the claim says the
  // access list already holds. `ctx.hasSession` is false for such a job, which answers the same
  // way; `ctx.noLogin` is here so that the rule is stated and not inferred from a flag that means
  // something else. The one login a day of a pair at admin is the blank login, and it is covered
  // by the level clause: a claim of `acl` 3 restores nothing because nothing is below admin.
  if (!job.hasAclLevel || job.aclLevel >= kPermAdmin || job.aclLevel < kPermGuest || !ctx.hasSession ||
      ctx.noLogin || ctx.sessionRole != kPermAdmin) {
    return -1;
  }
  // **A removal is the admin password's own doing, so only an admin-class job sends one** (task
  // p1.10-50). The server says the same - `acl: 0` rides beside an admin password, and an
  // `acl`-class claim carries the level its own login expects and never 0 - and the difference
  // matters for the one job that could reach here otherwise: a blank login answered **above** the
  // grant, which is put back by the job that made it (EXIT-NODES §7, the third rule). Such a
  // login is no evidence that this key should hold nothing, and a job carrying no admin password
  // is not the job to decide that it should.
  const bool removal = job.aclLevel == kPermGuest;
  if (removal && job.credentialClass != CredentialClass::Admin) {
    g_log.add("the claim says this exit node's key should hold nothing on this repeater, but this job's class is %s "
              "and not admin: nothing is sent, and taking the key off is an admin job's last command (task "
              "p1.10-50)",
              credentialClassName(job.credentialClass));
    return -1;
  }
  // **And never over a local door.** A unit logs in to its own repeater as the repeater it *is*
  // (meshmaster.dk's p4.25-170), so `setperm <own key> 0` there is the repeater asked to forget
  // itself - and nothing on the other side of that line could put it back. The server sends no
  // level at all over the box link, so nothing it claims reaches this; it is here because
  // following such a claim would be worse than refusing it.
  if (removal && mesh_->answersLocally()) {
    g_log.add("no removal over the local door: a unit logs in to its own repeater as the repeater it is, so taking "
              "that key off would be the repeater forgetting itself (task p1.10-50)");
    return -1;
  }
  // **And the restore goes whatever the closing line came to** (task p1.36-102). Until that task
  // three unanswered tries of the line that ends a region load withheld every console line after
  // it, this one included. Three silences on a path that answers one exchange in seven are what
  // that path sounds like and say nothing about the mode: the restore is one line, this exit
  // node's own entry is what it is about, and a line read as a region name does nothing because it
  // has no indent. So it goes, and the `unreachable` branch below is what covers the case where
  // the repeater really has stopped answering.
  ctx.aclRestoreDone = true;
  const char* granted = permissionName(static_cast<uint8_t>(job.aclLevel));
  if (outcome == Outcome::Unreachable || outcome == Outcome::Timeout) {
    // The repeater stopped answering, or the lease is spent: a line sent now would go into the
    // same silence. The session is dropped, and the next login from this key - a blank login
    // answered admin - puts the entry back on that job's account (the third rule of §7). A
    // **removal** has no such remedy, because no login takes an entry off: the key stays at admin
    // until an admin job through this exit node carries the level again, which is the daily
    // config probe of a guest primary, or meshmaster.dk's own revoke.
    if (removal) {
      g_log.add("this exit node's key may still be in the repeater's access list at admin, where this session's "
                "login put it: the job ended %s, so the removal is not sent; no login takes an entry off, so the "
                "next admin job here is what takes it (task p1.10-50)",
                outcomeName(outcome));
    } else {
      g_log.add("the ACL entry of this exit node's key may still be at admin: the job ended %s, so the restore is not "
                "sent; the session is dropped, and the next login from this key will put it right (task 60)",
                outcomeName(outcome));
    }
    sessions_.invalidate(job.repeaterKey);
    ctx.hasSession = false;
    return 0;
  }
  if (publicKey_ == nullptr || std::strlen(publicKey_) != kPublicKeyHexLen) {
    if (removal) {
      g_log.add("the ACL entry cannot be taken off: this board's own public key is unknown");
    } else {
      g_log.add("the ACL entry cannot be put back: this board's own public key is unknown");
    }
    sessions_.invalidate(job.repeaterKey);
    ctx.hasSession = false;
    return 0;
  }
  std::snprintf(g_command, sizeof g_command, "setperm %s %d", publicKey_, job.aclLevel);
  char what[48];
  std::snprintf(what, sizeof what, "%s: cli 'setperm <own key> %d'", removal ? "removal" : "restore", job.aclLevel);
  // One line, and its silence checked with a blank login (task p1.10-48): this is the same line
  // as the grant and it cannot be asked twice, which is where meshmaster.dk's *elevated* came
  // from - association 3 seven times in 39 days, each of them a restore that very likely ran and
  // an "OK" nobody heard.
  const OwnEntryWrite wrote = writeOwnEntry(job, ctx, g_command, job.aclLevel, what);
  if (wrote.confirmed && removal) {
    // The entry is off the device and this session went with it: `applyPermissions` deleted the
    // very `ClientInfo` the login filled, so there is nothing left to keep and the next job for
    // this repeater logs in for itself. Nothing of ours is left behind, which is the whole of it.
    sessions_.invalidate(job.repeaterKey);
    ctx.hasSession = false;
    g_log.add("this exit node's key is off the repeater's access list%s: nothing of ours is left behind, and the "
              "session is gone with the entry (task p1.10-50)",
              wrote.byLogin ? ", which the blank login answered at guest confirmed and no \"OK\" did" : "");
    return 1;
  }
  if (wrote.confirmed) {
    // On stock firmware the entry *is* the session (ClientACL::applyPermissions finds the same
    // ClientInfo the login filled): the repeater now holds us at the granted level and the cache
    // says so - reusable by the next acl-class job, invisible to an admin-class one. The restore
    // **keeps** its session whichever way it was confirmed, because the blank login that
    // confirmed it was itself a login at that very level.
    sessions_.put(job.repeaterKey, CredentialClass::Acl, static_cast<uint8_t>(job.aclLevel), millis());
    ctx.sessionRole = static_cast<uint8_t>(job.aclLevel);
    g_log.add("the ACL entry of this exit node's key is back at %s, as granted%s; the session is now %s (task 60)",
              granted, wrote.byLogin ? ", which the blank login confirmed and no \"OK\" did" : "", granted);
    return 1;
  }
  sessions_.invalidate(job.repeaterKey);
  ctx.hasSession = false;
  if (removal) {
    if (!wrote.wentOut) {
      g_log.add("this exit node's key is still in the repeater's access list at admin: the removal got %s before the "
                "line went out, so no part of it was sent; the next admin job here takes it off (task p1.10-50)",
                outcomeName(wrote.sent));
    } else if (wrote.sent == Outcome::Ok) {
      g_log.add("this exit node's key may still be in the repeater's access list at admin: the repeater answered "
                "'%s' to the removal; the next admin job here takes it off (task p1.10-50)",
                g_cliReply);
    } else {
      g_log.add("it is not known whether this exit node's key came off the repeater's access list: the line went out, "
                "its answer was not heard and the check could not confirm it either; the next admin job here takes "
                "it off (tasks p1.10-48 and p1.10-50)");
    }
    return 0;
  }
  if (!wrote.wentOut) {
    g_log.add("the ACL entry of this exit node's key may still be at admin: the restore got %s before the line went "
              "out; the session is dropped, and the next login from this key will put it right (task 60)",
              outcomeName(wrote.sent));
  } else if (wrote.sent == Outcome::Ok) {
    g_log.add("the ACL entry of this exit node's key may still be at admin: the repeater answered '%s'; the session "
              "is dropped, and the next login from this key will put it right (task 60)",
              g_cliReply);
  } else {
    g_log.add("the ACL entry of this exit node's key is not known to be back at %s: the line went out, its answer "
              "was not heard and the check could not confirm it either; the session is dropped, and the next login "
              "from this key will put it right (tasks 60 and p1.10-48)",
              granted);
  }
  return 0;
}

// ------------------------------------------------------------------ the four reads

Outcome JobRunner::runStatus(const ClaimedJob& job, Context& ctx, size_t& dataLen) {
  const Outcome session = ensureSession(job, ctx);
  if (session != Outcome::Ok) return session;

  const Outcome got = request(job, ctx, "status request", kReqTypeGetStatus, nullptr, 0);
  if (got != Outcome::Ok) return got;

  StatusReading reading;
  const MeshReply& reply = mesh_->reply();
  if (!parseRepeaterStats(reply.data, reply.len, reading)) {
    g_log.add("the status reply was %u bytes; a RepeaterStats is at least %u", static_cast<unsigned>(reply.len),
              static_cast<unsigned>(kRepeaterStatsMinLen));
    return Outcome::Failed;
  }

  OwnerInfoReply owner;
  bool haveOwner = false;
  if (readsOwnerInfo(job)) {
    // **The owner-info request**, one more transaction (EXIT-NODES §7). Its reply is three lines -
    // `FIRMWARE_VERSION\nnode_name\nowner_info` - and this library kept the first until
    // meshmaster.dk's task p4.30-181. The verify step of an association records the firmware it
    // proved the ACL login on (§4.1 step 5), which is why it was fetched at all; the other two
    // are what a repeater's owner put on the air for anybody who logs in, which a person wants
    // for somebody else's repeater above all.
    //
    // Since meshmaster.dk's task p4.3-68 it is made only when the claim asks for it - the
    // server's record of one of the three is stale, or this pair has recorded no version - and
    // since 181 at **every class**, because `handleRequest` checks no permission for this
    // request. A payload that says nothing is an older server and still means "read it".
    if (ctx.hasFirmwareLevel && ctx.firmwareLevel < kOwnerInfoVerLevel) {
      // No repeater below that level knows the request, and an unknown request is answered with
      // silence: asking would buy one timeout and nothing else.
      g_log.add("owner info not asked for: the login said firmware level %u, and the request arrived at level %u",
                static_cast<unsigned>(ctx.firmwareLevel), static_cast<unsigned>(kOwnerInfoVerLevel));
    } else if (request(job, ctx, "owner info", kReqTypeGetOwnerInfo, nullptr, 0) == Outcome::Ok) {
      const MeshReply& reply2 = mesh_->reply();
      haveOwner = parseOwnerInfo(reply2.data, reply2.len, owner);
      if (haveOwner) {
        // A line longer than the width it is kept at is kept cut, and said here rather than left
        // for the server to guess at. The name's and the owner info's widths are the firmware's
        // own fields; the version line has no field of its own (agent/ReplyCodec.h), which is why
        // its line says *the field* and not *the firmware's field*.
        if (owner.firmwareCut) {
          g_log.add("the firmware version was longer than the %u characters the field holds, and the rest is dropped",
                    static_cast<unsigned>(kMaxFirmwareVersionLen));
        }
        if (owner.nodeNameCut) {
          g_log.add("the node name was longer than the %u characters the firmware's field holds, and the rest is "
                    "dropped",
                    static_cast<unsigned>(kMaxNodeNameLen));
        }
        if (owner.ownerInfoCut) {
          g_log.add("the owner info was longer than the %u characters the firmware's field holds, and the rest is "
                    "dropped",
                    static_cast<unsigned>(kMaxOwnerInfoLen));
        }
      }
    } else {
      g_log.add("the owner info was not read; the status itself stands");
    }
  }

  ErrorCounter errors[kMaxStatusErrors];
  const int errorCount = statusErrors(reading, errors, kMaxStatusErrors);
  dataLen = writeStatusResult(reading, errors, errorCount, haveOwner ? &owner : nullptr, g_data, kDataCap);
  return dataLen > 0 ? Outcome::Ok : Outcome::Failed;
}

Outcome JobRunner::runTelemetry(const ClaimedJob& job, Context& ctx, size_t& dataLen) {
  const Outcome session = ensureSession(job, ctx);
  if (session != Outcome::Ok) return session;

  // The request data of a telemetry read: the inverse permission mask (0 is everything the
  // sender may have) and four random bytes, for a packet hash nothing repeats.
  uint8_t data[8] = {0};
  randomBytes(&data[4], 4);
  const Outcome got = request(job, ctx, "telemetry request", kReqTypeGetTelemetry, data, sizeof data);
  if (got != Outcome::Ok) return got;

  const MeshReply& reply = mesh_->reply();
  size_t undecodedFrom = 0;
  const int count = decodeLpp(reply.data, reply.len, g_readings, kMaxLppReadings, undecodedFrom);
  if (undecodedFrom < reply.len) {
    g_log.add("telemetry: %u byte(s) not decoded", static_cast<unsigned>(reply.len - undecodedFrom));
  }
  dataLen = writeTelemetryResult(g_readings, count, g_data, kDataCap);
  return dataLen > 0 ? Outcome::Ok : Outcome::Failed;
}

Outcome JobRunner::runNeighbours(const ClaimedJob& job, Context& ctx, size_t& dataLen) {
  const Outcome session = ensureSession(job, ctx);
  if (session != Outcome::Ok) return session;

  int collected = 0;
  int offset = 0;
  int total = 0;
  for (int page = 0; page < 8; page++) {
    // version 0, count, offset (u16), order_by, prefix length, four random bytes.
    uint8_t data[10] = {0};
    data[0] = 0;
    data[1] = kNeighboursPerPage;
    data[2] = static_cast<uint8_t>(offset & 0xFF);
    data[3] = static_cast<uint8_t>((offset >> 8) & 0xFF);
    data[4] = 0;  // newest to oldest
    data[5] = kNeighbourPrefixLen;
    randomBytes(&data[6], 4);

    char what[40];
    std::snprintf(what, sizeof what, "neighbours page at %d", offset);
    const Outcome got = request(job, ctx, what, kReqTypeGetNeighbours, data, sizeof data);
    if (got != Outcome::Ok) {
      // A page that never came back after some already did is still a reading: the server gets
      // what was heard rather than nothing at all.
      if (collected == 0) return got;
      g_log.add("the list stops at %d of %d", collected, total);
      break;
    }

    const MeshReply& reply = mesh_->reply();
    NeighboursPage p;
    if (!parseNeighboursPage(reply.data, reply.len, kNeighbourPrefixLen, p)) {
      g_log.add("a neighbours page did not parse (%u bytes)", static_cast<unsigned>(reply.len));
      if (collected == 0) return Outcome::Failed;
      break;
    }
    total = p.total;
    if (p.count == 0) break;
    for (int i = 0; i < p.count && collected < kMaxNeighbours; i++) g_neighbours[collected++] = p.entries[i];
    offset += p.count;
    if (offset >= total || collected >= kMaxNeighbours) break;
  }
  if (collected < total) g_log.add("%d of the repeater's %d neighbour(s) reported", collected, total);

  // The repeater's own count goes into the result, and not into the log alone (task p1.15-56):
  // the server reads a result and cannot read a log, so without it a list that stopped at a page
  // is nine neighbours with nothing to tell it from a whole list of nine, and the eight that were
  // not read are counted as gone and found again as new at the next listing. It is the figure the
  // **last page that was read** gave - every page carries it - so a repeater that gained a
  // neighbour between two pages is reported at its newer count.
  dataLen = writeNeighboursResult(g_neighbours, collected, total, g_data, kDataCap);
  return dataLen > 0 ? Outcome::Ok : Outcome::Failed;
}

Outcome JobRunner::runTrace(const ClaimedJob& job, Context& ctx, size_t& dataLen) {
  uint8_t hashSize = 0;
  uint8_t hops = pathToBytes(job, g_pathBytes, sizeof g_pathBytes, hashSize);
  if (hops == 0 && job.hasPath && job.pathCount == 0) {
    // A direct neighbour: a known path of zero hops, so there is no learned hop to take a width
    // from and the only hash is one we compute ourselves, from the repeater's key. The width is
    // then **this board's own** - what its floods originate at, two bytes and never one (D-33;
    // the mesh answers, AgentMesh::kFloodPathHashSize) - for the repeater's hash on the way out
    // and for this board's own on the way back. One byte addresses every repeater that shares a
    // first byte: job 20005 of 5 November 2026 got an `86` that three of them could have sent.
    // The .NET agent chooses the same way (meshmaster.dk's Handlers.cs, TraceHandler: a direct
    // path takes the companion's own mode, any other path its own width).
    hashSize = mesh_->floodPathHashSize();
  } else if (hops == 0) {
    g_log.add("no path is known to this repeater: a trace needs one; run discover first");
    return Outcome::Unreachable;
  }
  if (!isTraceableHashSize(hashSize)) {
    // A trace packet states its hash size as an exponent, 1 << (flags & 3), which has no value
    // three: a path of three-byte hashes cannot be traced at all, by protocol and not by
    // omission (task p3.5-42). Say so instead of sending a frame nothing on the path can follow.
    g_log.add("this path is built of %u-byte hashes, and a trace packet can carry only 1, 2, 4 or 8",
              static_cast<unsigned>(hashSize));
    return Outcome::Unsupported;
  }

  // The round trip: out along the path, the repeater itself, and back the way it came.
  size_t n = 0;
  for (int i = 0; i < hops; i++) {
    std::memcpy(&g_roundTrip[n], &g_pathBytes[i * hashSize], hashSize);
    n += hashSize;
  }
  for (int i = 0; i < hashSize; i++) {
    const int hi = hexValue(job.repeaterKey[i * 2]);
    const int lo = hexValue(job.repeaterKey[i * 2 + 1]);
    if (hi < 0 || lo < 0) return Outcome::Failed;
    g_roundTrip[n++] = static_cast<uint8_t>((hi << 4) | lo);
  }
  for (int i = hops - 1; i >= 0; i--) {
    std::memcpy(&g_roundTrip[n], &g_pathBytes[i * hashSize], hashSize);
    n += hashSize;
  }
  if (n > kMeshPathCap) {
    g_log.add("the round trip is %u bytes, more than a trace packet's path", static_cast<unsigned>(n));
    return Outcome::Unsupported;
  }

  for (int attempt = 1; attempt <= 2; attempt++) {
    if (!spend(job, ctx)) return Outcome::Timeout;
    const uint32_t started = millis();
    uint32_t tag = 0;
    if (mesh_->sendTrace(g_roundTrip, static_cast<uint8_t>(n), hashSize, tag) == SendResult::Failed) {
      g_log.add("trace try %d: the packet could not be built", attempt);
      return Outcome::Failed;
    }
    if (!mesh_->awaitReply(tag, requestWaitMs(job), pump_)) {
      g_log.add("trace try %d: no reply", attempt);
      continue;
    }
    const MeshReply& reply = mesh_->reply();
    if (reply.kind != MeshReply::Kind::Trace) {
      g_log.add("trace try %d: the reply was not a trace", attempt);
      return Outcome::Failed;
    }
    ctx.hasRtt = true;
    ctx.rttMs = static_cast<int>(millis() - started);

    TraceReading trace;
    parseTrace(reply.traceFlags, reply.traceHashes, reply.traceHashBytes, reply.traceSnrs, reply.traceSnrCount,
               trace);
    int count = trace.count;
    if (count > kMaxTraceHops) count = kMaxTraceHops;
    for (int i = 0; i < count; i++) g_hops[i] = trace.hops[i];
    // The whole round trip, and this exit node's own hash last with the SNR it measured on the
    // packet coming home: the server takes the outward half of it (task 24).
    if (publicKey_ != nullptr && count < kMaxTraceHops + 1) {
      TraceHop& self = g_hops[count];
      self = TraceHop();
      std::snprintf(self.prefix, sizeof self.prefix, "%.*s", trace.hashSize * 2, publicKey_);
      self.hasSnr = true;
      self.snr = reply.traceFinalSnr;
      count++;
    }
    g_log.add("trace: %d hop(s) of the round trip, %lu ms", count, static_cast<unsigned long>(ctx.rttMs));
    dataLen = writeTraceResult(g_hops, count, g_data, kDataCap);
    return dataLen > 0 ? Outcome::Ok : Outcome::Failed;
  }
  return Outcome::Unreachable;
}

// ------------------------------------------------------------------ discover (tasks p3.5-39, 40, 41)

Outcome JobRunner::learned(const ClaimedJob& job, Context& ctx, LoginResult from, const char* source,
                           size_t& dataLen, bool keepsNothing) {
  (void)job;
  // **The route, when one came back with the reply.** A discover reaches this only with a path in
  // hand; a `route.flood` reaches it for an answered login whatever the reply taught (task
  // p1.29-86), and `DiscoverResult.Path` is a nullable record - so a result with no route is the
  // tier alone and the `path` object is left out, which is what the writer does for `false`.
  const bool hasPath = mesh_->hasPath();
  const int hopCount = hasPath ? mesh_->describePath(g_pathHops, kMaxClaimPathHops) : 0;
  for (int h = 0; h < hopCount; h++) g_pathPtrs[h] = g_pathHops[h];
  // **And the way home, where the reply came flooded** (task p1.34-98). `hops` above is the way
  // out, which is what the reply's payload named; this is the reply's **own** packet path, in the
  // order it travelled and at the width it arrived in. A reply that did not come flooded proved
  // none and the member is left out - a claim's `path.home` is not reported, because the server
  // is the one that said it.
  const bool hasHome = mesh_->wayHome() == WayHome::Flood;
  const int homeCount = hasHome ? mesh_->describeWayHome(g_homeHops, kMaxClaimPathHops) : 0;
  for (int h = 0; h < homeCount; h++) g_homePtrs[h] = g_homeHops[h];
  if (hasPath) {
    g_log.add("path of %d hop(s), learned from the %s", hopCount, source);
  } else {
    g_log.add("the login was answered and no route came back with its reply");
  }
  if (hasHome) {
    g_log.add("the reply itself came home by %d hop(s), which is the way home", homeCount);
  }
  const uint32_t learnedAt = hasPath ? clock_->now() : 0;
  if (ctx.grantedBelowClass) {
    // The route is real and is reported; the job is unauthorized, because the grant that would
    // follow would fail at this same login (task p3.5-41).
    g_log.add("the path is reported; the job is unauthorized, because an admin job that follows would fail at this "
              "same login");
    dataLen = writeDiscoverResult(hasPath, g_pathPtrs, hopCount, hasHome, g_homePtrs, homeCount, source, learnedAt,
                                  permissionName(ctx.grantedRole), g_data, kDataCap);
    return dataLen > 0 ? Outcome::Unauthorized : Outcome::Failed;
  }
  if (ctx.hasSession) {
    if (keepsNothing) {
      // **The session this login opened is already gone** (task p1.29-86): the handler dropped it
      // before this, so the next job for this repeater logs in afresh - told the way back along
      // its claim's path first, and then the login along that path - rather than reusing a session
      // the repeater has forgotten the way home to.
      g_log.add("logged in as %s, and the session is dropped: the next job for this repeater is told the way back "
                "along its claim's path and logs in along it",
                permissionName(ctx.sessionRole));
    } else {
      // The session's own tier, not the word "admin": a discover at the guest door opens a guest
      // one (task p1.4-14), and the association step reads the level the reply granted.
      g_log.add("the %s session is open for %lu s: the next job for this repeater logs in again only if it has gone",
                permissionName(ctx.sessionRole), static_cast<unsigned long>(SessionStore::kLifetimeMs / 1000));
    }
    dataLen = writeDiscoverResult(hasPath, g_pathPtrs, hopCount, hasHome, g_homePtrs, homeCount, source, learnedAt,
                                  permissionName(ctx.sessionRole), g_data, kDataCap);
    return dataLen > 0 ? Outcome::Ok : Outcome::Failed;
  }
  if (from == LoginResult::Refused) {
    g_log.add("the login was refused, which still taught the path - but an admin job through this exit node needs a "
              "password this repeater accepts");
  }
  dataLen = writeDiscoverResult(hasPath, g_pathPtrs, hopCount, hasHome, g_homePtrs, homeCount, source, learnedAt,
                                nullptr, g_data, kDataCap);
  return dataLen > 0 ? Outcome::Ok : Outcome::Failed;
}

Outcome JobRunner::runDiscover(const ClaimedJob& job, Context& ctx, size_t& dataLen) {
  // Why this order (25 September 2026, task p3.5-39): a login that is answered - accepted or
  // refused - proves the path in both directions and costs the transaction the association flow
  // needs next anyway; a flooded login's reply comes back along a path and teaches it; and the
  // path-discovery request is what a v1.17.1 repeater ten metres away forwarded twice and never
  // answered, so it is the last resort. Which login (task p3.5-40): the admin password, because
  // a login with none is the ACL login, and a repeater that has not granted our key an entry
  // answers that with nothing at all. At class `guest` - the guest door's pairing step, which
  // the server sends at that class since its task p4.7-94 (task p1.4-14) - it is the guest
  // password the claim carried, or, for a pair the door made at its empty form, the blank login
  // of the empty door itself, which a repeater with no guest password answers at guest.
  //
  // The whole handler is **one** flooded transaction (agent/FloodScope.h): a discover that floods
  // twice - the login for the path its reply comes back along, and then the path-discovery
  // request - sends the first scoped and the second unscoped while `flood.unscoped` is `retry`,
  // and which of them was answered is what the counts on `status` are made of.
  const FloodTransaction transaction(flood_);
  const char* material = loginMaterial(job);
  if (material != nullptr) {
    if (mesh_->hasPath()) {
      char what[80];
      std::snprintf(what, sizeof what, "login along the path the server holds (%u hop(s)), which verifies it",
                    static_cast<unsigned>(mesh_->pathHopCount()));
      const LoginResult direct = loginOnce(job, ctx, material, what);
      if (direct == LoginResult::Ok || direct == LoginResult::Refused) {
        return learned(job, ctx, direct, kPathSourceLogin, dataLen);
      }
      if (direct == LoginResult::Failed || direct == LoginResult::Timeout) {
        dataLen = writeDiscoverResult(false, nullptr, 0, false, nullptr, 0, nullptr, 0, nullptr, g_data, kDataCap);
        return direct == LoginResult::Failed ? Outcome::Failed : Outcome::Timeout;
      }
      // Silence: the path may be stale, so it goes and the next login floods. A flood that is
      // answered writes a fresh one; the next claim brings the server's path back anyway.
      mesh_->forgetPath();
      g_log.add("nothing came back along it: the path is cleared, so the next login floods");
    }

    const LoginResult flooded = loginOnce(job, ctx, material, "flooded login, for the path its reply comes back along");
    if (flooded == LoginResult::Failed || flooded == LoginResult::Timeout) {
      dataLen = writeDiscoverResult(false, nullptr, 0, false, nullptr, 0, nullptr, 0, nullptr, g_data, kDataCap);
      return flooded == LoginResult::Failed ? Outcome::Failed : Outcome::Timeout;
    }
    if (flooded == LoginResult::Ok || flooded == LoginResult::Refused) {
      if (mesh_->hasPath()) return learned(job, ctx, flooded, kPathSourceLogin, dataLen);
      g_log.add("the login was answered but no path came back with the reply");
    }
  }

  // The last resort, and the reason this handler exists: what the field found a v1.17.1
  // repeater forwarding and never answering. One try only - a login has already gone unanswered
  // by now (or the claim carried nothing to log in with), so a second flood of a different shape
  // is not worth two.
  if (!spend(job, ctx)) {
    dataLen = writeDiscoverResult(false, nullptr, 0, false, nullptr, 0, nullptr, 0, nullptr, g_data, kDataCap);
    return Outcome::Timeout;
  }
  uint32_t tag = 0;
  const FloodMode mode = scopeTheNextSend();
  const SendResult sent = mesh_->sendDiscovery(tag);
  noteSend(sent, mode);
  ctx.rememberTag(tag);  // a request of this job's, like any other (task p1.10-47)
  if (sent == SendResult::Failed) {
    g_log.add("path discovery request: the packet could not be built");
    dataLen = writeDiscoverResult(false, nullptr, 0, false, nullptr, 0, nullptr, 0, nullptr, g_data, kDataCap);
    return Outcome::Failed;
  }
  char shape[96];
  describeSend(sent, mode, shape, sizeof shape);
  const uint32_t started = millis();
  if (mesh_->awaitReply(tag, requestWaitMs(job), pump_) && mesh_->hasPath()) {
    flood_.answered();
    ctx.hasRtt = true;
    ctx.rttMs = static_cast<int>(millis() - started);
    char came[160];
    noteReplyRoute(ctx, shape, came, sizeof came);
    g_log.add("path discovery request, the last resort (some firmware never answers it): ok (%s, %lu ms)", came,
              static_cast<unsigned long>(ctx.rttMs));
    return learned(job, ctx, LoginResult::NoReply, kPathSourceDiscovery, dataLen);
  }
  g_log.add("path discovery request, the last resort (some firmware never answers it): no reply (%s)", shape);
  dataLen = writeDiscoverResult(false, nullptr, 0, false, nullptr, 0, nullptr, 0, nullptr, g_data, kDataCap);
  return Outcome::Unreachable;
}

// ------------------------------------------------------------------ route.flood (task p1.29-86)

// **One flooded login, because somebody asked for one.**
//
// A route survey (meshmaster.dk's pile 4.58, its task p4.58-282 - the same contract text as this
// repository's task file) asks an exit node once an hour for a day which way a flood gets to a
// repeater. Nothing this board had answered exactly that. A `discover` tries the claim's path
// first and floods only when that is not answered - on 9 December the discover through Sunds
// never flooded, because its first try came back - and when a discover does flood it floods
// twice, the login and then the path-discovery request, the second one unscoped while
// `flood.unscoped` is `retry`.
//
// So this handler is one login, flooded, and nothing else on the air:
//
//   no try along a path   the mesh holds none when the login goes out, whatever the claim carried
//                         (the contract says such a claim carries no path, and one that carries
//                         one all the same is flooded all the same - a login along a path would
//                         answer a different question)
//   no second try         not answered is the end of the job: `unreachable`, no re-login, no
//                         path-discovery request. `flood.unscoped` has nothing to say here,
//                         because there is no second flood for it to unscope
//   nothing kept          the session this login opened is dropped, and so is one held for this
//                         repeater before it. The next job for it starts from its own claim
//   nothing counted       no `FloodTransaction` is opened, and `FloodPolicy::end()` - the only
//                         thing that moves one of the three counts - is what a transaction calls.
//                         The counts say whether *this board's own* unscoped try still earns its
//                         airtime (agent/FloodScope.h); a flood a survey scoped says nothing
//                         about that
//
// The scope is the payload's, for this one send, or this board's own when the payload named none.
Outcome JobRunner::runRouteFlood(const ClaimedJob& job, Context& ctx, size_t& dataLen) {
  // **Whatever the pair has.** `beginJob` has already taken the claim's path, because every job
  // of every type goes through the same door; this is where it goes again.
  if (mesh_->hasPath()) {
    mesh_->forgetPath();
    g_log.add("the claim carried a path and it is ignored: this job is one flooded login and the route its reply "
              "comes back by");
  }
  // A session held for this repeater goes **before** the login rather than after it: this login
  // reuses nothing and this job leaves nothing, so the one that was there has no part in either.
  sessions_.invalidate(job.repeaterKey);

  const char* material = loginMaterial(job);
  if (material == nullptr) return Outcome::Unauthorized;  // class admin with no password; not a class of this type

  // **The scope, for this one send.** A name in the payload goes to the mesh through the one seam
  // that takes one (IMesh::scopeTheNextFloodAs) and is asked for **before** anything goes out: a
  // mesh that cannot send in a named scope - the seam's default, which is what a firmware built
  // on this library has until it implements it - and a name that is no region's are the same
  // answer, and for either nothing is sent at all. A measurement made in the wrong scope would be
  // worse than no measurement.
  if (job.hasFloodScope && !mesh_->scopeTheNextFloodAs(job.floodScope)) {
    g_log.add("this exit node cannot flood in the scope the job named ('%s'): nothing was sent, and this board's own "
              "scope is untouched",
              job.floodScope);
    dataLen = writeDiscoverResult(false, nullptr, 0, false, nullptr, 0, nullptr, 0, nullptr, g_data, kDataCap);
    return Outcome::Unsupported;
  }
  // Scoped while this lives, and the name dropped when it dies - sent or not.
  const NamedFloodScope named(*this, job.hasFloodScope ? job.floodScope : nullptr);

  // **From here the job is at its login** (task p1.7-28), which is what `failedAt` is for: this
  // handler does not go through ensureSession(), where every other job's stage is set, because it
  // reuses no session and opens none to keep - so it says so itself, and it says it here, after
  // the two roads that send nothing at all (no material, and a scope this board cannot flood in)
  // have already turned back without a `failedAt`.
  ctx.stage = Context::Stage::Login;
  const LoginResult flooded =
      loginOnce(job, ctx, material, "flooded login, for the route its reply comes back along");
  // **And the session this login opened.** Dropped here and not at the end of the job, so that
  // every road out of this handler leaves the same nothing behind.
  sessions_.invalidate(job.repeaterKey);
  if (flooded == LoginResult::Failed || flooded == LoginResult::Timeout) {
    dataLen = writeDiscoverResult(false, nullptr, 0, false, nullptr, 0, nullptr, 0, nullptr, g_data, kDataCap);
    return flooded == LoginResult::Failed ? Outcome::Failed : Outcome::Timeout;
  }
  if (flooded == LoginResult::Ok || flooded == LoginResult::Refused) {
    // `ok` is what the contract calls an answered login, and the result is a discover's, written
    // by a discover's own code: the route the reply came back by, and the tier it was answered at.
    return learned(job, ctx, flooded, kPathSourceLogin, dataLen, /*keepsNothing=*/true);
  }
  // Silence, which on stock firmware is also a password it would not take: `unreachable`, and the
  // job is over.
  dataLen = writeDiscoverResult(false, nullptr, 0, false, nullptr, 0, nullptr, 0, nullptr, g_data, kDataCap);
  return Outcome::Unreachable;
}

// ------------------------------------------------------------------ acl.set (CONFIGURATION §8, task p4.1-60)

Outcome JobRunner::runAclSet(const ClaimedJob& job, Context& ctx, size_t& dataLen) {
  if (!job.hasAclSet || job.aclSetKey[0] == '\0' || job.aclSetLevel < 0 || job.aclSetLevel > 3) {
    g_log.add("acl.set needs a public key and a level 0..3");
    return Outcome::Failed;
  }
  const Outcome session = ensureSession(job, ctx);
  if (session != Outcome::Ok) return session;
  if (ctx.sessionRole != kPermAdmin) {
    g_log.add("logged in as %s: setperm needs admin", permissionName(ctx.sessionRole));
    return Outcome::Unauthorized;
  }

  std::snprintf(g_command, sizeof g_command, "setperm %s %d", job.aclSetKey, job.aclSetLevel);
  char what[48];
  std::snprintf(what, sizeof what, "cli 'setperm %.12s... %d'", job.aclSetKey, job.aclSetLevel);

  if (!sameKey(job.aclSetKey, publicKey_)) {
    // Somebody else's key. The line does not touch our own entry, so the session is still admin
    // after it and the bounded retry of EXIT-NODES §5 can be answered: the line goes out as it
    // always did. (An association's grant and its revoke are always this exit node's own key -
    // EXIT-NODES §4.1 step 3 - so this is the branch nothing of meshmaster.dk takes.)
    const Outcome sent = cliLine(job, ctx, what, g_command, mayBeSentAgain(ctx, g_command, true));
    if (sent != Outcome::Ok) {
      dataLen = writeAclSetResult(job.aclSetKey, job.aclSetLevel, false, nullptr, g_data, kDataCap);
      return sent;
    }
    trimInPlace(g_cliReply);
    g_log.add("the repeater answered '%s'", g_cliReply);
    const bool confirmed = startsWithOk(g_cliReply);
    dataLen = writeAclSetResult(job.aclSetKey, job.aclSetLevel, confirmed, g_cliReply, g_data, kDataCap);
    if (dataLen == 0) return Outcome::Failed;
    return confirmed ? Outcome::Ok : Outcome::Failed;
  }

  // **Our own key: the line is sent once and its silence checked with a blank login** (task
  // p1.10-48, writeOwnEntry above). The entry the line writes is this session, so a retry of it
  // reaches a repeater that has just stopped seeing this key as admin.
  const OwnEntryWrite wrote = writeOwnEntry(job, ctx, g_command, job.aclSetLevel, what);
  ctx.aclRestoreDone = true;  // no second setperm follows this one: the command is the level
  if (!wrote.wentOut) {
    // Nothing went out, so there is nothing for the server to settle and this result carries no
    // `AclSetResult` at all: it is there with `confirmed: false` **exactly** when the line went
    // out, which is what meshmaster.dk's p4.32-188 reads to tell a grant that may be on the
    // device from one that cannot be.
    g_log.add("the line never went out, so this exit node's own entry is untouched and this result carries no "
              "grant to settle (task p1.10-48)");
    return wrote.sent;
  }
  // The repeater answered the line and did nothing (`Err - ...`): the entry is where it was, and
  // this session is still the admin one that sent the line. Anything else - the line confirmed,
  // or its fate unknown - leaves a session this board must not spend as admin again.
  const bool refused = wrote.sent == Outcome::Ok && !wrote.confirmed;
  if (!refused) {
    // **A grant drops the session** (EXIT-NODES §4.1 steps 3 and 4, task p1.10-48): after a
    // confirmed `acl.set` on our own key the session is not kept, so the verify that follows
    // logs in with this board's own key - which is the thing that verify exists to prove, and
    // the transaction the spec prices for it. On meshmaster.dk's job 26077 it reused the grant's
    // session instead (*session reused (acl, read-only, 146 s old)*) and the pair went active as
    // *acl login ok* with no login made. After a revoke there is no entry to log in with at all,
    // and after a line whose fate is unknown a kept admin session would be a guess.
    sessions_.invalidate(job.repeaterKey);
    ctx.hasSession = false;
    g_log.add("the entry set is this exit node's own: the session is %s, so the next job for this repeater logs in "
              "by key (task p1.10-48)",
              job.aclSetLevel == 0 ? "gone with the entry" : "not kept");
  }
  dataLen = writeAclSetResult(job.aclSetKey, job.aclSetLevel, wrote.confirmed,
                              g_cliReply[0] == '\0' ? nullptr : g_cliReply, g_data, kDataCap);
  if (dataLen == 0) return Outcome::Failed;
  if (wrote.confirmed) return Outcome::Ok;
  // The line went out and nothing confirms it: `unreachable` with `confirmed: false`, which is
  // the grant meshmaster.dk's p4.32-188 carries on to the verify rather than failing outright. A
  // line the repeater refused is `failed`, as it always was.
  return refused ? Outcome::Failed : wrote.sent;
}

// ------------------------------------------------------------------ config.read (CONFIGURATION §3, §8)

Outcome JobRunner::readRegions(const ClaimedJob& job, Context& ctx, ConfigSnapshot& snapshot) {
  // Two commands, because the firmware prints the map in one and the default scope in another
  // (task p4-57): `region` is RegionMap::exportTo into 160 characters, and `region default` is
  // the scope a `region load` clears, which is why it is part of the value.
  Outcome got = cliLine(job, ctx, "cli 'region'", kRegionListCommand, mayBeSentAgain(ctx, kRegionListCommand, true));
  if (got != Outcome::Ok) return got;
  std::memcpy(g_regionListing, g_cliReply, sizeof g_regionListing);

  const char* start = g_regionListing;
  while (*start == ' ' || *start == '\t' || *start == '\r' || *start == '\n') start++;
  char line[kMaxConfigRawLen + 1];
  if (*start != '*') {
    // RegionMap::exportTo always starts at the wildcard root; anything else is a firmware that
    // does not know the command (`Unknown command` is a reply, not silence) or a reply this
    // version cannot read. No evidence, and the snapshot says so.
    trimInPlace(g_regionListing);
    std::snprintf(line, sizeof line, "%s: %.160s", kRegionListCommand, g_regionListing);
    snapshot.addRaw(line);
    return Outcome::Ok;
  }
  if (regionListingIsTruncated(g_regionListing)) {
    g_log.add("the region listing filled the firmware's 160-character buffer: no hierarchy is stored from this read");
    snapshot.addRaw(kRegionTruncatedLine);
    return Outcome::Ok;
  }

  got = cliLine(job, ctx, "cli 'region default'", kRegionDefaultCommand,
                mayBeSentAgain(ctx, kRegionDefaultCommand, true));
  if (got != Outcome::Ok) return got;
  char scope[kMaxConfigKeyLen + 1];
  if (!regionDefaultOf(g_cliReply, scope, sizeof scope)) {
    trimInPlace(g_cliReply);
    std::snprintf(line, sizeof line, "%s: %.160s", kRegionDefaultCommand, g_cliReply);
    snapshot.addRaw(line);
  }
  if (regionValue(g_regionListing, g_cliReply, g_regionValue, sizeof g_regionValue)) {
    snapshot.put(kRegionsKey, g_regionValue);
  }
  return Outcome::Ok;
}

Outcome JobRunner::readAccessList(const ClaimedJob& job, Context& ctx, ConfigSnapshot& snapshot) {
  // The ACL is a binary request and not a `get` (task p3.5-43): `get acl` is answered on the
  // repeater's local serial console alone. Admin only; both reserved bytes zero.
  const uint8_t data[2] = {0, 0};
  const Outcome got = request(job, ctx, "access-list request (the ACL)", kReqTypeGetAccessList, data,
                              sizeof data);
  if (got != Outcome::Ok) {
    if ((got == Outcome::Unreachable || got == Outcome::Timeout) && snapshot.valuesRead() > 0) {
      // No answer, and keys were read before it (task p4-49): the ACL is the one key whose
      // silence the firmware guarantees for a repeater that is perfectly reachable - a session
      // below admin, a firmware without the request, an ACL of 24 entries or more - so the read
      // stands, with no ACL, which is no evidence either way.
      g_log.add("no reply to the access-list request after %d keys were read: no ACL in this snapshot, and no "
                "evidence either way",
                snapshot.valuesRead());
      snapshot.addRaw(kAclSilentLine);
      return Outcome::Ok;
    }
    return got;
  }
  const MeshReply& reply = mesh_->reply();
  int count = 0;
  if (!parseAccessList(reply.data, reply.len, g_acl, kAccessListMaxEntries, count)) {
    // Something after the list that is not the padding it should be: these are not the bytes
    // this reader knows, and a short list is what revokes an association. Read no ACL.
    g_log.add("the access-list reply is not the layout this agent reads: no ACL was read from it");
    snapshot.addRaw(kAclUnreadableLine);
    return Outcome::Ok;
  }
  accessListTokens(g_acl, count, snapshot.acl, sizeof snapshot.acl);
  snapshot.hasAcl = true;
  g_log.add("the ACL has %d entr%s", count, count == 1 ? "y" : "ies");
  if (count >= kAccessListMaxEntries) {
    // A reply at the packet's ceiling: a key absent from it may never have fitted.
    snapshot.addRaw(kAclFullLine);
  }
  return Outcome::Ok;
}

Outcome JobRunner::runConfigRead(const ClaimedJob& job, Context& ctx, size_t& dataLen) {
  ConfigSnapshot& snapshot = g_snapshot;
  snapshot.clear();

  const Outcome session = ensureSession(job, ctx);
  if (session != Outcome::Ok) return session;
  if (ctx.sessionRole != kPermAdmin) {
    // The login *succeeded*, so this is not `unauthorized` at any class but admin: that outcome
    // means a refused login, and at class acl the server reads it as "the entry is gone". A `get`
    // is a CLI command the 1.17 firmware answers to admin alone.
    g_log.add("logged in as %s: this firmware answers CLI commands (get) to admin only", permissionName(ctx.sessionRole));
    return job.credentialClass == CredentialClass::Admin ? Outcome::Unauthorized : Outcome::Unsupported;
  }

  const char* const* keys = kDefaultConfigKeys;
  int keyCount = kDefaultConfigKeyCount;
  const char* asked[kMaxConfigKeys];
  if (job.hasConfigKeys) {
    for (int i = 0; i < job.configKeyCount; i++) asked[i] = job.configKeys[i];
    keys = asked;
    keyCount = job.configKeyCount;
  }
  bool wantsAcl = false;
  bool wantsRegions = false;
  for (int i = 0; i < keyCount; i++) {
    if (std::strcmp(keys[i], kAclKey) == 0) wantsAcl = true;
    if (std::strcmp(keys[i], kRegionsKey) == 0) wantsRegions = true;
  }
  // **`facts: false`** (task p1.39-107): the keys and nothing after them. The firmware and the
  // board were known before this read, and each line after a key is one more answer that has to
  // come home for the key's value to count - a line that is not answered ends the read. The
  // snapshot's `firmware` and `board` then stay empty, and an empty one is not written.
  const int extraCount = job.configFacts ? kConfigReadExtraCount : 0;
  g_log.add("%d key(s), %s list%s", keyCount, job.hasConfigKeys ? "the claim's" : "the default",
            job.configFacts ? "" : ", and no ver and no board: the claim says facts false");

  // `regions` first, as the .NET handler reads it, so the two snapshots have the same order.
  if (wantsRegions) {
    const Outcome got = readRegions(job, ctx, snapshot);
    if (got != Outcome::Ok) {
      dataLen = writeConfigReadResult(snapshot, g_data, kDataCap);
      return got;
    }
  }

  char command[kMaxConfigKeyLen + 8];
  char what[kMaxConfigKeyLen + 16];
  char line[kMaxConfigRawLen + 1];
  for (int i = 0; i < keyCount + extraCount; i++) {
    const bool extra = i >= keyCount;
    const char* key = extra ? kConfigReadExtras[i - keyCount] : keys[i];
    if (!extra && (std::strcmp(key, kAclKey) == 0 || std::strcmp(key, kRegionsKey) == 0)) continue;
    if (extra) {
      std::snprintf(command, sizeof command, "%s", key);
    } else {
      std::snprintf(command, sizeof command, "get %s", key);
    }
    std::snprintf(what, sizeof what, "cli '%s'", command);
    const Outcome got = cliLine(job, ctx, what, command, mayBeSentAgain(ctx, command, true));
    if (got != Outcome::Ok) {
      dataLen = writeConfigReadResult(snapshot, g_data, kDataCap);
      return got;
    }
    trimInPlace(g_cliReply);
    if (extra && std::strcmp(key, "ver") == 0) {
      // `ver` is "v1.17.1 (Build: 27 Sep 2025)"; the snapshot keeps the first 64 characters.
      std::snprintf(snapshot.firmware, sizeof snapshot.firmware, "%.*s", static_cast<int>(kMaxConfigTextLen), g_cliReply);
    } else if (extra) {
      std::snprintf(snapshot.board, sizeof snapshot.board, "%.*s", static_cast<int>(kMaxConfigTextLen), g_cliReply);
    } else if (const char* value = cliReplyValue(g_cliReply)) {
      snapshot.put(key, value);
    } else {
      // A refusal or an unknown key (`??: <key>`), kept verbatim so nothing the repeater said
      // is lost (CONFIGURATION §3). A raw line is the command, a colon and up to 160 characters.
      std::snprintf(line, sizeof line, "%.36s: %.160s", command, g_cliReply);
      snapshot.addRaw(line);
    }
  }

  if (wantsAcl) {
    const Outcome got = readAccessList(job, ctx, snapshot);
    if (got != Outcome::Ok) {
      dataLen = writeConfigReadResult(snapshot, g_data, kDataCap);
      return got;
    }
  }

  // The session's last command, and this result says what became of it (task p4.1-60): the ACL
  // just read lists our own key at admin, because this read's login put it there, and the server
  // must not read that as a session that died before its restore. Where the claim says this key
  // should hold **nothing** that command is its removal (task p1.10-50), and `aclRestored` is then
  // whether the key came off - the same question asked of the same entry.
  const int restored = restoreAcl(job, ctx, Outcome::Ok);
  snapshot.hasAclRestored = restored >= 0;
  snapshot.aclRestored = restored == 1;
  dataLen = writeConfigReadResult(snapshot, g_data, kDataCap);
  return dataLen > 0 ? Outcome::Ok : Outcome::Failed;
}

// ------------------------------------------------------------------ config.apply (CONFIGURATION §5, tasks p4-53, p4-57)

// The apply engine's exchange over this runner: one CLI line on the air per call, the sender
// timestamp from the RTC's unique second, the regions read the config read has, and the job's
// log. The engine decides what is sent and what a reply means; this puts it on the air once.
class JobRunner::ApplyOnTheAir : public ApplyExchange {
 public:
  ApplyOnTheAir(JobRunner& runner, const ClaimedJob& job, Context& ctx) : runner_(runner), job_(job), ctx_(ctx) {}

  Sent send(const ApplySend& s, char* reply, size_t cap) override {
    reply[0] = '\0';
    if (!s.awaitReply) {
      // A line the firmware answers with nothing: sent, and the mesh pumped so it leaves the
      // radio before the next one is queued behind it. One transaction, as the .NET agent
      // counts it.
      if (!runner_.spend(job_, ctx_, s.escape)) return Sent::LeaseOut;
      uint32_t timestamp = 0;
      const SendResult sent = runner_.mesh_->sendCli(s.line, false, timestamp);
      if (sent == SendResult::Failed) {
        runner_.scratch_.log.add("%s: the packet could not be built", s.what);
        return Sent::NotSent;
      }
      runner_.scratch_.log.add("%s: sent (%s)", s.what, sent == SendResult::Direct ? "direct" : "flood");
      runner_.idle(kLineSettleMs);
      return Sent::Answered;
    }
    switch (runner_.cliLine(job_, ctx_, s.what, s.line, s.retry, nullptr, false, s.escape)) {
      case Outcome::Ok:
        std::snprintf(reply, cap, "%s", runner_.scratch_.cliReply);
        return Sent::Answered;
      case Outcome::Unreachable: return Sent::NoReply;
      case Outcome::Timeout: return Sent::LeaseOut;
      case Outcome::Failed: return Sent::NotSent;
      default:
        // The session went and the re-login a retry makes was refused: nothing more will be
        // answered on it, which to the sequence is the silence it is.
        return Sent::NoReply;
    }
  }

  // 0: the mesh draws every line's sender timestamp at the send and hands it back (IMesh::sendCli,
  // task p1.5-15), so the engine's series is the host test's alone. Before this the engine drew
  // it here, from the same uniqueTime() the mesh draws from now - the frames are the same.
  uint32_t nextTimestamp() override { return 0; }

  bool readRegions(ConfigSnapshot& snapshot) override { return runner_.readRegions(job_, ctx_, snapshot) == Outcome::Ok; }

  void log(const char* line) override { runner_.scratch_.log.add("%s", line); }

 private:
  JobRunner& runner_;
  const ClaimedJob& job_;
  Context& ctx_;
};

Outcome JobRunner::runConfigApply(const ClaimedJob& job, Context& ctx, size_t& dataLen) {
  if (job.apply.refused) {
    g_log.add("%s", job.apply.refusedWhy);
    return Outcome::Failed;
  }
  if (job.apply.commandCount == 0) {
    g_log.add("config.apply carries no plan: nothing to send");
    return Outcome::Failed;
  }
  const Outcome session = adminSession(job, ctx);
  if (session != Outcome::Ok) return session;
  // **The claim's ask, before any of the plan is on the air** (task p1.33-96): an apply's first
  // console line is `region load` itself, which the firmware answers with nothing and which is
  // therefore pushed without waiting - the one console line of this firmware that does not pass
  // through `cliLine`. The plan follows whatever the closing line came to (task p1.36-102): three
  // silences are what a lossy path sounds like, and the apply's **own** closing line at the end of
  // its region sequence is the later and better evidence about this console.
  openTheConsole(job, ctx);

  g_log.add("apply plan %s: %d command(s), single attempt, stop at the first refusal or silence",
            job.apply.planHash[0] != '\0' ? job.apply.planHash : "(no hash)", job.apply.commandCount);
  ApplyOnTheAir air(*this, job, ctx);
  const ApplyRun run = mm::runConfigApply(job.apply, air, g_applyOutcome, g_snapshot);
  // What the engine's own closing line came to is this job's (task p1.33-96): the apply is the
  // later evidence about this console, so it wins over anything the claim's ask found before it.
  if (g_applyOutcome.regionLoad.has) ctx.regionLoad = g_applyOutcome.regionLoad;
  dataLen = writeConfigApplyResult(job.apply, g_applyOutcome, g_snapshot, g_data, kDataCap);
  if (dataLen == 0) return Outcome::Failed;
  if (run == ApplyRun::Unreachable) return Outcome::Unreachable;
  if (run == ApplyRun::Timeout) return Outcome::Timeout;
  return run == ApplyRun::Ok ? Outcome::Ok : Outcome::Failed;
}

// ------------------------------------------------------------------ cli, advert.request, clock.sync (task p4-54)

Outcome JobRunner::runCli(const ClaimedJob& job, Context& ctx, size_t& dataLen) {
  if (!job.hasCliCommand || job.cliCommandTooLong) {
    g_log.add("cli carries no command, more than one line, or one too long: nothing is sent");
    return Outcome::Failed;
  }
  const Outcome session = adminSession(job, ctx);
  if (session != Outcome::Ok) return session;

  // Sent as it was given: the blocked list is the server's, enforced on the payload before the
  // job exists, and an agent is not where a security rail lives. **Once, unless it is a line that
  // may be repeated** (`mayBeSentAgain`): what only asks and the two adverts go up to three times
  // in every job since task p1.38-105, and a line that changes something goes once in a job that
  // logs in.
  char what[kMaxCliCommandLen + 8];
  std::snprintf(what, sizeof what, "cli '%s'", job.cliCommand);
  // The caller's own rule is still *once* - `false`, which `TheWritesOnTheBoard.EveryWriteIsSentOnce`
  // reads off this very call - and the table is what says otherwise of a line that only asks.
  const Outcome sent = cliLine(job, ctx, what, job.cliCommand, mayBeSentAgain(ctx, job.cliCommand, false));
  if (sent == Outcome::Ok) {
    trimInPlace(g_cliReply);
    const bool hardError = cliReplyIsHardError(g_cliReply);
    g_log.add("the repeater %s '%s': %s", hardError ? "refused" : "answered", job.cliCommand, g_cliReply);
    dataLen = writeCliResult(job.cliCommand, g_cliReply, g_data, kDataCap);
    if (dataLen == 0) return Outcome::Failed;
    return hardError ? Outcome::Failed : Outcome::Ok;
  }
  if (sent == Outcome::Unreachable) {
    // For a `set` this is §5a's lost reply, and the server settles it against the next read.
    if (mayBeSentAgain(ctx, job.cliCommand, false)) {
      g_log.add("no reply to '%s' at any of its %d tries - the command may or may not have run", job.cliCommand,
                kMaxTries);
    } else {
      g_log.add("no reply to '%s' - the command may or may not have run; not sent again", job.cliCommand);
    }
  }
  dataLen = writeCliResult(job.cliCommand, nullptr, g_data, kDataCap);
  return sent;
}

Outcome JobRunner::runAdvertRequest(const ClaimedJob& job, Context& ctx, size_t& dataLen) {
  // `advert` floods (CommonCLI::handleCommand at a2921870, src/helpers/CommonCLI.cpp:206-209:
  // sendSelfAdvertisement(1500, true), answered `OK - Advert sent`), which is what refreshes
  // everyone's paths; `advert.zerohop` (202-205) reaches the direct neighbours only.
  const char* command = job.advertFlood ? "advert" : "advert.zerohop";
  const Outcome session = adminSession(job, ctx);
  if (session != Outcome::Ok) return session;

  char what[32];
  std::snprintf(what, sizeof what, "cli '%s'", command);
  const Outcome sent = cliLine(job, ctx, what, command, mayBeSentAgain(ctx, command, false));
  if (sent == Outcome::Ok) {
    trimInPlace(g_cliReply);
    const bool confirmed = cliReplyIsConfirmed(g_cliReply);
    g_log.add("'%s': %s", command, g_cliReply);
    dataLen = writeAdvertRequestResult(confirmed, g_cliReply, g_data, kDataCap);
    if (dataLen == 0) return Outcome::Failed;
    return confirmed ? Outcome::Ok : Outcome::Failed;
  }
  if (sent == Outcome::Unreachable) {
    g_log.add("no reply to '%s'; the advert may have gone out all the same, and the observations will say", command);
  }
  dataLen = writeAdvertRequestResult(false, nullptr, g_data, kDataCap);
  return sent;
}

Outcome JobRunner::runClockSync(const ClaimedJob& job, Context& ctx, size_t& dataLen) {
  // `time <unix>` (CommonCLI.cpp:228-238) rather than `clock sync` (210-219): both refuse to
  // go backwards, but with `time` the value set is in the command line and in the result, not
  // only in a frame field nobody stores. The value is this board's clock - SNTP, or the
  // server's time until SNTP answers - and a board with no time yet has nothing to set.
  //
  // **The question is whether the time came off the network, not whether there is one**
  // (task p1.39-108). A clock kept across a reset is a time nothing has checked yet, and
  // because `time` refuses to go backwards a repeater set ahead from it cannot be set back by
  // this same line: the one mistake here that the next sync does not mend. So such a board
  // ends the job as a board with no time does - nothing sent, no login spent - and the log
  // says which of the two it was by the clock's own word for its source.
  if (!clock_->fromNetwork()) {
    g_log.add("this board's time is not the network's yet (%s): nothing to set the repeater's from",
              clock_->sourceName());
    return Outcome::Failed;
  }
  const Outcome session = adminSession(job, ctx);
  if (session != Outcome::Ok) return session;

  const uint32_t setTo = clock_->now();
  char command[24];
  std::snprintf(command, sizeof command, "time %lu", static_cast<unsigned long>(setTo));
  char what[40];
  std::snprintf(what, sizeof what, "cli '%s'", command);
  const Outcome sent = cliLine(job, ctx, what, command, mayBeSentAgain(ctx, command, false));
  if (sent == Outcome::Ok) {
    trimInPlace(g_cliReply);
    const bool confirmed = cliReplyIsConfirmed(g_cliReply);
    g_log.add("'%s' (%s): %s", command, clock_->sourceName(), g_cliReply);
    dataLen = writeClockSyncResult(setTo, false, 0, confirmed, g_cliReply, g_data, kDataCap);
    if (dataLen == 0) return Outcome::Failed;
    return confirmed ? Outcome::Ok : Outcome::Failed;
  }
  if (sent == Outcome::Unreachable) g_log.add("no reply to '%s' (%s)", command, clock_->sourceName());
  dataLen = writeClockSyncResult(setTo, false, 0, false, nullptr, g_data, kDataCap);
  return sent;
}

// ------------------------------------------------------------------ password.set (CONFIGURATION §7, task p4-55)

Outcome JobRunner::runPasswordSet(const ClaimedJob& job, Context& ctx, size_t& dataLen) {
  const char* field = passwordFieldName(job.passwordField);
  if (job.passwordField == PasswordField::None) {
    g_log.add("password.set names no credential field: nothing is sent");
    dataLen = writePasswordSetResult("", false, false, nullptr, g_data, kDataCap);
    return Outcome::Failed;
  }
  if (!job.credential.hasNewPassword) {
    g_log.add("the claim carried no new password: nothing is sent");
    dataLen = writePasswordSetResult(field, false, false, nullptr, g_data, kDataCap);
    return Outcome::Failed;
  }
  if (job.credential.newPasswordCut) {
    // The firmware keeps fifteen bytes (`char password[16]` in NodePrefs at a2921870): a value
    // it would cut is a lock-out, because the server would store what was sent and the repeater
    // what it kept.
    g_log.add("the new password is longer than %u bytes and the firmware keeps %u: nothing is sent, because a cut-off "
              "password is a lock-out",
              static_cast<unsigned>(kMaxPasswordLen), static_cast<unsigned>(kMaxPasswordLen));
    dataLen = writePasswordSetResult(field, false, false, nullptr, g_data, kDataCap);
    return Outcome::Failed;
  }
  const Outcome session = adminSession(job, ctx);
  if (session != Outcome::Ok) {
    dataLen = writePasswordSetResult(field, false, false, nullptr, g_data, kDataCap);
    return session;
  }

  // The command line as bytes - prefix and secret - built right before the send and wiped right
  // after it; the log names the command without its value, and the frame log stars the body
  // (`sensitive`). `password <new>` is CommonCLI.cpp:269-280 (admin), `set guest.password <new>`
  // is handleSetCmd at 513-516 (guest); the first echoes what it stored, `password now: …`.
  const bool admin = job.passwordField == PasswordField::Admin;
  const char* what = admin ? "cli 'password <new>'" : "cli 'set guest.password <new>'";
  std::snprintf(g_secretLine, sizeof g_secretLine, "%s%s", admin ? "password " : "set guest.password ",
                job.credential.newPassword);
  const Outcome sent = cliLine(job, ctx, what, g_secretLine, false, 0, true);
  wipeBytes(g_secretLine, sizeof g_secretLine);

  // What the reply means, decided while the reply is still here and before the restore's own
  // reply overwrites it. The echo is compared with what was sent and never recorded: the result
  // says `password now: <set>`, and the reply buffer is wiped once the comparison is made.
  bool confirmed = false;
  char recorded[kMaxCliReplyLen + 1] = {0};
  bool hasRecorded = false;
  if (sent == Outcome::Ok) {
    trimInPlace(g_cliReply);
    hasRecorded = true;
    if (admin) {
      const char* echo = "password now: ";
      const size_t echoLen = std::strlen(echo);
      if (std::strncmp(g_cliReply, echo, echoLen) == 0) {
        confirmed = std::strcmp(g_cliReply + echoLen, job.credential.newPassword) == 0;
        std::snprintf(recorded, sizeof recorded, "%s",
                      confirmed ? kPasswordSetAdminReplyRedacted : "password now: <a different value>");
        g_log.add(confirmed ? "the repeater confirmed the new admin password"
                            : "the repeater stored a different admin password from the one sent (it may have cut it): not "
                              "confirmed");
      } else {
        std::snprintf(recorded, sizeof recorded, "%s", g_cliReply);
        g_log.add("the repeater answered 'password <new>' with: %s", g_cliReply);
      }
    } else {
      confirmed = cliReplyIsConfirmed(g_cliReply);
      std::snprintf(recorded, sizeof recorded, "%s", g_cliReply);
      g_log.add("the repeater %s 'set guest.password <new>': %s", confirmed ? "confirmed" : "refused", g_cliReply);
    }
  } else if (sent == Outcome::Unreachable) {
    g_log.add("no reply to '%s' - the password may or may not have changed; not sent again", what);
  }
  wipeBytes(g_cliReply, sizeof g_cliReply);

  // The restore **after** the password line, on the same session (task p4.1-60 as built): the
  // login table is the ACL, which a new password does not touch, so the entry can still be put
  // back - and before the line it could not, because the entry *is* the session and a demoted
  // session is not answered a CLI line. Only then is the cached session dropped, whatever came
  // back: it was opened with a password that may no longer be valid, and a later job on it would
  // be a login the server did not decide.
  restoreAcl(job, ctx, sent);
  sessions_.invalidate(job.repeaterKey);
  ctx.hasSession = false;
  g_log.add("the session is dropped: it was opened with a password that may no longer be valid");

  const bool wasSent = sent == Outcome::Ok || sent == Outcome::Unreachable;
  dataLen = writePasswordSetResult(field, confirmed, wasSent, hasRecorded ? recorded : nullptr, g_data, kDataCap);
  if (dataLen == 0) return Outcome::Failed;
  if (sent == Outcome::Ok) return confirmed ? Outcome::Ok : Outcome::Failed;
  return sent;
}

// ------------------------------------------------------------------ reboot (task p4-54)

Outcome JobRunner::runReboot(const ClaimedJob& job, Context& ctx, size_t& dataLen) {
  const Outcome session = adminSession(job, ctx);
  if (session != Outcome::Ok) {
    dataLen = writeRebootResult(false, nullptr, g_data, kDataCap);
    return session;
  }

  // The one admin type that cannot end with the restore (task p4.1-60 as built): there is no
  // session after a reboot to send it on, and it cannot go before the reboot either - on stock
  // firmware the entry *is* the session, so `setperm <own key> 1` first would leave a read-only
  // session, and onPeerDataRecv drops a CLI line from anybody below admin without a word. The
  // entry stays at admin until the next login from this key puts it back - and a **removal** is
  // held off for the same reason (task p1.10-50), with nothing to put it right afterwards: no
  // login takes an entry off, so the key waits at admin for the next admin job here.
  ctx.aclRestoreDone = true;
  if (job.hasAclLevel && job.aclLevel == kPermGuest) {
    g_log.add("no restore and no removal on this session: the repeater is asked to reboot on it, and either line "
              "before the command would make the command unanswerable; this exit node's key stays in the access list "
              "at admin until the next admin job here takes it off (tasks 60 and p1.10-50)");
  } else {
    g_log.add("no restore on this session: the repeater is asked to reboot on it, and a restore before the command "
              "would make the command unanswerable; the next login from this key puts the entry back (task 60)");
  }

  // `reboot` is `_board->reboot()`, which does not return (CommonCLI.cpp:196-197): silence is
  // the expected answer, and the next status read confirms it by the uptime, on the server.
  const Outcome sent = cliLine(job, ctx, "cli 'reboot'", "reboot", false);
  if (sent == Outcome::Unreachable) {
    sessions_.invalidate(job.repeaterKey);
    ctx.hasSession = false;
    g_log.add("reboot sent; the firmware does not answer one, so the next status read confirms it by the uptime");
    dataLen = writeRebootResult(true, nullptr, g_data, kDataCap);
    return dataLen > 0 ? Outcome::Ok : Outcome::Failed;
  }
  if (sent == Outcome::Ok) {
    sessions_.invalidate(job.repeaterKey);
    ctx.hasSession = false;
    trimInPlace(g_cliReply);
    const bool hardError = cliReplyIsHardError(g_cliReply);
    g_log.add(hardError ? "the repeater refused 'reboot': %s" : "reboot sent, and the repeater said something before it went: %s",
              g_cliReply);
    dataLen = writeRebootResult(true, g_cliReply, g_data, kDataCap);
    if (dataLen == 0) return Outcome::Failed;
    return hardError ? Outcome::Failed : Outcome::Ok;
  }
  dataLen = writeRebootResult(false, nullptr, g_data, kDataCap);
  return sent;
}

// ------------------------------------------------------------------ the runner

// One question, asked in two places: by runJob() below, before a job of one of the fourteen
// reaches the air, and by a caller that prices a claimed job before it runs it. An extension's
// own type is never asked - IJobExtension.h: a type that is none of the fourteen is the
// extension's to run or decline - and a runner with no mesh declines nothing.
bool JobRunner::meshDeclines(const ClaimedJob& job) const {
  if (mesh_ == nullptr) return false;
  const bool offered = extension_ != nullptr && !isKnownJobType(job.type);
  return !offered && !mesh_->supports(job.type);
}

// The local door, asked for a job rather than for the job in progress (IMesh::answersLocallyFor,
// task p1.10-43). One question in one place: `spend` and `loginMaterial` ask the mesh about the
// job they are inside, by `answersLocally()`, and a caller that prices a claimed job before it is
// begun asks the same door about the job's repeater through here. The interface's contract is
// that the two agree, so what the wake prices is what the run will do.
bool JobRunner::meshAnswersLocally(const ClaimedJob& job) const {
  if (mesh_ == nullptr) return false;
  return mesh_->answersLocallyFor(job.repeaterKey);
}

Outcome JobRunner::runJob(const ClaimedJob& job, Context& ctx, size_t& dataLen) {
  dataLen = 0;
  // The lease first, before anything is decided about the job (task 06). A claim's jobs are run
  // one at a time and each is minutes of airtime, so the second of a pair - or every job of a
  // claim the server went away under - can be reached after the lease the server gave it has
  // run out. Nothing is put on the air for a lease somebody else may hold now: the job is
  // `timeout` at no transaction, and the result is posted, late if it must be.
  if (leaseLapsed(job.leaseUntil, clock_->hasTime(), clock_->now())) {
    g_log.add("the lease ran out before this job started, so nothing was sent: the server has given it back to the "
              "queue and this result is the record of that");
    LOG_W("jobs: job %lld %s: the lease had already run out; nothing was sent", job.id, job.type);
    return Outcome::Timeout;
  }
  // A type that is none of the fourteen is the extension's to run or decline (IJobExtension.h),
  // and the class rules of canRun() are the fourteen's; with no extension set it is `unsupported`
  // there, as before.
  const bool offered = extension_ != nullptr && !isKnownJobType(job.type);
  char why[200] = {0};
  if (!offered && !canRun(job, why, sizeof why)) {
    g_log.add("%s", why);
    return Outcome::Unsupported;
  }
  // The mesh's own answer for one of the fourteen (IMesh::supports, task p1.6-23). A type it
  // cannot carry is not advertised, so the server routes none of it here - but a job claimed
  // before a heartbeat said so, or one bound to this agent, can still arrive, and it is
  // `unsupported` at no transaction with nothing sent, as a type nobody handles is. Asked
  // before beginJob(), so the mesh is never given a job it has already declined - and asked
  // through meshDeclines(), which is the same question a caller that prices a job asks before
  // it prices one (AgentLoop::wakeJobs, task p1.7-25).
  if (meshDeclines(job)) {
    g_log.add("this mesh cannot carry a '%s' job, so it is not advertised and nothing was sent", job.type);
    return Outcome::Unsupported;
  }

  uint8_t hashSize = 0;
  const uint8_t hops = pathToBytes(job, g_pathBytes, sizeof g_pathBytes, hashSize);
  if (!mesh_->beginJob(job.repeaterKey, hops > 0 ? g_pathBytes : nullptr, hops, hashSize)) {
    g_log.add("the repeater's public key is not 64 hex characters");
    return Outcome::Failed;
  }
  if (hops == 0 && job.hasPath && job.pathCount == 0) mesh_->setDirectPath();  // a direct neighbour
  // The claim's path, kept for the whole job (task p1.21-71): a session a login opens remembers
  // it, and a job that reuses one compares it. `hasClaimPath` false is a claim with no path at
  // all; true with `claimPathLen` 0 is a direct pair, whose way back is the empty path.
  ctx.hasClaimPath = mesh_->hasPath();
  ctx.claimPathLen = ctx.hasClaimPath ? static_cast<uint8_t>(((hashSize > 0 ? hashSize - 1 : 0) << 6) | hops) : 0;
  std::memset(g_claimPath, 0, sizeof g_claimPath);
  if (hops > 0 && hashSize > 0) {
    size_t width = static_cast<size_t>(hops) * hashSize;
    if (width > sizeof g_claimPath) width = sizeof g_claimPath;
    std::memcpy(g_claimPath, g_pathBytes, width);
  }
  // **The claim's `path.home`, and the way back this job would tell** (task p1.34-98).
  //
  // The claim's `home` is handed to the mesh, which tells it **as it is** in place of the way out
  // reversed: it is already in the order a repeater sends along. A `home` this firmware cannot
  // read hop for hop is handed over at all, because half a path is a path to nowhere - the way
  // out reversed stands, which is what every claim got before this task.
  //
  // And `g_wayBack` is what the way back **would** be if it went now: the claim's `home`, or the
  // claim's path reversed. That is what the table of ways back told is asked about before the
  // first send of a job that makes no login, and a row it writes afterwards holds what really
  // went out (`tellTheWayBack` above).
  std::memset(g_wayBack, 0, sizeof g_wayBack);
  ctx.hasWayBack = false;
  ctx.wayBackLen = 0;
  uint8_t homeSize = 0;
  const uint8_t homeHopCount = homeToBytes(job, g_wayBack, sizeof g_wayBack, homeSize);
  const bool homeRead = job.hasPathHome && (job.pathHomeCount == 0 || homeHopCount == job.pathHomeCount);
  if (homeRead) {
    mesh_->setClaimWayHome(g_wayBack, homeHopCount, homeSize > 0 ? homeSize : 1);
    ctx.hasWayBack = true;
    ctx.wayBackLen = static_cast<uint8_t>(((homeSize > 0 ? homeSize - 1 : 0) << 6) | homeHopCount);
    g_log.add("the claim names the way home: %d hop(s), told as they are and not reversed", job.pathHomeCount);
  } else {
    if (job.hasPathHome) {
      g_log.add("the claim's way home could not be read hop for hop: the way out reversed stands");
    }
    std::memset(g_wayBack, 0, sizeof g_wayBack);
    ctx.hasWayBack = ctx.hasClaimPath;
    ctx.wayBackLen = ctx.claimPathLen;
    if (hops > 0 && hashSize > 0 && static_cast<size_t>(hops) * hashSize <= sizeof g_wayBack) {
      for (uint8_t i = 0; i < hops; i++) {
        std::memcpy(&g_wayBack[i * hashSize], &g_pathBytes[(hops - 1 - i) * hashSize], hashSize);
      }
    }
  }
  g_log.add("path %s", mesh_->hasPath() ? "from the server" : "unknown: the mesh floods");
  // The local door (IMesh::answersLocally, task p1.10-40), said once on the job's page: this is
  // why the result reports no transaction and why the job was not paced by the airtime budget.
  if (mesh_->answersLocally()) {
    g_log.add("this mesh answers for this repeater without the air: no airtime budget, no transaction");
  }

  if (std::strcmp(job.type, "status") == 0) return runStatus(job, ctx, dataLen);
  if (std::strcmp(job.type, "telemetry") == 0) return runTelemetry(job, ctx, dataLen);
  if (std::strcmp(job.type, "neighbours") == 0) return runNeighbours(job, ctx, dataLen);
  if (std::strcmp(job.type, "trace") == 0) return runTrace(job, ctx, dataLen);
  if (std::strcmp(job.type, "discover") == 0) return runDiscover(job, ctx, dataLen);
  if (std::strcmp(job.type, "acl.set") == 0) return runAclSet(job, ctx, dataLen);
  if (std::strcmp(job.type, "config.read") == 0) return runConfigRead(job, ctx, dataLen);
  if (std::strcmp(job.type, "config.apply") == 0) return runConfigApply(job, ctx, dataLen);
  if (std::strcmp(job.type, "cli") == 0) return runCli(job, ctx, dataLen);
  if (std::strcmp(job.type, "advert.request") == 0) return runAdvertRequest(job, ctx, dataLen);
  if (std::strcmp(job.type, "clock.sync") == 0) return runClockSync(job, ctx, dataLen);
  if (std::strcmp(job.type, "password.set") == 0) return runPasswordSet(job, ctx, dataLen);
  if (std::strcmp(job.type, "reboot") == 0) return runReboot(job, ctx, dataLen);
  if (std::strcmp(job.type, "route.flood") == 0) return runRouteFlood(job, ctx, dataLen);
  if (offered) return runExtension(job, ctx, dataLen);
  return Outcome::Unsupported;
}

// ------------------------------------------------------------------ the extension (IJobExtension.h)

// What the runner lends an extension for one job, and where the extension's result lands: the
// pacing and the lease through spend(), the job's log, and the data buffer every handler writes
// into. One class for both halves, because they are one job's.
class JobRunner::ExtensionJob : public JobContext, public ResultWriter {
 public:
  ExtensionJob(JobRunner& runner, const ClaimedJob& job, Context& ctx, size_t& dataLen)
      : runner_(runner), job_(job), ctx_(ctx), dataLen_(dataLen) {}

  IMesh& mesh() override { return *runner_.mesh_; }
  IPlatform& platform() override { return *runner_.platform_; }
  bool spend() override { return runner_.spend(job_, ctx_); }
  uint32_t replyWaitMs() const override { return runner_.requestWaitMs(job_); }
  void log(const char* line) override { runner_.scratch_.log.add("%s", line); }

  bool data(const char* json, size_t len) override {
    if (json == nullptr || len == 0 || len >= kDataCap) {
      dataLen_ = 0;
      return false;
    }
    std::memcpy(runner_.scratch_.data(), json, len);
    runner_.scratch_.data()[len] = '\0';
    dataLen_ = len;
    return true;
  }
  void outcome(Outcome o) override { outcome_ = o; }
  Outcome result() const { return outcome_; }

 private:
  JobRunner& runner_;
  const ClaimedJob& job_;
  Context& ctx_;
  size_t& dataLen_;
  Outcome outcome_ = Outcome::Failed;
};

Outcome JobRunner::runExtension(const ClaimedJob& job, Context& ctx, size_t& dataLen) {
  ExtensionJob ext(*this, job, ctx, dataLen);
  if (!extension_->run(job, ext, ext)) {
    dataLen = 0;
    g_log.add("no handler for job type '%s' in this firmware or its extension", job.type);
    return Outcome::Unsupported;
  }
  return ext.result();
}

bool JobRunner::post(long long jobId, const char* body, size_t len) {
  // Anything already waiting goes first, so the server sees the results in the order they were
  // made; a failure there - or a wake's byte cap - leaves this one behind the queue rather than
  // in front of it. The flush is the bounded one and there is no other (task p1.6-21): a wake's
  // budget covers the job step's posts as it covers the rest.
  const uint32_t failuresBefore = postFailures_;
  postRefusedJob_ = 0;
  postRefusedWith_ = 0;
  flushResults();
  if (results_.empty() && mayPost(len)) {
    // What the answer said about more work waiting is read here and nowhere else, from the body
    // this call already had: a wake claims again on it (task p1.20-69).
    bool waiting = false;
    int refusedWith = 0;
    const bool took = spend(len, [&] { return server_->postJobResult(jobId, body, len, waiting, refusedWith); });
    lastResultJobsWaiting_ = took && waiting;
    if (took) return true;
    if (refusedWith != 0) {
      // The server answered, and its answer is a verdict on **this body** (task p1.22-72): the
      // same bytes at every wake for ever would be refused again, so the result is not kept. It is
      // dropped here, before the buffer ever sees it - counted, said, and marked on the job -
      // which is also what keeps it out of the claim's `holding` and out of the kept image.
      noteRefused(jobId, refusedWith);
      // The record of this job does not exist yet - `remember()` is the line after `post()` at
      // every call site - so the status is handed to it rather than written here.
      postRefusedJob_ = jobId;
      postRefusedWith_ = refusedWith;
      return false;
    }
    postFailures_++;
  } else if (postFailures_ == failuresBefore) {
    // Not the server: what stopped this was the wake's own bytes or its uplink seconds, here or
    // in the queue ahead of it. The result is **kept: budget** - behind the queue, in the order
    // it was made - and that is a bound of ours and not a failure of the server's, so nothing
    // backs off for it and the next wake posts it with the timestamps it was made with.
    resultsKeptForBudget_++;
    LOG_I("jobs: the result of job %lld is kept: budget (%u byte(s), %u left this wake)", jobId,
          static_cast<unsigned>(len), static_cast<unsigned>(meter_ == nullptr ? 0 : meter_->bytesLeft()));
  }
  // Kept with its client id and retried: the server de-duplicates on that id, and a late result
  // is still taken (API §3). The buffer is RAM and bounded, so a long outage drops the oldest
  // and counts it - a board has no journal (EXIT-NODES §5).
  const uint32_t droppedBefore = results_.dropped();
  if (results_.push(jobId, body, len)) {
    LOG_W("jobs: the result of job %lld was not taken; it is kept (%u waiting) and sent again", jobId,
          static_cast<unsigned>(results_.count()));
  } else {
    LOG_E("jobs: the result of job %lld is larger than the whole offline buffer and is lost", jobId);
  }
  if (results_.dropped() > droppedBefore) {
    LOG_W("jobs: the offline buffer is full; %lu result(s) dropped in all, oldest first",
          static_cast<unsigned long>(results_.dropped()));
  }
  return false;
}

void JobRunner::markPosted(long long jobId) {
  for (int i = 0; i < recentCount_; i++) {
    if (recent_[i].id == jobId) recent_[i].posted = true;
  }
}

void JobRunner::noteRefused(long long jobId, int httpStatus) {
  resultsRefused_++;
  lastRefusedWith_ = httpStatus;
  // The one record of it on the board, beside the counter: a line with the job and the status, so
  // that a console that watched the wake can see which result was dropped and why. A result is not a
  // secret - it is a reading of a repeater - but no body is printed here all the same: the status
  // is the whole of what a person needs to take this to the server's own record of the job.
  LOG_W("jobs: the result of job %lld was refused by the server: http %d; it is dropped and will not be sent again",
        jobId, httpStatus);
  for (int i = 0; i < recentCount_; i++) {
    if (recent_[i].id == jobId) recent_[i].refusedWith = httpStatus;
  }
}

int JobRunner::flushResults() {
  int posted = 0;
  while (!results_.empty()) {
    long long jobId = 0;
    size_t len = 0;
    const char* body = results_.oldest(jobId, len);
    if (body == nullptr) return posted;
    // A wake on a metered uplink says how many bytes it may send and how long its calls together
    // may take; what does not fit either stays in the buffer with the timestamps and the client
    // id it was made with, oldest first, and the next wake posts it (task p1.5-18, p1.6-21).
    if (!mayPost(len)) {
      if (meter_ != nullptr && !meter_->timeLeft()) {
        LOG_I("jobs: the kept result of job %lld waits: this wake's seconds at the server are spent", jobId);
      } else {
        LOG_I("jobs: the kept result of job %lld is %u bytes and this wake has %u left; it waits", jobId,
              static_cast<unsigned>(len),
              static_cast<unsigned>(meter_ == nullptr ? 0 : meter_->bytesLeft()));
      }
      return posted;
    }
    bool waiting = false;
    int refusedWith = 0;
    if (!spend(len, [&] { return server_->postJobResult(jobId, body, len, waiting, refusedWith); })) {
      lastResultJobsWaiting_ = false;
      if (refusedWith != 0) {
        // **Refused, not unreached** (task p1.22-72): the server answered and its answer is about
        // these bytes, so posting them again at the next wake and the wake after it would only be
        // refused again - and while this one sat oldest, every result behind it waited. It goes,
        // it is counted and said, and the flush carries on with the next. `postFailures_` does not
        // move and nothing backs off: the server is answering, and the link is well.
        noteRefused(jobId, refusedWith);
        results_.popOldest();
        continue;
      }
      postFailures_++;
      return posted;
    }
    lastResultJobsWaiting_ = waiting;
    posted++;
    LOG_I("jobs: the kept result of job %lld went through", jobId);
    results_.popOldest();
    markPosted(jobId);
  }
  return posted;
}

void JobRunner::remember(const ClaimedJob& job, Outcome outcome, int transactions, bool posted) {
  for (int i = kRemembered - 1; i > 0; i--) recent_[i] = recent_[i - 1];
  Record& r = recent_[0];
  r = Record();
  r.id = job.id;
  std::snprintf(r.type, sizeof r.type, "%s", job.type);
  r.outcome = outcome;
  r.transactions = transactions;
  r.atEpoch = clock_->now();
  r.posted = posted;
  // What this job's own post was refused with, if it was (task p1.22-72). Read once and cleared,
  // and only ever for the job it was set for.
  r.refusedWith = postRefusedJob_ == job.id ? postRefusedWith_ : 0;
  postRefusedJob_ = 0;
  postRefusedWith_ = 0;
  if (recentCount_ < kRemembered) recentCount_++;
}

int JobRunner::claimAndRun() {
  flushResults();

  const int count = claim(kClaimMax);
  if (count <= 0) return count;
  for (int i = 0; i < count; i++) runClaimed(i);
  endClaim();
  return count;
}

// The claim's `holding` can carry as many ids as the offline buffer can hold results, so the two
// bounds are one number and the writer never has to leave an id out (JobEnvelopes.h).
static_assert(kClaimHoldingMax == static_cast<int>(ResultBuffer::kMaxResults),
              "kClaimHoldingMax is the result buffer's capacity: a claim says everything this end holds");

int JobRunner::holding(long long* out, int cap) const {
  if (out == nullptr || cap < 1) return 0;
  int count = 0;
  for (size_t i = 0; i < results_.count() && count < cap; i++) {
    long long jobId = 0;
    size_t len = 0;
    if (results_.at(i, jobId, len) == nullptr) break;
    out[count++] = jobId;
  }
  return count;
}

bool JobRunner::holdsResultFor(long long jobId) const {
  for (size_t i = 0; i < results_.count(); i++) {
    long long held = 0;
    size_t len = 0;
    if (results_.at(i, held, len) == nullptr) break;
    if (held == jobId) return true;
  }
  return false;
}

int JobRunner::claim(int max, int transactionsLeft) {
  if (max > kClaimMax) max = kClaimMax;
  if (max < 1) max = 1;

  // Whatever a previous claim left: no password outlives its job, and none waits for the next.
  for (int i = 0; i < kClaimMax; i++) g_jobs[i].credential.wipe();
  claimed_ = 0;
  // And whatever the last claim's results were told: `jobsWaiting` is about the claim that is
  // being finished, so the answer a caller reads after this one is this claim's or nothing
  // (task p1.20-69).
  lastResultJobsWaiting_ = false;

  // What this end holds, in **every** claim this library makes (task p1.20-70): the results in
  // the offline buffer, oldest first, and `[]` when there are none. The server leases the jobs of
  // a claim in the moment it answers, so an answer that was lost leaves it holding leases this
  // end knows nothing of; this is how it finds out, and its task p4.47-254 hands them back.
  long long held[kClaimHoldingMax];
  const int heldCount = holding(held, kClaimHoldingMax);

  int count = 0;
  if (!spend(0, [&] { return server_->claimJobs(g_jobs, max, count, transactionsLeft, held, heldCount); })) {
    for (int i = 0; i < kClaimMax; i++) g_jobs[i].credential.wipe();
    return -1;
  }
  claims_++;
  claimed_ = count;
  if (count == 0) {
    LOG_D("jobs: the claim came back with nothing");
    return 0;
  }
  LOG_I("jobs: %d claimed", count);
  return count;
}

void JobRunner::endClaim() {
  for (int i = 0; i < kClaimMax; i++) g_jobs[i].credential.wipe();
  claimed_ = 0;
}

void JobRunner::runClaimed(int i) {
  if (i < 0 || i >= claimed_) return;
  ClaimedJob& job = g_jobs[i];
  // **A job handed over twice is run once** (task p1.20-70). This end already has an answer for
  // it, made and not yet taken, so running it again would put a repeater's work on the air for a
  // result that exists: the kept one is posted instead, oldest first through the same budget as
  // every other post, and the job's credential is wiped unused. With `holding` in every claim the
  // server does not hand such a job over at all; this is the rail for the server that does.
  if (holdsResultFor(job.id)) {
    handedOverAgain_++;
    job.credential.wipe();
    LOG_I("jobs: job %lld was handed over again and this exit node keeps its result: posting that, not running it",
          job.id);
    flushResults();
    return;
  }
  const uint32_t startedAt = clock_->now();
  g_log.clear();
  g_log.add("job %lld %s for repeater %lld \"%s\" (%s)", job.id, job.type, job.repeaterId, job.repeaterLabel,
            credentialClassName(job.credentialClass));
  for (int g = 0; g < job.groupCount; g++) {
    // The other jobs of this claim for the same repeater: they share one login (EXIT-NODES §8),
    // which on this board is the session cache doing it rather than anything this loop does.
    if (i + 1 < claimed_ && sharesLogin(job, g_jobs[i + 1])) {
      g_log.add("grouped with job %lld: one login for the pair", job.groupWith[g]);
      break;
    }
  }
  LOG_I("jobs: job %lld %s for repeater %lld \"%s\" (%s)", job.id, job.type, job.repeaterId, job.repeaterLabel,
        credentialClassName(job.credentialClass));

  Context ctx;
  ctx.job = &job;
  // The display's fourth line, for as long as this job lasts: the pump refreshes the panel
  // through every wait, so "Job 1234 acl.set" is live (src/ui/DisplayLines.h).
  open_ = &job;
  if (job.credentialCandidate[0] != '\0') {
    // The material is one of the two candidates of an unverified credential (task p4-55), and
    // the server reads this job's outcome as the verdict on it: a session another job opened
    // with another password would make that verdict a lie, so this job logs in afresh
    // whatever the cache holds.
    sessions_.invalidate(job.repeaterKey);
    g_log.add("the claim carries the %s candidate of an unverified credential: logging in afresh with it",
              job.credentialCandidate);
  }
  size_t dataLen = 0;
  Outcome outcome = runJob(job, ctx, dataLen);
  // Read here and not at the report below: the ACL restore puts a CLI line of its own on the
  // air after this, and the job's own last step is what the result names (task p1.7-28).
  const char* failedAt = failedAtOf(job, ctx, outcome);

  // The session's last command (task p4.1-60): an admin session on a repeater where this exit
  // node holds a grant puts its own entry back to the granted level before the job is over,
  // whatever the job came to. A config.read has sent it already, for its result's sake; a
  // password.set has sent it after its password line and dropped the session; a reboot has
  // said why it sends none; an acl.set on our own key *is* the level and needs no second one.
  // **And a claim that says level 0 ends the session by taking this exit node's key off the
  // repeater instead** (task p1.10-50): the same line, in the same place, after the job's own.
  if (std::strcmp(job.type, "acl.set") != 0) restoreAcl(job, ctx, outcome);

  // The password's job is over. Whatever the outcome, and before anything is posted.
  job.credential.wipe();

  // A login answered below the class carries the tier it was answered at, for a type that has
  // no result of its own to say it (task p4.1-60).
  if (dataLen == 0 && outcome == Outcome::Unauthorized && ctx.grantedBelowClass) {
    dataLen = writeLoginBelowClassResult(permissionName(ctx.grantedRole),
                                         permissionName(roleNeededFor(job.credentialClass)), g_data, kDataCap);
  } else if (dataLen == 0 && outcome == Outcome::Unauthorized && ctx.silentAfterReachable) {
    // The candidate's silence right after a blank login the repeater answered (task p1.3-13):
    // the server reads `reason` and treats it exactly as a refusal, notes the candidate
    // refused, and hands the next attempt the old one (CONFIGURATION §7 step 4).
    dataLen = writeLoginSilentResult(permissionName(ctx.probeAnsweredRole), g_data, kDataCap);
  }

  // The path the mesh holds *after* the exchange, which is the claim's own unless a flooded
  // reply taught a better one on the way (EXIT-NODES §3: every result reports what path was
  // used). Read before the job is closed, because closing it forgets the peer.
  const bool hadPath = mesh_->hasPath();
  const int pathCount = mesh_->describePath(g_pathHops, kMaxClaimPathHops);
  for (int h = 0; h < pathCount; h++) g_pathPtrs[h] = g_pathHops[h];
  // **The way back the last telling of this job named** (task p1.34-99), as the hops the result's
  // `pathHome` carries. They are written into the scratch the way home's own hops were written
  // into by `learned()` - that handler has serialised its result into `g_data` long before this
  // line, so the buffer is free, which is what a scratch buffer is for. Read from `ctx`, not from
  // the mesh: what a repeater holds is what was **told** to it, and the mesh's own way home may be
  // one this board refused to tell (D-33) or one no job of this board ever sent.
  int homeCount = 0;
  if (ctx.hasWayBackTold) {
    const int size = (ctx.wayBackToldLen >> 6) + 1;
    homeCount = ctx.wayBackToldLen & 63;
    if (homeCount > kMaxClaimPathHops) homeCount = kMaxClaimPathHops;
    for (int h = 0; h < homeCount; h++) {
      toHexLower(&ctx.wayBackToldPath[static_cast<size_t>(h) * size], static_cast<size_t>(size), g_homeHops[h]);
      g_homePtrs[h] = g_homeHops[h];
    }
  }
  // **And the relay of a way back nothing was sent after** (task p1.34-99): a job whose last
  // packet was the way back itself, and one whose send after it could not even be built. The
  // window is the same five seconds, measured by the mesh from the moment the packet went.
  noteWayBackAir(ctx);
  mesh_->endJob();

  char clientId[48];
  std::snprintf(clientId, sizeof clientId, "%lld-%08" PRIx32 "%08" PRIx32 "%08" PRIx32, job.id,
                platform_->random(), platform_->random(), platform_->random());

  JobReport report;
  report.clientId = clientId;
  report.outcome = outcome;
  report.startedAt = startedAt;
  report.finishedAt = clock_->now();
  // No path known is not the same as a direct neighbour: the first leaves both fields out, as
  // the .NET runner does for a contact the companion has no path for; the second sends an
  // empty array and a zero.
  report.hasPathUsed = hadPath;
  report.pathUsed = g_pathPtrs;
  report.pathCount = pathCount;
  report.hasHops = hadPath;
  report.hops = pathCount;
  report.hasRttMs = ctx.hasRtt;
  report.rttMs = ctx.rttMs;
  report.transactions = ctx.transactions;
  report.data = dataLen > 0 ? g_data : nullptr;
  report.log = g_log.text();
  report.failedAt = failedAt;
  // **The tier a job that ran below its class ran at** (meshmaster.dk's task p4.30-180): the
  // `guest` of an `acl`-class `status` or `neighbours` the firmware answered to a guest login.
  // Whatever the outcome, as the .NET runner reports `RanBelowClassAs`: what the login was is a
  // fact about the login, and a request that failed afterwards does not unsay it. Absent on every
  // other job, which is every job that ran at the class it asked for.
  // **And the tier a blank login of a job on the access list was answered at** (task p1.33-97):
  // the blank login at admin of a pair granted at admin, and the blank login after a silence,
  // each where the answer was **below** what the job needed. A `none` job that made no login
  // carries none at all, which is what the server reads as *no login was made* rather than as a
  // login that fell short.
  report.loggedInAs = ctx.ranBelowClass ? permissionName(ctx.ranBelowClassRole) : ctx.loggedInAs;
  // **The clock the last answered login of this job showed, and ours at that moment**
  // (meshmaster.dk's task p4.37-210). Whatever the outcome, as `loggedInAs` is: a login that was
  // answered said what time the repeater thought it was, and a request lost after it does not
  // unsay it. Absent for a job that made no login of its own, one the mesh answered without the
  // air, and a board whose own clock is not set (`noteRepeaterClock`).
  report.hasClock = ctx.hasRepeaterClock;
  report.repeaterClockS = ctx.repeaterClockS;
  report.agentClockS = ctx.agentClockS;
  // **What the line that ends a region load came to**, whenever one went out at all (task
  // p1.33-96): the server reads it as the mark on this repeater - set, cleared, or left where it
  // is - and as whether its regions have to be read again.
  report.regionLoad = ctx.regionLoad;
  // **What this job did about logging in**, last of all (task p1.33-97): `none` for a job that
  // made no login at all, and absent for every job that logged in as before, which is every job
  // the server did not mark - so an exit node of this build against a server without
  // meshmaster.dk's task 296 writes no such member, because no claim ever says the word.
  //
  // **`afterSilence` is not written any more** (task p1.36-102): the one blank login an unanswered
  // packet earned has gone, so a `none` job is `none` whatever became of its packets. The word is
  // still read on the other side, from an agent built before the task.
  report.login = ctx.noLogin ? kJobLoginNone : nullptr;
  // **Which way back this job told, and where its hops came from** (task p1.34-99;
  // meshmaster.dk's task p4.65-297), last but one. `pathUsed` above is the way **out** and this is
  // the way **home**, in the order travelled and never reversed; the two members go together or
  // not at all, and both are the **last** telling of the job, which is the one the repeater holds.
  // Absent from every job that told no way back - a job whose sends all flooded, a job of a mesh
  // that tells none - which is what every result of an exit node before task p1.21-71 is.
  report.hasPathHome = ctx.hasWayBackTold;
  report.pathHome = g_homePtrs;
  report.pathHomeCount = homeCount;
  report.pathHomeFrom = ctx.hasWayBackTold ? wayHomeName(ctx.wayBackToldFrom) : nullptr;
  // **And what the first hop was heard doing with this job's own packets** (task p1.34-99).
  // Evidence and nothing else: no outcome, no retry and no credential of this job was decided by
  // it. Absent from a job that sent nothing through a hop.
  report.air = ctx.air;
  // **The level this job's own answered login carried**, last of all (task p1.37-104;
  // meshmaster.dk's task p4.66-301). Whatever the outcome, as the clock pair above is: a login
  // that was answered said what level the firmware is, and a request lost after it does not unsay
  // it. Absent from a job that made no login of its own, from a login nobody answered, and from an
  // answer that carried no level - all three of which leave `ctx.hasFirmwareLevel` false.
  //
  // **And from a `none` job**, whose level came from the claim and not from an answer (task
  // p1.36-103): `ctx.firmwareLevel` is filled before such a job's first send from what the server
  // last saw, and writing it back would turn the server's own reading into fresh evidence of a
  // login this job never made. `ctx.noLogin` is the one state that says so, because a `none` job
  // makes no login at all (task p1.36-102 took the last one off).
  //
  // **And from a job on a session another job opened** (task p1.38-105): the level is that
  // session's login's, kept so this job's console lines carry a prefix, and this job made no
  // login for the member to be the evidence of. `ctx.levelIsTheSessions` goes false the moment a
  // login of this job's own is answered with a level, which is the case of *no reply on a reused
  // session: logging in again once*.
  report.hasFirmwareLevel = ctx.hasFirmwareLevel && !ctx.noLogin && !ctx.levelIsTheSessions;
  report.firmwareLevel = ctx.firmwareLevel;

  LOG_I("jobs: job %lld: %s after %d transaction(s)%s%s", job.id, outcomeName(outcome), ctx.transactions,
        failedAt == nullptr ? "" : ", failed at the ", failedAt == nullptr ? "" : failedAt);
  const size_t len = writeJobResult(report, g_body, kBodyCap);
  bool posted = false;
  if (len == 0) {
    LOG_E("jobs: the result of job %lld did not fit in %u bytes", job.id, static_cast<unsigned>(kBodyCap));
  } else {
    posted = post(job.id, g_body, len);
  }
  ran_++;
  // **What this job heard, for the table of ways back told** (task p1.36-102). A repeater that
  // restarts comes back with this exit node's entry and its `out_path` read from flash, so it
  // answers along a path this board may never have told it - and nothing an exit node can see says
  // so. Three jobs in a row that heard **nothing at all** buy one more telling before the next
  // one's first send, and anything heard - a reply to a request, a console reply, an answered
  // login - puts the count back to 0.
  //
  // Only a job that **asked** is counted. A job refused before anything went on the air - a claim
  // short of its level, a lease that had run out, a type this mesh declines - heard nothing
  // because it said nothing, and nothing of that is evidence about the way home.
  if (ctx.transactions > 0) {
    if (ctx.heardFromTheRepeater) {
      waysBack_.heard(job.repeaterKey);
    } else {
      waysBack_.nothingHeard(job.repeaterKey);
    }
  }
  remember(job, outcome, ctx.transactions, posted);
  open_ = nullptr;
}

// A job this wake has no room for: `failed`, with `why` in its log, at no transaction and with
// nothing sent. The lease the claim handed over is answered - a job claimed is never left leased
// and silent (task p1.5-18) - and the result is posted, or buffered like any other the server
// would not take.
void JobRunner::reportNotRun(int i, const char* why) {
  if (i < 0 || i >= claimed_) return;
  ClaimedJob& job = g_jobs[i];
  const uint32_t at = clock_->now();
  g_log.clear();
  g_log.add("job %lld %s for repeater %lld \"%s\" (%s)", job.id, job.type, job.repeaterId, job.repeaterLabel,
            credentialClassName(job.credentialClass));
  g_log.add("%s", why == nullptr ? "not run" : why);
  // Nothing goes on the air for this job, so the password it carried is done with here.
  job.credential.wipe();

  char clientId[48];
  std::snprintf(clientId, sizeof clientId, "%lld-%08" PRIx32 "%08" PRIx32 "%08" PRIx32, job.id, platform_->random(),
                platform_->random(), platform_->random());
  JobReport report;
  report.clientId = clientId;
  report.outcome = Outcome::Failed;
  report.startedAt = at;
  report.finishedAt = at;
  report.transactions = 0;
  report.log = g_log.text();
  // No `failedAt`: nothing was sent, so no login was tried and no request either, and the log
  // says what the wake could not fit (task p1.7-28).

  LOG_W("jobs: job %lld %s was not run: %s", job.id, job.type, why == nullptr ? "not run" : why);
  const size_t len = writeJobResult(report, g_body, kBodyCap);
  bool posted = false;
  if (len == 0) {
    LOG_E("jobs: the result of job %lld did not fit in %u bytes", job.id, static_cast<unsigned>(kBodyCap));
  } else {
    posted = post(job.id, g_body, len);
  }
  remember(job, Outcome::Failed, 0, posted);
}

void JobRunner::report(TextOut& out) const {
  out.printf("budget    %d/min, gap %d s; %lu transaction(s) sent, %lu s waited for the budget\r\n",
             gate_.budget().maxTransactionsPerMinute, gate_.budget().minGapSeconds,
             static_cast<unsigned long>(gate_.transmissions()), static_cast<unsigned long>(gate_.totalWaitMs() / 1000));
  out.printf("claims    %lu made, %lu job(s) run, %lu result(s) not taken first time\r\n",
             static_cast<unsigned long>(claims_), static_cast<unsigned long>(ran_),
             static_cast<unsigned long>(postFailures_));
  // Only when it has happened: a board that has never had a result refused says nothing about it,
  // and one that has says how many and what the last was answered with (task p1.22-72).
  if (resultsRefused_ > 0) {
    out.printf("refused   %lu result(s) refused by the server and dropped; the last with http %d\r\n",
               static_cast<unsigned long>(resultsRefused_), lastRefusedWith_);
  }
  out.printf("buffer    %u result(s) waiting of %u, %u of %u bytes; %lu dropped, %lu held in all\r\n",
             static_cast<unsigned>(results_.count()), static_cast<unsigned>(ResultBuffer::kMaxResults),
             static_cast<unsigned>(results_.bytes()), static_cast<unsigned>(ResultBuffer::kCapacityBytes),
             static_cast<unsigned long>(results_.dropped()), static_cast<unsigned long>(results_.held()));
  out.print("types     ");
  for (int i = 0; i < kJobTypeCount; i++) out.printf("%s%s", i > 0 ? ", " : "", kJobTypes[i]);
  out.print("\r\n");
  if (!results_.empty()) {
    long long jobId = 0;
    size_t len = 0;
    results_.oldest(jobId, len);
    out.printf("pending   the result of job %lld is the next to go, %u byte(s)\r\n", jobId,
               static_cast<unsigned>(len));
  }
  if (recentCount_ == 0) {
    out.println("last ten  none yet");
    return;
  }
  out.println("last ten  newest first: id, type, outcome, transactions, when");
  char when[24];
  for (int i = 0; i < recentCount_; i++) {
    const Record& r = recent_[i];
    formatClock(r.atEpoch, when, sizeof when);
    char mark[48];
    if (r.posted) {
      mark[0] = '\0';
    } else if (r.refusedWith != 0) {
      // Not *(not posted)*, which reads as "still on its way": this result was posted, turned
      // away for what it said, and dropped (task p1.22-72).
      std::snprintf(mark, sizeof mark, "  (refused by the server: http %d)", r.refusedWith);
    } else {
      std::snprintf(mark, sizeof mark, "  (not posted)");
    }
    out.printf("  %-8lld %-11s %-13s %d tx  %s%s\r\n", r.id, r.type, outcomeName(r.outcome), r.transactions, when,
               mark);
  }
}

void JobRunner::reportSessions(TextOut& out) const {
  const uint32_t now = millis();
  out.printf("sessions  %u live of %u slots, lifetime %lu s; a repeater's session is a key, a class, a level, an "
             "age and the firmware level its login was told - no secret is in one\r\n",
             static_cast<unsigned>(sessions_.live(now)), static_cast<unsigned>(SessionStore::kMaxSessions),
             static_cast<unsigned long>(SessionStore::kLifetimeMs / 1000));
  bool any = false;
  for (size_t i = 0; i < SessionStore::kMaxSessions; i++) {
    const RepeaterSession* s = sessions_.slot(i, now);
    if (s == nullptr) continue;
    if (!any) out.println("live      repeater key (first 12), class, level, age, firmware level");
    any = true;
    // **The firmware level the session's login was told** (task p1.38-105), which is what decides
    // whether the console lines of a job on this session carry a prefix. `not told` is a legacy
    // reply, which names none.
    char firmware[32];
    if (s->hasFirmwareLevel) {
      std::snprintf(firmware, sizeof firmware, "firmware level %u", static_cast<unsigned>(s->firmwareLevel));
    } else {
      std::snprintf(firmware, sizeof firmware, "firmware level not told");
    }
    out.printf("  %.12s...  %-6s %-10s %lu s old, %s\r\n", s->key, credentialClassName(s->credentialClass),
               s->tier(), static_cast<unsigned long>((now - s->loggedInAtMs) / 1000), firmware);
  }
  if (!any) out.println("live      none");
  // **The way back, beside the sessions** (task p1.33-97): which repeaters this exit node has told
  // the way home to since it started, and along which hops. A session is ten minutes and a way
  // back is the repeater's flash, so the two tables say different things about the same pair -
  // and a job that logs in to nobody is paced by this one. Nothing in a row is a secret: a public
  // key and the hops a packet goes by.
  out.printf("way back  %u repeater(s) of %u slots told since this board started; a job with no login tells one where "
             "this table does not hold its path, and again after three jobs in a row heard nothing\r\n",
             static_cast<unsigned>(waysBack_.count()), static_cast<unsigned>(WayBackStore::kMaxRemembered));
  bool told = false;
  for (size_t i = 0; i < WayBackStore::kMaxRemembered; i++) {
    const WayBackTold* row = waysBack_.slot(i);
    if (row == nullptr) continue;
    if (!told) {
      out.println("told      repeater key (first 12), hops, path width, jobs in a row that heard nothing");
    }
    told = true;
    const unsigned hops = static_cast<unsigned>(row->pathLen & 63);
    const unsigned width = static_cast<unsigned>((row->pathLen >> 6) + 1);
    // **And how many jobs in a row heard nothing from it** (task p1.36-102), where that is not 0:
    // at three the next job tells this repeater the way back again, which is the one reading a
    // bench has of a repeater that restarted and answers along a path nobody here told it.
    char silent[48] = {0};
    if (row->silentJobs > 0) {
      std::snprintf(silent, sizeof silent, ", %u job(s) in a row heard nothing", static_cast<unsigned>(row->silentJobs));
    }
    if (!row->hasPath) {
      out.printf("  %.12s...  no path: its sends flood, and a flood is preceded by nothing%s\r\n", row->key, silent);
    } else if (hops == 0) {
      out.printf("  %.12s...  direct (the empty path)%s\r\n", row->key, silent);
    } else {
      out.printf("  %.12s...  %u hop(s), %u byte(s) a hop%s\r\n", row->key, hops, width, silent);
    }
  }
  if (!told) out.println("told      none");
}

void JobRunner::describe(char* out, size_t cap) const {
  if (ran_ == 0) {
    std::snprintf(out, cap, "none run yet; budget %d/min gap %d s", gate_.budget().maxTransactionsPerMinute,
                  gate_.budget().minGapSeconds);
    return;
  }
  const Record& r = recent_[0];
  // What a refusal adds, and only when there has been one: the count and the last status, so that
  // `status` alone says a result was dropped by the server's verdict rather than lost (task
  // p1.22-72). `jobs` is where the job it belonged to is.
  char refused[64];
  refused[0] = '\0';
  if (resultsRefused_ > 0) {
    std::snprintf(refused, sizeof refused, "; %lu result(s) refused (last http %d)",
                  static_cast<unsigned long>(resultsRefused_), lastRefusedWith_);
  }
  std::snprintf(out, cap, "%lu run, %lu transaction(s); last job %lld %s %s after %d tx%s",
                static_cast<unsigned long>(ran_), static_cast<unsigned long>(gate_.transmissions()), r.id, r.type,
                outcomeName(r.outcome), r.transactions, refused);
}

// ------------------------------------------------------------------ the flood scope

FloodMode JobRunner::scopeTheNextSend() {
  // **A scope the job named is scoped, whatever this board's setting is** (task p1.29-86): the
  // mesh already holds that region's key for this one flood, and `flood.unscoped` and a
  // `flood.scope` of `*` are about this board's own floods and have nothing to say about a send
  // a survey chose the region for.
  if (namedFloodScope_ != nullptr) {
    mesh_->setFloodMode(FloodMode::Scoped);
    return FloodMode::Scoped;
  }
  const FloodMode mode = flood_.modeForNextFlood(mesh_->floodScope());
  mesh_->setFloodMode(mode);
  return mode;
}

void JobRunner::noteSend(SendResult sent, FloodMode mode) { flood_.sent(sent == SendResult::Flood, mode); }

void JobRunner::describeSend(SendResult sent, FloodMode mode, char* out, size_t cap) const {
  // The scope the send went out in, which for the one flood of a `route.flood` is the region the
  // job named and not this board's (task p1.29-86), so the job's log says which one it was.
  const char* scope = namedFloodScope_ != nullptr ? namedFloodScope_ : mesh_->floodScope();
  FloodPolicy::describeSend(sent == SendResult::Direct, mode, scope, out, cap);
  // **And the hops it went out through** (task p1.34-99). A direct send is carried by the hops of
  // the path this job holds, `path[0]` first - each takes itself off the front and passes it on
  // (`src/Mesh.cpp` ~L88-105 at the pin) - and until now the log said only *direct*, of a packet
  // that may have crossed two repeaters. A pair of no hops has none to name and reads as it
  // always did; a flood names none either, because nobody knows yet which way it will go.
  if (sent != SendResult::Direct) return;
  char hops[kMaxClaimPathHops][8];
  appendHops(out, cap, " via ", hops, mesh_->describePath(hops, kMaxClaimPathHops));
}

void JobRunner::describeFlood(char* out, size_t cap) const {
  const char* scope = mesh_ == nullptr ? nullptr : mesh_->floodScope();
  const FloodCounts& c = flood_.counts();
  const char* rule;
  if (scope == nullptr) {
    rule = "this mesh says nothing about scope: whatever its radio holds decides";
  } else if (floodScopeIsUnscoped(scope)) {
    rule = "every flood goes out with no transport code (flood.scope *)";
  } else if (flood_.retry() == UnscopedRetry::Retry) {
    rule = "the second flood of a transaction goes unscoped";
  } else {
    rule = "every flood is scoped (flood.unscoped never)";
  }
  std::snprintf(out, cap, "scope %s, answered scoped %lu / unscoped %lu / none %lu since boot; %s",
                scope == nullptr ? "none" : scope, static_cast<unsigned long>(c.answeredScoped),
                static_cast<unsigned long>(c.answeredUnscoped), static_cast<unsigned long>(c.unanswered), rule);
}

#undef g_jobs
#undef g_data
#undef g_body
#undef g_log
#undef g_neighbours
#undef g_readings
#undef g_hops
#undef g_pathHops
#undef g_pathPtrs
#undef g_pathBytes
#undef g_claimPath
#undef g_homeHops
#undef g_homePtrs
#undef g_wayBack
#undef g_roundTrip
#undef g_snapshot
#undef g_acl
#undef g_cliReply
#undef g_regionListing
#undef g_regionValue
#undef g_command
#undef g_applyOutcome
#undef g_secretLine

}  // namespace mm
