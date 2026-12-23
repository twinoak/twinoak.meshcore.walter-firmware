// The mesh as the job runner sees it (task p1.5-15): one repeater at a time, one packet per
// send, one reply awaited - AgentMesh's public surface as JobRunner and LoginSequence use it, and
// nothing more.
//
// Two implementations are meant to stand behind it. `AgentMesh` (src/mesh/AgentMesh.h) is the
// in-process one, on MeshCore's own primitives, which is what the Heltec runs. The Walter of the
// repeater-v2 design implements it as a link client: each call below is one request of its
// `LINK-PROTOCOL.md` §6 (`JOB_BEGIN`, `PATH_SET`, the five `SEND_*`, `REPLY_GET`), and awaitReply()
// is the `EV_MESH_REPLY` that follows a send. The link was written against this list
// (`SYSTEM.md` S-4), and proposal 03 of that repository is why the list is an interface now.
//
// Nothing of MeshCore is included here, on purpose: the reply the runner reads is a struct of the
// library's own, sized by the two constants below, and AgentMesh.h holds those against MeshCore's
// MAX_PACKET_PAYLOAD and MAX_PATH_SIZE at compile time so that a MeshCore bump that moves either is
// a build error there and not a silent overrun here.
//
// Two things the in-process mesh did not need and the link does, made here so that the in-process
// end loses nothing: sendCli() *returns* the sender timestamp it drew rather than taking one (on
// the link the RAK draws it at the moment it builds the packet, §6.2), and the reply's buffers
// are the protocol's sizes rather than a header's. And one thing the link needed and the
// in-process mesh never will (task p1.6-23): supports(), the mesh's own answer to *can you carry
// a job of this type at all* - a UART link that cannot carry a trace says so once, here, and the
// unit neither advertises `trace` nor is sent one.

#pragma once

#include <cstddef>
#include <cstdint>

#include <agent/FloodScope.h>
#include <agent/Observations.h>
#include <agent/ReplyCodec.h>

