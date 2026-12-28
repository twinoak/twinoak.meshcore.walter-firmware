// The two envelopes of the job protocol this firmware speaks: the claim's answer in, the result
// out (API §3, EXIT-NODES §6).
//
//   ClaimedJob(long Id, string Type, RepeaterRef Repeater, CredentialClass CredentialClass,
//              DateTime LeaseUntil, JobTimeouts Timeouts, JsonElement Payload,
//              JobCredential? Credential, PathInfo? Path, string? IdempotencyKey,
//              IReadOnlyList<long>? GroupWith)
//   ClaimResponse(DateTime ServerTime, IReadOnlyList<ClaimedJob> Jobs)
//   JobResultReport(string ClientId, Outcome Outcome, DateTime StartedAt, DateTime FinishedAt,
//                   IReadOnlyList<string>? PathUsed, int? Hops, int? RttMs, int? Transactions,
//                   JsonElement? Data, string? Log, string? FailedAt)
//   ExtendRequest(int Seconds) / ExtendReply(long JobId, DateTime LeaseUntil)
//   ProgressReport(JsonElement? Data, string? Note) / ProgressReply(long JobId, DateTime RecordedAt)
//
// (src/MeshMaster.Contracts/Envelopes.cs in twinoak/meshmaster.dk; the bytes are held against
// tests/fixtures/contracts/ClaimedJob.json, JobResultReport.json, JobResultReportFailed.json,
// ExtendRequest.json, ExtendReply.json, ProgressReport.json and ProgressReply.json.)
//
// Host-portable, like the envelopes beside it: the claim is read with ArduinoJson and the result
// is written by JsonWriter.h, and both are what test/test_claim exercises without a board.

#pragma once

#include <cstddef>
#include <cstdint>

#include <agent/ConfigApply.h>
#include <agent/ConfigRead.h>
#include <agent/Credentials.h>
#include <agent/FloodScope.h>
#include <agent/ReplyCodec.h>

namespace mm {

// How a job ended, as the server spells it (spec/API.md §3). The names on the wire are the
// camelCase enum names ContractsJson uses.
enum class Outcome : uint8_t { Ok, Failed, Unreachable, Unauthorized, Unsupported, Timeout };
const char* outcomeName(Outcome o);

// The fourteen types this firmware has a handler for - every type of API §3 - in the order
// JobTypes.All lists them: the four reads of task 03, the three of task 04 that carry a password
// (discover, acl.set, config.read), since task 05 the six that change a repeater
// (config.apply, cli, advert.request, clock.sync, password.set, reboot), and since task p1.29-86
// `route.flood` - **one** flooded login and nothing else on the air, which is what a route survey
// asks for and which no other type does (meshmaster.dk's task p4.58-282). The heartbeat sends
// exactly this list, and routing sends nothing else (task p3-53): the server asks for a
// `route.flood` only from an exit node that lists it, so a board on an older release is never
// asked to do something it would do differently.
constexpr int kJobTypeCount = 14;
extern const char* const kJobTypes[kJobTypeCount];
bool isKnownJobType(const char* type);

// A claim takes two at a time: one transaction is on the air at any moment anyway, and two is
// the status+telemetry pair the server schedules in one slot and claims together.
constexpr int kClaimMax = 2;

// As many job ids as the claim's `holding` can carry (task p1.20-70): the ids of the results this
// exit node keeps and has not had taken, which is what the offline buffer holds at most
// (`ResultBuffer::kMaxResults` - a static_assert in JobRunner.cpp holds the two together). A job
// in hand is never among them, because this library claims between jobs and never during one.
constexpr int kClaimHoldingMax = 8;

// The longest body `writeClaimRequest` can write: `{"max":N}` with both optional members and
// `holding` full. What the uplink's request buffer is sized by (src/agent/AgentClient.cpp), so
// that no claim this library can make is ever refused for want of room.
constexpr size_t kMaxClaimRequestLen = 256;

constexpr size_t kMaxJobTypeLen = 16;
constexpr size_t kMaxRepeaterLabelLen = 48;
constexpr size_t kMaxIdempotencyKeyLen = 80;
constexpr int kMaxClaimPathHops = 8;
constexpr size_t kMaxHopHexLen = 6;  // three bytes of hash
constexpr int kMaxGroupWith = 4;
constexpr size_t kPublicKeyHexLen = 64;
constexpr size_t kMaxCliCommandLen = 120;  // CliPayload.MaxLength: one line, and no command anybody types is near it
constexpr size_t kMaxCredentialCandidateLen = 8;

// PasswordSetPayload.Field: which password a password.set changes.
enum class PasswordField : uint8_t { None, Admin, Guest };
const char* passwordFieldName(PasswordField f);

struct ClaimedJob {
  long long id = 0;
  char type[kMaxJobTypeLen + 1] = {0};