namespace mm {

// The sizes a reply is held in. These are MeshCore's at the pin (MeshCore.h at a2921870:
// MAX_PACKET_PAYLOAD 184, MAX_PATH_SIZE 64) written as the library's own numbers, and the link
// protocol's too - LINK-PROTOCOL §6.1 caps a path at 64 bytes. AgentMesh.h asserts that
// MeshCore's fit inside them.
constexpr size_t kMeshReplyDataCap = 184;  // a RESPONSE after its four-byte tag is never longer than a payload
constexpr size_t kMeshPathCap = 64;        // a path's hashes, a trace's hashes and its per-hop SNRs

// **The path-hash width this project chooses, in bytes** - meshmaster.dk's D-33, and the one
// place in this tree the number is written. Everything that states a width of its own takes it
// from here: the default of `floodPathHashSize()` below, the width `AgentMesh` floods at
// (`src/mesh/AgentMesh.h`, which is what D-33 names), and the `path_len` of the advert the
// observer publishes (`src/observer/Advert.h`). A width read from the air is never this one -
// a learned path keeps the width it was learned at. The why is at `floodPathHashSize()`.
constexpr uint8_t kFloodPathHashSize = 2;

// **The widest way back this interface hands back to its caller**, in bytes: `kMaxClaimPathHops`
// (8) hops of three, which is the widest path a claim can carry and therefore the widest this
// library holds anywhere. `agent/Sessions.h`'s `kWayBackPathCap` is this same number and a
// static_assert there holds the two together.
constexpr size_t kWayBackPathBytes = 24;

// **How long after a way back its relay still counts** (task p1.34-99), in milliseconds -
// meshmaster.dk's task p4.65-297: *within the wait for its answer, or within 5 seconds for a way
// back*. A way back awaits no answer, so it has no wait of its own to be heard inside; five
// seconds is the longest a hop holds a frame before it retransmits it, at the slowest preset this
// project uses, with room over. Every other send is held to the wait the runner gave it.
constexpr uint32_t kWayBackRelayWindowMs = 5000;

// **Where the way back told came from** (task p1.34-98) - meshmaster.dk's task p4.65-297's
// `pathHomeFrom`, in its own three words.
//
// `Reversed` is the way out read backwards, which is what every mesh told before this task and
// what a way home of one-byte hashes still earns (D-33). `Flood` is the own path of a flooded
// reply of this job - the hops it came home by, in the order travelled, which is the one way home
// anything has proved. `Claim` is the claim's `path.home`.
enum class WayHome : uint8_t { Reversed, Flood, Claim };

inline const char* wayHomeName(WayHome from) {
  switch (from) {
    case WayHome::Flood: return "flood";
    case WayHome::Claim: return "claim";
    case WayHome::Reversed: break;
  }
  return "reversed";
}

struct MeshCounters {
  uint32_t rx = 0;             // every frame that parsed
  uint32_t rxByType[16] = {};  // by payload type (0x00..0x0F, MeshCore's PAYLOAD_TYPE_*)
  uint32_t tx = 0;             // what left the radio: one per transaction, and nothing else
  uint32_t adverts = 0;        // adverts that verified and became observations
  uint32_t advertsDropped = 0; // adverts whose app_data did not decode
};

// **How a reply came home** (task p1.21-71): the shape of the packet it arrived in, which is
// whether the repeater answered along a way back it holds or flooded the reply at every repeater
// that could hear it. A repeater answers a direct request along the `out_path` it has stored for
// that client and floods when it has none - `examples/simple_repeater/MyMesh.cpp` at a2921870: a
// login's reply ~L596-619 through `mesh::chooseReplyRoute`, a request's ~L684-697, a console
// reply ~L744-756 - and it stores one only from a PATH packet the client sends it, which is what
// `IMesh::tellTheWayBack()` below is.
//
// `NotKnown` is the default and is a mesh that cannot say: a link client whose protocol has no
// word for the route, and a reply nothing filled in. It is never read as *flooded*: the job's log
// says it in so many words and nothing else reads it.
enum class ReplyRoute : uint8_t { NotKnown, Direct, Flood };

// The words a job's log says about how a reply came.
inline const char* replyRouteName(ReplyRoute route) {
  switch (route) {
    case ReplyRoute::Direct: return "direct";
    case ReplyRoute::Flood: return "flooded";
    case ReplyRoute::NotKnown: break;
  }
  return "route unknown";
}

// What came back from a repeater during a job. One instance, reused: a board runs one
// transaction at a time, by the budget of EXIT-NODES §8.
//
// Two fields that were here until task p1.6-23 are gone, because every implementation filled
// them and nothing read them: `viaPath` (the reply came back as a returned path) is what
// `hasPath()` answers after a flooded send, which is how the discover job reads it; and `snr`
// (what this board measured on the reply) had no field of any result to go into - a status's
// `lastSnr` and a neighbour's `snr` are the repeater's own figures out of its reply bytes, and
// the one SNR of ours a result carries is a trace's, which is `traceFinalSnr` below. A reply's
// SNR is yours to print; the library has nowhere to send it.
struct MeshReply {
  enum class Kind : uint8_t { None, Response, Trace, Text };

  Kind kind = Kind::None;
  uint32_t tag = 0;

  // A RESPONSE, after the four-byte tag: the repeater's own reply bytes (mesh/ReplyCodec.h).
  uint8_t data[kMeshReplyDataCap] = {};
  uint8_t len = 0;

  // A TXT_MSG: the CLI reply's text, as CommonCLI wrote it (at most 160 characters), untrimmed.
  // `tag` carries the reply's own four bytes here too (task p1.36-102), which for a text reply are
  // the **repeater's clock** and no tag of ours: a console reply is matched by the prefix the
  // firmware reflects and never by these bytes. A mesh that cannot say leaves it 0.
  char text[kMaxCliReplyLen + 1] = {0};

  // A TRACE, as Mesh::onTraceRecv delivers it. `traceFinalSnr` is what this board measured on
  // the trace coming home, and is the SNR of the result's last hop - this board's own.
  uint8_t traceFlags = 0;
  uint8_t traceHashes[kMeshPathCap] = {};
  uint8_t traceHashBytes = 0;
  uint8_t traceSnrs[kMeshPathCap] = {};
  uint8_t traceSnrCount = 0;
  float traceFinalSnr = 0;