  long long repeaterId = 0;
  char repeaterLabel[kMaxRepeaterLabelLen + 1] = {0};
  char repeaterKey[kPublicKeyHexLen + 1] = {0};  // 64 lowercase hex, or empty

  CredentialClass credentialClass = CredentialClass::None;
  uint32_t leaseUntil = 0;  // UNIX seconds

  int perHopMs = 4000;
  int loginMs = 8000;

  // `acl` is the level the repeater's ACL grants this exit node's own key: the material of an
  // acl-class job, and beside the admin password of an admin-class one the level the session's
  // last command puts the entry back to (task p4.1-60).
  bool hasAclLevel = false;
  // **A config.read's `facts`** (task p1.39-107; meshmaster.dk's task p4.74-337), which belongs
  // with the payloads below and stands here for one reason: the three bytes between
  // `hasAclLevel` and `aclLevel` were padding, so the claim's table is the size it was. Beside
  // `hasConfigKeys` there is none - that one ends an odd run of characters and the count after it
  // is aligned already - and the member cost eight bytes a claim there.
  //
  // `false` when the payload says so, and true for everything else: no member, `true`, a word, a
  // null, a server that has never heard of it. True is the read every claim got before the member
  // existed - its keys, then `ver` and `board`. False is its keys and nothing after them, and a
  // result that says neither `firmware` nor `board`.
  bool configFacts = true;
  int aclLevel = 0;

  // The passwords, when the claim carried one for the job's class (Credentials.h), and the new
  // one a password.set sets: a fixed buffer, wiped when the job ends.
  JobCredential credential;

  // **A region load may be open on this repeater** (task p1.33-96; meshmaster.dk's task
  // p4.64-294), beside the credential on the wire: `true` or absent, never `false`. It is the
  // server saying so - the repeater carries its mark, or somebody ticked *Close a region load
  // first* on the console form - and what it asks for is the line that ends a load before this
  // job's **first console line**, after its login where it has one. On a job that sends no console
  // line it is ignored, which here is nothing to do: such a job reaches `cliLine` never.
  bool closeRegionLoad = false;

  // **This job logs in to nobody** (task p1.33-97; meshmaster.dk's task p4.64-296): the claim's
  // `login`, whose one value is `none` - *send the request or the line and nothing before it*.
  // A value this firmware does not know is read as **absent**, which is what every claim said
  // before the member existed and what every claim says to an exit node whose heartbeat does not
  // carry `accessList`.
  //
  // The repeater answers a request from any key its access list holds with no login at all and
  // runs a console line for a key at admin with none (`handleRequest` and `onPeerDataRecv`,
  // examples/simple_repeater/MyMesh.cpp at a2921870), so the word costs nothing to obey - but
  // only where the level beside it meets what the type needs, which is `entryMeetsTheNeed` below.
  bool loginNone = false;

  // **The repeater's firmware level, as the server knows it** (task p1.36-103; meshmaster.dk's
  // task p4.66-301): `firmwareLevel`, beside the credential, a number or absent. It is
  // MeshCore's `FIRMWARE_VER_LEVEL` as the repeater's **last answered login** carried it, kept
  // with the pair on the server and handed back in the claim.
  //
  // A job that makes no login never sees a login reply, so until this task it never learned the
  // level and its console lines went bare - unprotected on exactly the paths a `none` job is
  // marked for. Such a job now takes the claim's level **for what a login would have told it**,
  // which is what `cliLineTakesPrefix` and `kCliPrefixVerLevel` are then weighed against
  // (agent/CliReplies.h). A job that **logs in** takes its own login's answer whatever the claim
  // says: that answer is the level of the firmware now, where the claim's is the level of the
  // firmware at the last login the server saw answered.
  //
  // Absent is what every claim said before the member existed, and reads as *nothing is known*:
  // a job that makes no login then sends its lines bare, as before.
  bool hasFirmwareLevel = false;
  uint8_t firmwareLevel = 0;

  // `credential.candidate` (task p4-55): `new` or `old` when the material is one of the two
  // candidates of an unverified credential. The job then logs in afresh whatever the cache
  // holds, because the server reads its outcome as the verdict on exactly this material. A
  // word, not a value.
  char credentialCandidate[kMaxCredentialCandidateLen + 1] = {0};

  // The payload, for the types whose payload says something: a config.read's `keys` (none
  // means the default list), an acl.set's `publicKey` and `level`, a config.apply's plan, a
  // cli's `command`, an advert.request's `flood`, a status's `version`, a password.set's
  // `field` and a route.flood's `scope`.
  // And a config.read's `facts`, which is `configFacts`, above: it stands beside `hasAclLevel`
  // because that is where a byte was free.
  bool hasConfigKeys = false;
  int configKeyCount = 0;
  char configKeys[kMaxConfigKeys][kMaxConfigKeyLen + 1] = {};
  bool hasAclSet = false;
  char aclSetKey[kPublicKeyHexLen + 1] = {0};
  int aclSetLevel = 0;
  ConfigApplyPlan apply;
  bool hasCliCommand = false;
  bool cliCommandTooLong = false;
  char cliCommand[kMaxCliCommandLen + 1] = {0};
  bool advertFlood = true;  // AdvertRequestPayload.Flood defaults to true: the flood is what refreshes paths

  // StatusPayload.Version (meshmaster.dk's task p4.3-68): whether this status read also makes
  // the owner-info request. **Absent is "read it"** - what every claim said before that task -
  // and `false` is the claim saying the server's record is fresh enough to spend nothing on,
  // which at the default schedules is twenty-three of a repeater's twenty-four daily reads.
  // readsOwnerInfo() below is the rule; this is only what the payload said.
  //
  // **The field is still called `version` on the wire** (meshmaster.dk's task p4.30-181): what it
  // suppresses grew from one line of the reply to three - the version, the node name and the
  // owner info - but a server that renamed the field would have gone silent to every exit node
  // built before that task. The name is the history; the meaning is readsOwnerInfo().
  bool statusVersion = true;
  PasswordField passwordField = PasswordField::None;

  // RouteFloodPayload.Scope (task p1.29-86): the region **this one flood** goes out in, or
  // nothing at all for the exit node's own scope as it is set. A region's name as
  // `flood.scope` may carry one; `*` is never one here, and neither is a name no region has -
  // both arrive as a name all the same and both are `unsupported` at the mesh
  // (IMesh::scopeTheNextFloodAs), with nothing sent, rather than quietly read as *absent* and
  // flooded in this board's own scope. The name is kept as the claim wrote it.
  bool hasFloodScope = false;
  char floodScope[kFloodScopeNameCap + 1] = {0};

  // What reachability knows for this (agent, repeater): the hops to set as the contact's
  // out-path before sending. Absent while nothing has been learned, and then the mesh floods.
  bool hasPath = false;
  int pathCount = 0;
  char pathHops[kMaxClaimPathHops][kMaxHopHexLen + 1] = {};

  // **`path.home`: the way back this claim names** (task p1.34-98; meshmaster.dk's task
  // p4.65-297). `pathHops` above is the way **out**; this is the way **home**, in the order
  // travelled - the order a repeater sends along - and it is **not** to be reversed. Where a claim
  // carries it, it is what the repeater is told the way back is; where it does not, the way out
  // reversed, as before this task. An **empty** list is a way home of no hops at all and is not
  // the absence of one, which is why `hasPathHome` is a member of its own.
  //
  // This server writes it in no claim yet (that task's deliverable 5 is a test that it does not),
  // so every claim on the air today reads exactly as it read before this task.
  bool hasPathHome = false;
  int pathHomeCount = 0;
  char pathHomeHops[kMaxClaimPathHops][kMaxHopHexLen + 1] = {};

  char idempotencyKey[kMaxIdempotencyKeyLen + 1] = {0};