  // How this reply came home (task p1.21-71). Set by the mesh at every reply it hands over;
  // `NotKnown` for a mesh that cannot say.
  ReplyRoute route = ReplyRoute::NotKnown;

  // **The hops this reply came home by** (task p1.34-99), so that the job's log can name them:
  // the packet's own path as it arrived, in the order travelled, which is the order a repeater
  // sends along and is never reversed. A **flooded** reply carries the hops that forwarded it,
  // appended one at a time (`routeRecvPacket`, src/Mesh.cpp ~L344-356 at the pin); a **direct**
  // one has had each hop take itself off the front and names none by the time it is here, so this
  // is 0 hops for every direct reply.
  //
  // `homeLen` is MeshCore's own byte - six bits of hop count, two of hop width - and 0 is *no hops
  // named*, which a flooded reply means two ways: it was heard with no hop between, or its path is
  // longer than this library holds. A path that does not fit is left out **whole**, because half a
  // path names the wrong hops; at `kWayBackPathBytes` that is a flood home by more than twelve
  // two-byte hops, which no flood of this project's scope has ever come back by.
  //
  // It is **evidence for the log**, and the way home a `tellTheWayBack()` tells is still task
  // p1.34-98's: `wayHome()` and nothing here.
  uint8_t homeLen = 0;
  uint8_t home[kWayBackPathBytes] = {};
};

// What a send came to. The words are MeshCore's MSG_SEND_* and mean the same thing.
enum class SendResult : uint8_t { Failed, Flood, Direct };

// The request types of examples/simple_repeater/MyMesh.cpp at a2921870 that the runner sends.
// kReqTypeGetAccessList (0x05) is beside its parser in mesh/ReplyCodec.h.
constexpr uint8_t kReqTypeGetStatus = 0x01;
constexpr uint8_t kReqTypeGetTelemetry = 0x03;
constexpr uint8_t kReqTypeGetNeighbours = 0x06;
constexpr uint8_t kReqTypeGetOwnerInfo = 0x07;

// The FIRMWARE_VER_LEVEL the owner-info request arrived at: `#define REQ_TYPE_GET_OWNER_INFO
// 0x07 // FIRMWARE_VER_LEVEL >= 2` of the same file, whose `FIRMWARE_VER_LEVEL` is 2. A login
// reply carries the repeater's own level (ReplyCodec.h's LoginReply), and a repeater below this
// one answers the request with silence rather than with a refusal, so asking buys a timeout and
// nothing else (meshmaster.dk's task p4.30-181, OpCodes.OwnerInfoVerLevel there).
constexpr uint8_t kOwnerInfoVerLevel = 2;

class IMesh {
 public:
  virtual ~IMesh() = default;

  // Where a heard advert goes. Until this is set, adverts are counted and dropped. (On the link
  // this is LINK-PROTOCOL §7, OBS_PULL, not §6: the Walter pulls the RAK's ring into this one.)
  virtual void setRing(ObservationRing* ring) = 0;

  virtual const MeshCounters& counters() const = 0;

  // The heartbeat's `overheard`: frames of the mesh's own chat, counted and never read.
  virtual uint32_t overheard() const = 0;

  // The pump: the runner calls it while it idles for the budget, so what the radio hears is
  // taken in while a job waits. The in-process mesh runs MeshCore's loop; a link client reads
  // its link.
  virtual void loop() = 0;

  // What this mesh cannot do (task p1.6-23). Asked for each of the fourteen core job types
  // (JobEnvelopes.h's kJobTypes) when the heartbeat is built, and once more before a job of one
  // of them is run: a type answered false is **not advertised**, so the server routes none of it
  // here (EXIT-NODES §9 - routing requires the type advertised), and a job of it that arrives all
  // the same is reported `unsupported` at no transaction with nothing sent, before `beginJob`.
  // The extension's types (IJobExtension.h) are not asked: those are the consumer's own.
  //
  // The default is *everything*, which is what every mesh was until now and what the in-process
  // mesh is: MeshCore on this board can send every packet the fourteen need. A link client
  // answers from what its link carries - the Walter's UART link cannot carry a trace, so it
  // answers false for "trace" and the unit never advertises it. Cheap, const, never blocks, and
  // `jobType` is one of the static strings of kJobTypes, so a `strcmp` is the whole of it.
  virtual bool supports(const char* jobType) const {
    (void)jobType;
    return true;
  }