  int groupCount = 0;
  long long groupWith[kMaxGroupWith] = {};
};

// Whether this firmware can run the job at all, and one sentence saying why not when it cannot:
// a type without a handler, a class the type cannot use (JobTypes.CredentialClasses on the
// server: status, telemetry and neighbours at guest, acl or admin - neighbours since task
// p1.2-10, which is the rule the pinned firmware has (REQ_TYPE_GET_NEIGHBOURS checks no
// permission at all); trace at none; discover at guest or admin - guest since task p1.4-14, the
// guest door's pairing step, which the server sends at that class; acl.set, config.read and the
// six writes at admin), a repeater with no key -
// and, belt beside
// the claim's braces (task p4.1-60), the **guest password on a pair that holds a grant**: a
// guest login from this key would rewrite the ACL entry to guest, so a claim that carries both
// is refused here whatever the server decided. Every refusal is `unsupported` rather than
// `failed`: "this firmware does not have what the job asked for" is what that outcome means,
// and it moves nothing in reachability, which is right for a transaction that never happened
// (EXIT-NODES §3).
bool canRun(const ClaimedJob& job, char* why, size_t whyCap);

// Jobs of one claim that share a login (EXIT-NODES §8): `groupWith` names them, and the repeater
// they are for is the session cache's own answer to the same question.
bool sharesLogin(const ClaimedJob& a, const ClaimedJob& b);

// Whether a status job also makes the owner-info request, which is one transaction more
// (EXIT-NODES §7). One rule, in one place, as StatusPayload.ReadsOwnerInfo is on the server:
// **every class a status read goes at**, unless the claim's payload says the server does not
// want the reply this time. A job of another type is false.
//
// Class `acl` alone fetched it until meshmaster.dk's task p4.30-181, because only the
// association's verify step needed the firmware version. The reply's other two lines - the node
// name and the owner info - are wanted for every repeater a person can see, somebody else's
// included, and `MyMesh::handleRequest` checks no permission at all for this request, so a guest
// login is answered it. The class is therefore no longer part of the question.
//
// It is not the whole of *when*: the firmware level the login reply carried is the other half,
// and a repeater below kOwnerInfoVerLevel is not asked (JobRunner's runStatus).
bool readsOwnerInfo(const ClaimedJob& job);

// **What a guest login is answered whole** (meshmaster.dk's task p4.30-180,
// `JobTypes.ServedWholeAtGuest`), read off `MyMesh::handleRequest` at the pin rather than off a
// table: `REQ_TYPE_GET_STATUS` checks no permission at all - its line is commented *guests can
// also access this now* - and neither does `REQ_TYPE_GET_NEIGHBOURS`. So `status` and
// `neighbours` are the two types a guest login serves **whole**.
//
// `telemetry` is **not** one of them although a guest login is answered it: `perm_mask` is forced
// to `0x00` for a guest sender, so the reply is the base channels and none of the sensors, and a
// read that quietly dropped the sensors would look like the sensors had gone. The access list is
// `sender->isAdmin()`, and every CLI line is admin's (`onPeerDataRecv` drops a text message from
// anybody below admin).
bool servedWholeAtGuest(const char* type);

// **Whether a login answered at `grantedRole` is enough to run this job anyway** -
// `GuestIsEnough.Covers` on the server and in the .NET agent, so that what one runs and the other
// reads cannot drift (meshmaster.dk's task p4.30-180, EXIT-NODES §7 *And guest is enough to read
// with*). Three things at once: class **`acl`**, a type served whole at guest, and a role
// **below read-only**, which on stock firmware is `guest` and nothing else.
//
// Such a login is still the evidence it was - an `acl` login answered at guest says the ACL entry
// our grant wrote is gone or demoted - and the result says so on `JobReport::loggedInAs`. What
// changes is that the reading is not thrown away with the login: AAR_LH, 10 November 2026, lost
// two *Read the neighbours* to a request this firmware would have answered.
//
// Every other class and every other type is judged as before, with `writeLoginBelowClassResult`.
bool guestIsEnough(const char* type, CredentialClass credentialClass, uint8_t grantedRole);

// ------------------------------------------------- a job on the access list (task p1.33-97)

// **The level a job of this type needs on the repeater's own access list** (MeshCore: read-only
// 1, read-write 2, admin 3), or **0** for a type that is never sent without a login. The same
// table as `AccessListJobs.LevelNeeded` on the server (meshmaster.dk's task p4.64-296), read off
// `MyMesh` at the pin rather than off a list of names:
//
//   `status`, `telemetry`, `neighbours`     **any entry**: `handleRequest` answers these three to
//                                           any key the access list holds and checks no level for
//                                           them, so read-only - the lowest an entry can be
//                                           granted at - is the whole bar
//   `config.read`, `config.apply`, `cli`,   **admin**: every one of them is a console line, and
//   `advert.request`, `reboot`,             `onPeerDataRecv` drops a text message from anybody
//   `clock.sync`, `acl.set`                 below admin without a word
//   everything else                         **0**: a `discover` and a `route.flood` **are** a
//                                           login, a `password.set` changes what the login is
//                                           made with, a `trace` never had one - and a type this
//                                           firmware does not know is 0 too
//
// **`clock.sync` and `acl.set` joined the second row in task p1.36-102** (meshmaster.dk's task
// p4.66-301). A `clock.sync` is the console line `time <secs>` and nothing else: task p1.33-97
// held it back because the repeater's clock used to be read off a login reply, and a job that
// makes none now reads it off its **first console reply** instead (`JobRunner`'s
// `noteRepeaterClock`), so the login it was kept for buys nothing. An `acl.set` is `setperm`, a
// console line too - but only the one form of it that takes **this exit node's own key off** may
// be run with no login, which is the level clause `entryMeetsTheNeed` adds below. `password.set`
// changes the very secret a login is made with and stays where it was.
uint8_t levelNeededOnTheEntry(const char* type);

// **Whether this claim may be run with no login at all**: it says `login: none` and the level it
// carries - the claim's `credential.acl`, which is the level the repeater's access list grants
// this exit node's own key - meets what the type needs. False for a claim that said nothing, for
// a type that is never sent without a login, for a claim that carries no level, and for a level
// below the need; the last of those ends the job `unauthorized` with nothing sent, because the
// server said a word this pair cannot keep.
//
// **And for an `acl.set` that is not the removal of this exit node's own key** (task p1.36-102).
// `setperm` is a console line and the type needs admin for one, but only one form of it may be
// sent with no login: `setperm <our own key> 0`, which the server claims `none` for a revoke.
// Any other key is somebody else's grant or revoke, and our own key at any level **but** 0 is the
// one line that cannot be asked twice (task p1.10-48) - both log in as they always did, whatever
// a claim says. `ownKeyHex` is this board's own public key; a caller that passes none cannot
// judge that clause and every `acl.set` is refused the word, which is where it was.
bool entryMeetsTheNeed(const ClaimedJob& job, const char* ownKeyHex = nullptr);

// Whether the lease this job was claimed under has run out (task 06). A claim's jobs are run one
// at a time and a job is minutes of airtime, so a server that went away under a claim - or a
// board that spent an hour on the one before - can reach a job the server has long since given
// back to the queue. Such a job is **not run**: nothing goes on the air for a lease somebody
// else may now hold, and the result is reported as `timeout` at no transaction. The result is
// still posted, late if it must be: the server takes a late result and de-duplicates on the
// client id (EXIT-NODES §5).
//
// `hasTime` is false while the board's clock is unset, and then no lease has run out: a board
// with no clock cannot tell, and refusing every job would be worse than running one late.
// `leaseUntil` of 0 is a claim that named no lease.
bool leaseLapsed(uint32_t leaseUntil, bool hasTime, uint32_t nowEpoch);

// POST /agent/v1/jobs/claim's body: `{"max":N}`, and after `max` two optional members, in this
// order (API §3; meshmaster.dk's task p4.47-253).
//
// **`transactionsLeft`** (task p1.20-69) - what the wake has left of the
// `maxTransactionsThisWake` its heartbeat stated, so that the server hands out no job this wake
// cannot pay for. **Below 0 is not stated** and the member is left out: an agent writes it in
// every claim of a wake after the first and never in the first, and a wake whose intent proposed
// no cap has nothing to say and writes none.
//
// **`holding`** (task p1.20-70) - the ids of the jobs this exit node is running or keeps a result
// for, oldest first. `holdingCount` **below 0 is not stated** and the member is left out, which
// is what an agent that does not say says; 0 writes `[]`, which says *nothing*, and the two are
// different things to the server. An agent that writes it writes it in **every** claim, and this
// library does: `JobRunner::claim` fills the list from the offline buffer for every claim it
// makes. At most `kClaimHoldingMax` ids are written; `holding` may be null when the count is not
// above 0.
//
// A body that does not fit `cap` is refused whole - 0 back, nothing written past the end - rather
// than cut in half: half a claim is a 400, and a 400 costs the wake its work.
size_t writeClaimRequest(int max, char* out, size_t cap, int transactionsLeft = -1,
                         const long long* holding = nullptr, int holdingCount = -1);

// The answer to a posted result (API §3: `{ jobId, state, duplicate, late }`), read for the one
// member of it this firmware acts on: **`jobsWaiting`** - whether a claim by this exit node now
// would be handed a job (task p1.20-69). The server writes it to an exit node whose last
// heartbeat stated an interval of its own and to no other, so a reply without it says nothing -
// and nothing is **false** here: an older server has never written it, and a wake that cannot be
// told there is more does what it always did, one claim.
//
// Never a reason to fail a result the server answered 200: a body that is not JSON, or not an
// object, is false too. Nothing else of the reply is read - the job id, the state, `duplicate`
// and `late` are the server's record of what it already has, and this firmware acts on none of
// them.
bool resultReplySaysJobsWaiting(const char* json, size_t len);

// **Whether this status is the server's verdict on the body that was posted** (task p1.22-72):
// the server answered, and its answer is about *this result* - the same bytes posted again at
// every wake for ever would be refused again. A result refused this way is dropped rather than
// kept (`JobRunner::flushResults`), which is what keeps the one result the server will not take
// from holding every result behind it; 24 November 2026 cost a repeater three hours of readings
// that way.
//
// The list, which is API §3's door as it answers a result: **400** (the envelope or the type's
// own contract), **404** (no such job, or this exit node never attempted it), **409** (the
// `clientId` belongs to another job), **410**, **413** (larger than the server will read) and
// **422**. And the ones that are **not**, each for the same reason - they say something about the
// caller, the clock or the server and nothing about the body: **401** (the token), **403** (an
// exit node its owner paused, which is answered again the moment the owner unpauses), **408**,
// **429** and every **5xx**. A status no server of ours has sent is not a verdict either: keeping
// a result is what this firmware has always done and dropping one cannot be undone.
//
// It is **not** `actionFor`'s `ServerAction::Discard` (agent/ServerPolicy.h), which is the same
// list **and 403**: that question is "retry this call now, or back off?", and a paused exit node
// should do neither. This one is "is this body finished?", and a pause is not an answer about a
// body. test_envelopes holds the two sets against each other so neither moves alone.
bool resultIsTheServersVerdict(int httpStatus);

// Reads the claim's answer. At most `max` jobs are kept - the server sends at most what was
// asked for, and a reply that says otherwise is not a reason to overrun a buffer. `count` is how
// many were read; `serverTime` is the claim's own clock. On refusal, `err` says why.
//
// `json` is **mutable and is parsed in place** (ArduinoJson's zero-copy mode): the document
// points into the caller's buffer and keeps no copy of any string, so a password in the claim
// exists in that buffer and in the job's credential and nowhere else - and the caller wipes the
// buffer the moment this returns (agent/AgentClient.cpp). The buffer is unreadable afterwards.
bool parseClaimResponse(char* json, size_t len, ClaimedJob* jobs, int max, int& count, uint32_t& serverTime, char* err,
                        size_t errCap);

// The bound API §3 puts on a result's free text.
constexpr size_t kMaxJobLogChars = 4000;

// **What a job heard of its own packets** (task p1.34-99; meshmaster.dk's task p4.65-297's
// `JobAir`). An exit node that sends direct through a hop hears that hop relay the packet on,
// because the hop's own radio is the one it is in earshot of - and until now it said nothing
// about it. Job 83257 of 17 December 2026 sent twelve packets in three attempts for one answer,
// and that ten of the twelve had been relayed took MeshView read by hand.
//
// It is **evidence and nothing else**: nothing waits, is sent again or fails because a relay was
// or was not heard. Absent from a job that sent nothing through a hop, and from every job of a
// mesh that does not listen (`IMesh::relayHeard`), which is what `has()` below answers.
struct JobAir {
  int sent = 0;        // packets sent direct through one hop or more, the ways back included
  int relayHeard = 0;  // those whose first hop was then heard sending them on, inside the window
  int asked = 0;       // those of `sent` that expect an answer - a way back expects none
  int answered = 0;    // the answers that came

  // Nothing was sent through a hop, so there is nothing to say and the member is left out.
  bool has() const { return sent > 0; }
};

struct JobReport {
  const char* clientId = "";
  Outcome outcome = Outcome::Failed;
  uint32_t startedAt = 0;
  uint32_t finishedAt = 0;

  bool hasPathUsed = false;
  const char* const* pathUsed = nullptr;
  int pathCount = 0;

  bool hasHops = false;
  int hops = 0;
  bool hasRttMs = false;
  int rttMs = 0;

  int transactions = 0;

  // The job type's result record, already written (JobResults.h), or nullptr.
  const char* data = nullptr;

  const char* log = nullptr;

  // **Where a failed job failed** (meshmaster.dk's task p4.17-136): one of the two words below,
  // or nullptr to leave the field out. `unreachable` is two different things - a login nobody
  // answered, which on stock firmware is also a wrong password, and a request lost twice after
  // a login that *was* answered - and only the first of them is a reason to tell an owner that
  // the stored password is probably wrong. The server reads a result without the field exactly
  // as it did before, so an older exit node is unaffected.
  const char* failedAt = nullptr;

  // **The tier the repeater answered the login at, when the job ran below the class it asked
  // for** (meshmaster.dk's task p4.30-180; API §3): one of `guest`, `read-only`, `read-write`,
  // `admin`, or nullptr to leave the field out. It is written for one case and no other - an
  // `acl`-class `status` or `neighbours` whose login was answered at `guest` and which ran all
  // the same (`guestIsEnough` above) - so the outcome is `ok`, `data` is the reading, and this is
  // what tells the server the login was not the one the job asked for: it moves the association
  // exactly as an `unauthorized` carrying the same tier does. **Absent means the login did what
  // the job asked for**, which is every other result and every result from an exit node built
  // before this.
  const char* loggedInAs = nullptr;