  // ------------------------------------------------------------------ the flood scope

  // The region every flood of this mesh goes out in (meshmaster.dk's D-47; task p1.8-32): a
  // region's name, `*` for *no transport code at all*, or **nullptr for a mesh that says nothing
  // about scope** - whatever its radio holds decides, which is every exit node built before the
  // setting existed and what the heartbeat leaves the `flood` object out for. The string outlives
  // the call; nothing copies it.
  virtual const char* floodScope() const { return nullptr; }

  // Scoped or unscoped for the **next** flood, told per send and never per job (the companion's
  // own `send_unscoped`, examples/companion_radio/MyMesh.cpp at a2921870). A direct send ignores
  // it, and so does a mesh whose scope is `*` or nullptr - there is nothing to drop. The rule
  // that decides which send gets which is agent/FloodScope.h's and lives in the job runner.
  virtual void setFloodMode(FloodMode mode) { (void)mode; }

  // **One flood in a scope a job named** (task p1.29-86; meshmaster.dk's task p4.58-282). The
  // region every flood of this mesh goes out in is `floodScope()` above and is its owner's; a
  // `route.flood` may name another for **the next flood and that one only**, because a route
  // survey chooses the smallest scope that covers the exit nodes it is comparing and that choice
  // is the survey's rather than this board's. `flood.scope`, the stored setting and what
  // `get flood.scope` and the heartbeat say are untouched by it.
  //
  // `region` is a **public** region's name as `flood.scope` may carry one - never `*`, never a
  // private `$name`, at most `kFloodScopeNameCap` characters of the firmware's own name
  // alphabet. **`nullptr` drops a name already given**, which is what the end of such a job does
  // whether its flood went out or not; a mesh that takes names answers `true` to that.
  //
  // `false` is *this mesh cannot send in a scope it is given* - **the default**, which is what a
  // firmware built on this library has until it implements this, and the answer for a name the
  // mesh will not take. The job is then reported `unsupported` with **nothing on the air**: a
  // measurement made in the wrong scope is worse than no measurement, so nothing is sent at all.
  //
  // A mesh that takes one forgets it **when the send is over, sent or not**: the name is for one
  // flood, and a flood that never happened must not scope the next job's.
  virtual bool scopeTheNextFloodAs(const char* region) {
    (void)region;
    return false;
  }

  // ------------------------------------------------------------------ the path-hash width

  // The path-hash width every flood of this mesh originates, in bytes (task p1.10-39). The
  // library chooses a width in exactly one place - a trace to a **direct neighbour**, where there
  // is no learned hop to take a width from and the only hash is one it computes itself from the
  // repeater's key - and this is the number it chooses. Everywhere else it passes through the
  // width the claim's path carried, because the extra byte of a narrow hop belongs to no node.
  //
  // The default is `kFloodPathHashSize` above, **2**, which is the rail of this repository and
  // meshmaster.dk's D-33: path hashes are two bytes or more, never one, because two repeaters
  // that share a first byte both repeat a packet addressed to that byte - the first bench showed
  // exactly that, and so did job 20005 of 5 November 2026, a trace whose `86` could have been
  // any of three repeaters. A mesh that overrides nothing floods no narrower than the rail
  // allows. Override it only to say *wider*: 1, 2, 4 and 8 are what a trace packet can state
  // (`isTraceableHashSize`), and a mesh answering anything else makes a trace to a direct
  // neighbour `unsupported` rather than a frame nothing on the path can follow.
  virtual uint8_t floodPathHashSize() const { return kFloodPathHashSize; }

  // ------------------------------------------------------------------ the local door