  // **What time the repeater thought it was, and what time this board thought it was at that
  // same moment** (meshmaster.dk's task p4.37-210; API §3, EXIT-NODES §7). A login reply begins
  // with four bytes of the repeater's own clock - `getRTCClock()->getCurrentTimeUnique()` in
  // `handleLoginReq` - which this firmware has always read as `MeshReply::tag` and thrown away.
  // They cost no request and no airtime, and they are the cheapest reading there is of a
  // repeater whose battery-backed clock started again from an old date.
  //
  // **Two numbers and no arithmetic here**: the server stores the difference. They go
  // **together or not at all** - one of them alone is a 400 on `repeaterClockS` - which is what
  // the single `hasClock` is for, and each is a `uint32_t`, which is exactly the range four
  // bytes hold and the range the server accepts. Absent from a job that reused a session and so
  // made no login of its own, from a job the mesh answered without the air, and from a board
  // whose own clock is not set; absent is also every result of every exit node built before
  // this, which the server reads exactly as it read them.
  bool hasClock = false;
  uint32_t repeaterClockS = 0;
  uint32_t agentClockS = 0;

  // **What the line that ends a region load came to** (task p1.33-96; meshmaster.dk's task
  // p4.64-294), last of all as `JobResultReport`'s own parameter order has it. Written whenever
  // that line was sent, **except** by an apply whose own load ended `OK - loaded` at the first
  // try, and absent from every other result and from every result of an exit node built before
  // this. agent/ConfigApply.h is the contract and the reading of the firmware.
  RegionLoadReport regionLoad;

  // **What this job did about logging in, when the claim told it to do nothing** (task p1.33-97;
  // meshmaster.dk's task p4.64-296), last of all as `JobResultReport`'s own parameter order has
  // it - after `regionLoad`. One of the two static strings below, or nullptr to leave the field
  // out, which is every job that logged in as before and every result of an exit node built
  // before this.
  const char* login = nullptr;

  // **Which way back this job told the repeater to send its replies along** (task p1.34-99;
  // meshmaster.dk's task p4.65-297), last of all as `JobResultReport`'s own parameter order has
  // it - after `login`, with `air` after these two. `pathUsed` above is the way **out**; this is
  // the way **home**, in the order travelled homewards, and nothing that reads it reverses it. An
  // empty list with `hasPathHome` true is *direct*, a way home of no hops at all.
  //
  // The two go **together or not at all**, which is what the one flag is for: a `pathHome` with no
  // `pathHomeFrom` is a result the server refuses. `pathHomeFrom` is `wayHomeName()`'s word for
  // where the hops came from - `reversed`, `flood` or `claim` - and where a job told more than one
  // way back, both are the **last** one it told.
  //
  // **Absent** from a job that told no way back: every job whose sends all flooded, every job of a
  // mesh that tells none, and every result of an exit node built before task p1.21-71.
  bool hasPathHome = false;
  const char* const* pathHome = nullptr;
  int pathHomeCount = 0;
  const char* pathHomeFrom = nullptr;

  // **What this job heard its first hop do with its own packets** (task p1.34-99). Written
  // whenever something went out direct through a hop and this mesh listens for the relay; absent
  // otherwise, which is `JobAir::has()`.
  JobAir air;