  // **This job is answered without the air** (task p1.10-40): true from a beginJob() for a
  // repeater this mesh reaches by something other than the mesh, until the endJob() that closes
  // that job - and false between jobs. The one such mesh is the repeater-v2 unit's Walter, whose
  // own radio is wired to it over a UART: a job for *that* radio is served over the link (the
  // *local door* of `components/agent/include/walter_agent/link_mesh.h` in
  // twinoak.meshcore.walter-firmware) and nothing leaves an antenna.
  //
  // Such a job **neither waits for the airtime budget nor spends it**, and its exchanges count
  // no transaction. The budget exists to share one radio channel (EXIT-NODES §8), and a job that
  // never touches the channel has nothing to share: before this, a 34-line `config.read` of a
  // unit's own repeater was paced at the default *2 a minute, gap 20 s* and spent eleven minutes
  // waiting for air it was not going to use - on 7 November 2026 the first of those waits, about
  // 40 s, outlived the Walter's task watchdog and reset it mid-job.
  //
  // Such a job also **logs in with no material at all** (task p1.10-41): the door answers the
  // login itself, at admin, whatever it carried, so `loginMaterialFor` answers the empty string
  // at every class - `admin` included, where a claim with no password is otherwise *nothing to
  // log in with* and the job is refused unsent. A unit therefore configures its own repeater with
  // no admin password stored anywhere, and a password the claim did carry is not sent to a door
  // that would ignore it. If your mesh answers true, the login you are handed may be the blank
  // one at any class.
  //
  // Two things do **not** change for a local job. The **lease** still ends it: a lease is the
  // server's claim on the repeater and says nothing about the air. And the result's
  // `transactions` stays what EXIT-NODES §7 defines it as - "one request/response exchange with
  // one repeater over the mesh" - so a local job reports **0** of them, which is the reading that
  // keeps meshmaster.dk's planned load a figure about the air.
  //
  // The default is **false**: a mesh that overrides nothing is on the air for every job, which is
  // what every mesh was until now and what this board's `AgentMesh` is - the Heltec's radio is
  // its own and it has no local door. Cheap, const, never blocks.
  virtual bool answersLocally() const { return false; }

  // **Would a job for this repeater be answered without the air?** - the same door, asked for a
  // key **before** any job has begun (task p1.10-43). `answersLocally()` above cannot answer it:
  // it is true only from a `beginJob` to its `endJob`, and the caller that needs to know is the
  // one which **prices** a claimed job before it runs it (`AgentLoop::wakeJobs`). The two must
  // agree: this is true for a key exactly when a job begun for that key would make
  // `answersLocally()` true. The key is 64 lowercase hex characters, as a claim carries it and as
  // `beginJob` takes it; a key this mesh cannot parse is false, not an error.
  //
  // A job answered true here is priced at **its reply waits**: no airtime gaps and no
  // transactions, because neither is spent on a job that never touches the channel. Priced as air
  // instead, a 34-line `config.read` of a unit's own repeater looked like 34 x (20 s + 8 s), 952
  // s, to a wake that would really have finished it in seconds - and a wake slice shorter than
  // that refused, at no transaction and in no time at all, the very job `answersLocally()` made
  // fast.
  //
  // The default is **false**, as above: a mesh that overrides nothing is priced as air for every
  // job, which is what this board's `AgentMesh` is. Cheap, const, never blocks.
  virtual bool answersLocallyFor(const char* publicKeyHex) const {
    (void)publicKeyHex;
    return false;
  }

  // ------------------------------------------------------------------ a job's exchanges

  // The repeater this job is for, and the path the server knows to it (the hop hashes as the
  // claim carries them, `hashSize` bytes each). With no path the mesh floods, which is what
  // EXIT-NODES §3 asks for: the server never guesses, and a companion that knows no route finds
  // one. Returns false when the key is not 64 hex characters.
  virtual bool beginJob(const char* publicKeyHex, const uint8_t* pathHashes, uint8_t hopCount, uint8_t hashSize) = 0;

  // No job in flight: the peer is forgotten, the shared secret is wiped, and a RESPONSE from
  // anybody is released again before it is decrypted.
  virtual void endJob() = 0;

  // The server knows the repeater as a direct neighbour: a path of zero hops, which is sent
  // DIRECT with an empty path rather than flooded.
  virtual void setDirectPath() = 0;
  // The path is stale (a direct login along it got nothing back): forget it, so the next send
  // floods and the reply teaches a fresh one.
  virtual void forgetPath() = 0;

  virtual bool hasPath() const = 0;
  virtual uint8_t pathHopCount() const = 0;
  // The out-path as hex hops, for the result's `pathUsed`; returns how many were written.
  virtual int describePath(char hops[][8], int max) const = 0;

  // ------------------------------------------------------------------ the way back (task p1.21-71)

  // What telling the way back came to: whether a packet went out, how many hops it named, and
  // how long it needs to clear them before the next send may go.
  struct WayBack {
    // `NotTold` is a mesh that tells none at all - the default below, and what every mesh was
    // before this - and is not a failure; `Failed` is a mesh that tells one and could not.
    enum class How : uint8_t { NotTold, Failed, Told };
    How how = How::NotTold;
    uint8_t hops = 0;      // the hops the way back names; 0 is the empty path of a direct pair
    uint32_t clearMs = 0;  // how long the packet needs to clear those hops, by this mesh's figures
    // **Which of the three ways home this telling named** (task p1.34-98). `Reversed` for every
    // mesh that chooses none, which is what the default below is.
    WayHome from = WayHome::Reversed;
    // **A way home was known and is one byte a hop, so the way out reversed went instead** (D-33:
    // a path narrower than two bytes is kept as evidence and used for nothing). Only ever true
    // with `from == WayHome::Reversed`, and what the job's log says the reason by.
    bool narrowHomeIgnored = false;
    // **The path exactly as it went out**: the encoded `path_len` byte (6 bits of hop count, 2 of
    // hop width) and its bytes, so that the caller can remember what this repeater was told
    // without knowing how the mesh chose it - which is what the table of task p1.33-97 holds. A
    // `pathLen` of 0 with `how == Told` is the empty path of a direct pair.
    uint8_t pathLen = 0;
    uint8_t path[kWayBackPathBytes] = {};
  };

  // **Tell this job's repeater the way back to this exit node** (task p1.21-71), so that the
  // replies of this job come home along the hops the requests went out by instead of being
  // flooded at every repeater that can hear them.
  //
  // A repeater stores a way back only from a PATH packet the client sends it (`onPeerPathRecv`,
  // `examples/simple_repeater/MyMesh.cpp` ~L766-782 at a2921870), and this firmware sent none
  // until now: so every reply to an exit node was a flood, and a trace - which goes out and back
  // along the hops it names - said nothing about the way a reply would take. On 22 November 2026
  // a trace of TwinOak Ebeltoft through Risskov read 7 to 12 dB on all six receptions and two
  // logins two minutes later went unanswered.
  //
  // The library calls it **before every login that goes out direct**, each try, and once more
  // before the next send when a reply came home flooded all the same - never on a send that
  // floods, where there is no path to tell one along and nothing to tell it with. It is one
  // packet inside the login's own slot of the airtime budget and **counts no transaction of its
  // own**: EXIT-NODES §7 prices a login as one exchange and it stays one.
  //
  // It is **not a command**: *one send per command* is the rail for a line that changes a
  // repeater, and a way back told twice is the same way back. So nothing retries it and nothing
  // reads its answer - the way to know the repeater took it is that the next reply came direct.
  //
  // What the way back **is**, for a mesh that implements it: the hops of the path this job holds,
  // in the **opposite order**, at the width the path carried - a direct packet is routed by
  // `path[0]` and each hop takes itself off the front (`src/Mesh.cpp` ~L88-105 at the pin), while
  // a flood appends its hops at the end (~L344-356), so the way out read backwards is the way
  // home read forwards. For a pair of **no hops** it is the empty path, which a repeater stores
  // as *direct*.
  //
  // **The default tells nothing and says so**, so a mesh that overrides nothing - a host's, the
  // repeater-v2 unit's Walter, whose link protocol has no request for it - compiles and behaves
  // exactly as it did, and the library says one sentence about it in the job's log.
  virtual WayBack tellTheWayBack() { return WayBack(); }