  // **The level this job's own answered login carried** (task p1.37-104; meshmaster.dk's task
  // p4.66-301), last of all as `JobResultReport`'s own parameter order has it - after `air`.
  // MeshCore's `FIRMWARE_VER_LEVEL`, the ninth byte of a login reply, which this firmware has read
  // since meshmaster.dk's task p4.30-181 and until now kept to itself.
  //
  // The server keeps it with the pair and hands it back in a claim's `firmwareLevel`, so that a
  // job which makes **no** login can still send its console lines with the prefix the repeater
  // reflects (task p1.36-103). Nothing had ever put one there: a claim can only say what a result
  // once said.
  //
  // **Absent** from a job that made no login of its own - a `none` job, a job on a session an
  // earlier job opened - from a login nobody answered, and from an answer that carried no level at
  // all, which is the legacy repeater's two letters `OK` and nothing else: a reply is zero-padded
  // to the cipher block, so a reply of the nine bytes less the last one is read as a level of 0 and
  // not as no level (`parseLoginReply`). A `none` job's **claim** may have told
  // this job the level (`JobRunner::Context::firmwareLevel` is filled from it); that is the
  // server's own reading handed back and is not written out again. It rides in the same place
  // `repeaterClockS` does - the reading of a login's answer - and is not held to it: a reply may
  // carry one and not the other.
  bool hasFirmwareLevel = false;
  uint8_t firmwareLevel = 0;
};

// The two words `JobReport::login` may carry, and the one a claim's `login` may (the server's
// `JobLogins`). Static strings, so a report can carry one without a buffer of its own.
extern const char kJobLoginNone[];  // no login was made at all: the first packet went out
// **What an older agent sends** (task p1.36-102). Until that task a packet of a `none` job that
// went unanswered earned one blank login to learn why, and the word said so. On a path that
// answers one exchange in seven that login was another packet to be lost, and a login that is not
// answered says nothing, so it is not made any more and this firmware never writes this word. It
// stays because the server still reads it from an agent built before the task, and because the
// fixture `JobResultReportLoginAfterSilence.json` is its bytes.
extern const char kJobLoginAfterSilence[];

// The two words `JobReport::failedAt` may carry (the server's `JobFailedAt`). Static strings, so
// a report can carry one without a buffer of its own.
extern const char kFailedAtLogin[];    // no login was answered: silence to the password, or a refusal
extern const char kFailedAtRequest[];  // a login was answered and the request after it was not

// **The longest envelope this writes before the result's `data`** (task p1.32-93), which is what
// lets a caller keep the data *inside* `out` - JobRunner::Scratch does, in its tail, and a V3 has
// 8 192 bytes back for it. The sum, over the bounds the runner's own report is made of:
//
//   `{"clientId":"..."`           a client id is `<job id>-<24 hex>` in a 48-byte buffer:  49 + 13
//   `,"outcome":"..."`            the longest of the five outcome words:                   11 + 14
//   `,"startedAt":"...."`         `formatUtc` into a 24-byte buffer:                       23 + 15
//   `,"finishedAt":"...."`        the same:                                                23 + 16
//   `,"pathUsed":[...]`           kMaxClaimPathHops hops, each a 7-character hex in quotes: 80 + 13
//   `,"hops":n,"rttMs":n`         two integers:                                             22 + 17
//   `,"transactions":n`           one more:                                                 11 + 17
//   `,"data":`                                                                                   8
//
// which is 332, and 512 is that with room left over. `writeJobResult` refuses whole, rather than
// reading bytes it has written over, if a caller's envelope ever runs past the data all the same.
constexpr size_t kJobResultPrefixCap = 512;

size_t writeJobResult(const JobReport& r, char* out, size_t cap);

// ---------------------------------------------------------------------------------------------
// The two calls the protocol has for a job that runs past its lease (API §3; task p1.5-15). The
// reference agent never makes them and nothing on the Heltec does yet; the uplink seam
// (IUplink.h) carries them so that another firmware can.

// POST /agent/v1/jobs/{id}/extend's body: `{"seconds":N}`, 1-1800 (ExtendRequest).
size_t writeExtendRequest(int seconds, char* out, size_t cap);

struct ExtendReply {
  long long jobId = 0;
  char leaseUntil[40] = {0};   // as sent
  uint32_t leaseUntilUnix = 0; // as parsed (Iso8601.h)
};
bool parseExtendReply(const char* json, size_t len, ExtendReply& out, char* err, size_t errCap);

// POST /agent/v1/jobs/{id}/progress's body: `{"data":<object>,"note":"..."}` (ProgressReport).
// `dataJson` is a JSON value already written, or nullptr to leave the field out; `note` likewise.
size_t writeProgressReport(const char* dataJson, const char* note, char* out, size_t cap);

struct ProgressReply {
  long long jobId = 0;
  char recordedAt[40] = {0};
  uint32_t recordedAtUnix = 0;
};
bool parseProgressReply(const char* json, size_t len, ProgressReply& out, char* err, size_t errCap);

}  // namespace mm