  // ------------------------------------------------ the way home a flood proved (task p1.34-98)
  //
  // **The reply to a flooded request carries two paths.** Its payload names the hops the request
  // went **out** by, which is what `describePath()` above answers and what `hasPath()` becomes
  // true from. The packet itself arrives with the hops it came **home** by, in the order
  // travelled - the order a repeater sends along - and it is **not** to be reversed. Stock
  // MeshCore answers a flooded path return with `createPathReturn(..., pkt->path, pkt->path_len,
  // ...)`, which is that second path (`src/Mesh.cpp` ~L174-178 at the pin); this library told the
  // first one reversed and threw the second away, so the way out was proven by the flood and the
  // way home was assumed to be the same hops backwards.
  //
  // These three are that second path. `wayHome()` says whether one is held and where it came
  // from; `Reversed` is "nothing proved one", which is every mesh that overrides nothing.
  // `describeWayHome()` is the hops as hex, in the order travelled - **zero** of them with
  // `wayHome() != Reversed` is a reply heard with no hop between, which is a way home and not the
  // absence of one. A mesh that keeps one makes `tellTheWayBack()` tell it instead of the way
  // out reversed, and says so in `WayBack::from`.
  virtual WayHome wayHome() const { return WayHome::Reversed; }
  virtual int describeWayHome(char hops[][8], int max) const {
    (void)hops;
    (void)max;
    return 0;
  }

  // **The way home a claim named** (`path.home`), set once before the job's first send, in the
  // hop hashes the claim carries and at their own width. A mesh keeps it exactly as
  // `beginJob`'s path is kept and tells it in place of the way out reversed; a flooded reply of
  // the job itself replaces it, because that one is proved and this one is told. Called only
  // where the claim carried the member, so the default needs to do nothing at all.
  virtual void setClaimWayHome(const uint8_t* hashes, uint8_t hopCount, uint8_t hashSize) {
    (void)hashes;
    (void)hopCount;
    (void)hashSize;
  }

  // ------------------------------------------- the relay this exit node hears (task p1.34-99)
  //
  // **An exit node that sends direct through a hop hears that hop send the packet on.** The hop's
  // radio is the one this board is in earshot of, and a relayed copy of a direct packet is the
  // same packet: `Packet::calculatePacketHash` is taken over the payload type and the payload
  // (`src/Packet.cpp` ~L41-50 at the pin), and a hop changes neither - it takes its own hash off
  // the front of the path and retransmits. So a frame carrying the hash of a packet this board
  // has just sent **is** that packet, one hop further on.
  //
  // Job 83257 of 17 December 2026 is why this is here: twelve packets in three attempts for one
  // answer, and that ten of the twelve had been relayed took MeshView's seven hours of the Kibaek
  // exit node's own observer feed read by hand. The board had heard all of it with its own radio
  // and said nothing.
  //
  // It is **evidence and nothing else**: nothing waits, is sent again or fails because a relay
  // was or was not heard, no credential is marked by it and no routing reads it.

  // Which of the two sends a mesh is asked about. **Two at most are held** - a way back and the
  // send after it - because that is the pair one exchange of this library puts on the air: the
  // way back goes first, inside the command's own slot, and the command follows it.
  enum class AirSend : uint8_t { WayBack, Command };

  // What the air heard of one send.
  struct RelayHeard {
    // **This mesh held that send's hash and watched for it**: the send went out direct through
    // one hop or more and this mesh listens. False is *nothing to say* - a send that flooded, one
    // to a pair of no hops, a slot nothing has been sent in, and **every mesh that does not
    // listen at all**, which is what the default below is. A job whose mesh never says true
    // reports no `air` at all, rather than an `air` of zeroes that would read as *nothing was
    // relayed*.
    bool listened = false;
    // A frame carrying that packet's own hash came back. The **first** one: a packet two hops
    // away is relayed twice and the figure is about the first hop.
    bool heard = false;
    // How long after the send it was heard, in milliseconds. The caller holds this against its
    // own window - the wait for the send's answer, or `kWayBackRelayWindowMs` for a way back -
    // because the window is the library's to choose and not the radio's.
    uint32_t afterMs = 0;
  };

  // **Was this exit node's own packet heard again, from its first hop?** Cheap, const, never
  // blocks, and read by nothing but the job's `air` and its log.
  //
  // The default says **nothing was watched**, which is what a mesh that overrides nothing is: a
  // host's, and the repeater-v2 unit's Walter, whose link protocol has no word for a frame its
  // RAK merely overheard. Such a mesh's jobs carry no `air`, exactly as every job of every exit
  // node built before this task does.
  virtual RelayHeard relayHeard(AirSend which) const {
    (void)which;
    return RelayHeard();
  }

  // A login as ourselves (EXIT-NODES §7). With `password` empty or nullptr it is the ACL login,
  // which offers the repeater our own key and no secret at all; with one it is the guest or
  // admin login, and the plaintext that carried the password is wiped as soon as the packet is
  // encrypted (at most kMaxPasswordLen bytes go, as BaseChatMesh::sendLogin sends them). `tag`
  // is what the reply is matched by - 0 for a login, whose reply carries the peer's timestamp.
  virtual SendResult sendLogin(const char* password, uint32_t& tag) = 0;

  // REQ_TYPE_* with its request data, on the session the login opened.
  virtual SendResult sendRequest(uint8_t reqType, const uint8_t* data, uint8_t len, uint32_t& tag) = 0;

  // One CLI line as a TXT_MSG datagram of type CLI data, on the admin session. The mesh draws
  // the sender timestamp - the one the repeater judges replays by, which must be strictly above
  // the last one it saw from this key (MyMesh::onPeerDataRecv at a2921870 answers an equal one
  // with nothing and does not run the command) - from its unique-time series, puts it in the
  // packet and hands it back in `timestamp`; a retry calls again and gets a fresh one. The reply
  // is a TXT_MSG of the repeater's own and is awaited with awaitText(). `sensitive` is a line
  // made from a password: its frame, and the reply awaited for it, are printed with their bodies
  // as stars.
  virtual SendResult sendCli(const char* text, bool sensitive, uint32_t& timestamp) = 0;

  // The path-discovery request as the companion's CMD_SEND_PATH_DISCOVERY_REQ makes it: a
  // base-telemetry REQ, always flooded, whose reply comes back as a returned path. The last
  // resort of a discover.
  virtual SendResult sendDiscovery(uint32_t& tag) = 0;

  // A trace along the round-trip path, which is the way out, the repeater, and the way back.
  // `hashSize` is 1, 2, 4 or 8: a trace packet cannot express three-byte hashes, and asking for
  // them is Failed.
  virtual SendResult sendTrace(const uint8_t* roundTripHashes, uint8_t hashBytes, uint8_t hashSize, uint32_t& tag) = 0;

  // Wait for the RESPONSE (or TRACE) with this tag - 0 is "the next reply from the peer" -
  // pumping the mesh (and whatever `pump` is) meanwhile. Returns false on silence. The reply is
  // reply().
  virtual bool awaitReply(uint32_t tag, uint32_t timeoutMs, void (*pump)()) = 0;
  // Wait for a CLI reply: the first TXT_MSG of CLI data from the peer, which carries no tag.
  virtual bool awaitText(uint32_t timeoutMs, void (*pump)()) = 0;
  virtual const MeshReply& reply() const = 0;

  // **`uniqueTime()` is not here, and that is deliberate** (task p1.5-17, the follow-up task 15
  // left). The unique second every tag and every sender timestamp comes from is the *mesh's* to
  // draw: since task p1.5-15 every send draws its own and hands it back, nothing in the library
  // asks for one, and `LINK-PROTOCOL.md` §6.2 says the same of the link - "all timestamps the
  // client sends come from the RAK's clock, so the Walter never supplies one". Keeping it on the
  // interface would have made every implementation answer a question nobody asks, and the link
  // would have needed a request for it. The in-process mesh keeps the method as its own
  // (src/mesh/AgentMesh.h), because that is where the series is drawn.
};

}  // namespace mm
