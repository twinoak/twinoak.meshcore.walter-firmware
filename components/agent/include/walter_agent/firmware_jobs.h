// The firmware jobs of a repeater-v2 unit (task p4-05): meshmaster.dk's `twinoak.fw.offer`,
// `twinoak.fw.apply`, `twinoak.fw.state` and `twinoak.power.cycle` as the copied library's
// `mm::IJobExtension` (agent/IJobExtension.h), mapped onto what phase 2 and phase 3 built - the
// image store, the fetch of a release, the radio's update machine, the Walter's own, the
// supervisor's record and the kill line. **Nothing here decides anything an update machine
// decides**: the server names a release and a slot, the manifest and the six checks choose the
// file, the machines flash, prove, commit or roll back, and this reports what they journalled.
// The page this is written against is meshmaster.dk's `docs/dev/unit-protocol.md` §5 (task 127
// of its pile 4.14) and the contract fixtures `tests/fixtures/contracts/Firmware*.json` and
// `PowerCycle*.json`, copied under host_test/agent-core/; the report of this task maps each step
// of that page to the code below.
//
//   twinoak.fw.offer    phase 3's Fetch (core/update/fetch.h) with the payload's `base` under
//                       `server.url` and the server's token: the manifest and its signature
//                       (checks 1-3), the file for the slot from `{base}/files/` in ranges into
//                       the candidate slot, resumable across wakes through the store's own
//                       progress record; progress every kProgressEveryBytes through the uplink's
//                       `postProgress`, the lease extended through `extendLease` before the first
//                       byte and every kExtendEveryMs after; `stored` with the image id, the hash
//                       and the bytes, or the failed check's number and the reason. A wake whose
//                       budget ends the download mid-file posts **no result**: the lease is left
//                       to expire and the next wake's claim of the same job continues the file
//                       (unit-protocol.md §5 says so; the report says how a library whose runner
//                       always posts was made to post nothing - ResultGate below). The Walter's
//                       own product goes into the other application slot through the same six
//                       checks (SelfUpdate as the transfer target).
//   twinoak.fw.apply    RadioUpdate run **in slices inside the wake**, the lease extended while
//                       it runs, the bound on the wake raised to what an update may hold it open
//                       for; the result's `outcome` and `journal` from the machine's own
//                       transitions, bounded to the shape's 40 lines and 2 000 characters here;
//                       every precondition the machine refuses mapped to the result's seven
//                       refusal words where one fits. The candidate's hash must be the payload's
//                       `expectedSha256`, else `refused`; `firstInstall` only when the payload
//                       says so. An apply claimed while the other MCU's update is unconfirmed, or
//                       this firmware is on trial, is `refused` with `inProgress` (S-7). The
//                       Walter's own apply is SelfUpdate's switch, which ends in a restart: the
//                       job is journalled as **owed** first (kind::kAgentJob), and the result is
//                       posted by the next boot's first wake from that entry and the self-update's
//                       own, after the trial - whose third condition is the agent's heartbeat
//                       (walter_agent/agent_uplink_check.h).
//   twinoak.fw.state    the store's three records, what HELLO says is running, the slot's last
//                       apply from this object's journal entries, the Walter's two slots and the
//                       supervisor's incidents, into the result shape. Nothing on the air.
//   twinoak.power.cycle RadioPins::killCycle within the board's bounds (core/board/radio_pins.h)
//                       and the band's permission (core/power/interval_policy.h), then HELLO
//                       within the boot window; `offMs`, `radioBack` and the new `boot_id`.
//   twinoak.fw.provision  **the radio's base** (task p20-03): the console's own sequence of S-5a,
//                       driven by a job instead of by a typed line, under five conditions this
//                       unit asks of what it finds. The one job that can reach the door that
//                       erases a chip, and the only one of these that a person has to have asked
//                       for by name on meshmaster.dk.
//
// Every result is bounded: the data is written into one buffer of this object by the library's
// own writer and a result that would not fit is a bug a test catches. The journal of an apply is
// truncated here, never left to the server.
//
// Logic, like core/: no ESP-IDF include, no heap, every byte of state a member of this object -
// which is a namespace-scope object in main/, never a local (a few kilobytes of buffers).
#pragma once

#include <cstddef>
#include <cstdint>

#include <agent/IJobExtension.h>
#include <agent/JobEnvelopes.h>
// The library's bounded, heap-free JSON writer: one private method below takes one, so that the
// `lastTrial` object of an apply's result and of `twinoak.fw.state` is written once (task p11-03).
#include <agent/JsonWriter.h>

#include "core/board/radio_pins.h"
#include "core/board/slot.h"
#include "core/console/report_source.h"
#include "core/cycle/wake_guard.h"
#include "core/image/store.h"
#include "core/link/client/client.h"
#include "core/power/interval_policy.h"
#include "core/settings/settings.h"
#include "core/supervisor/supervisor.h"
#include "core/update/fetch.h"
#include "core/update/journal.h"
#include "core/update/radio_update.h"
#include "core/update/scanner_session.h"
#include "core/update/self_update.h"
#include "interfaces/backend.h"
#include "interfaces/clock.h"
#include "interfaces/wall_clock.h"
#include "walter_agent/modem_uplink.h"

// **The sequence of S-5a is named here and included only in the .cpp** (task p20-03): the object
// and its one status word, declared, so that nothing which includes this header is handed
// `core/nrf52/provision_door.h` and `core/nrf52/provision_grant.h` along with it. Rail R3b holds
// the include and the grant's maker to one file of this component.
namespace core {
namespace provision {
class Provision;
enum class Status : std::uint8_t;
}  // namespace provision
}  // namespace core

namespace agent {

namespace lc = core::link::client;

// The six types, as meshmaster.dk's `JobTypes` spells them, and the two products.
constexpr const char kOfferType[] = "twinoak.fw.offer";
constexpr const char kApplyType[] = "twinoak.fw.apply";
constexpr const char kStateType[] = "twinoak.fw.state";
constexpr const char kPowerCycleType[] = "twinoak.power.cycle";
// What the unit says about itself (task p13-01): the console's own lines by section, read only.
constexpr const char kReportType[] = "twinoak.report";
// A session of the radio as a scanner (task p16-04): the scanner image, a program of steps whose
// lines are posted as they come, and the golden image back - `core/update/scanner_session.h`'s
// machine, which `rak session` is the other door of.
constexpr const char kSessionType[] = "twinoak.noisescope.session";
// **The radio's base by a person's command, given on meshmaster.dk** (task p20-03; spec/SYSTEM.md
// S-5a as amended 2026-12-22; `tasks/phase-20/CONTRACT.md` §3). The one job that can reach the
// door of S-5a, and only under five conditions this firmware asks of what it finds.
constexpr const char kProvisionType[] = "twinoak.fw.provision";
constexpr int kFirmwareJobTypes = 7;
static_assert(kFirmwareJobTypes <= mm::kMaxExtensionTypes,
              "the heartbeat carries at most kMaxExtensionTypes extension types");

// The seven in the order `type()` answers them, so that one loop can ask something of all of them.
constexpr const char* kFirmwareJobTypeList[kFirmwareJobTypes] = {
    kOfferType, kApplyType, kStateType, kPowerCycleType, kReportType, kSessionType, kProvisionType};

// **A claimed type arrives cut to sixteen bytes** (`mm::kMaxJobTypeLen`), so these seven are told
// apart by their first sixteen characters and by nothing else (`isType` in the .cpp): the
// heartbeat advertises the whole word and the server routes by it, but the claim carries the short
// form. Three of them are longer than sixteen - `twinoak.power.cycle`, `twinoak.noisescope.session`
// and, since task p20-03, `twinoak.fw.provision`, whose first sixteen are `twinoak.fw.provi`.
// Held at compile time and not only in a test, because an eighth type that collided with one of
// these would be a job run by the wrong machine, and no test of that machine would notice.
constexpr bool sameFirst16(const char* a, const char* b) {
  for (std::size_t i = 0; i < mm::kMaxJobTypeLen; ++i) {
    if (a[i] != b[i]) return false;
    if (a[i] == 0) return true;
  }
  return true;
}
constexpr bool firstSixteenAreDistinct() {
  for (int i = 0; i < kFirmwareJobTypes; ++i) {
    for (int j = i + 1; j < kFirmwareJobTypes; ++j) {
      if (sameFirst16(kFirmwareJobTypeList[i], kFirmwareJobTypeList[j])) return false;
    }
  }
  return true;
}
static_assert(firstSixteenAreDistinct(),
              "two job types share their first sixteen characters: a claim cannot tell them apart");
constexpr const char kProductRepeater[] = "twinoak-repeater-firmware";
constexpr const char kProductWalter[] = "twinoak-walter-firmware";
// Where a release's files are under its base (unit-protocol.md §4).
constexpr const char kFilesDir[] = "files";

// The lease: an offer and an apply ask for this much when they begin and again every
// kExtendEveryMs while they run - well inside the server's thirty-minute ceiling on an extension
// and well ahead of a lease that is at least two minutes (meshmaster.dk's JobDefaults), so that a
// download or a proving period never runs past what the server believes this unit holds.
constexpr int kLeaseExtendSeconds = 900;
constexpr std::uint32_t kExtendEveryMs = 300000;

// **And what is asked before a step that cannot stop to ask again** (task p14-04): the server's
// ceiling on one extension, `MaxExtendSeconds`; more is refused as invalid. The radio's flash is
// one call of the flasher and takes a quarter of an hour - 14 min 44 s on 13 November and 14 min
// 51 s on 14 November by the unit's own journal - and meshmaster.dk sets a lease to *now plus what
// was asked*, even when it held more, so the thirty minutes the claim gave became the 900 above
// and the flash ended 15 seconds, then 8 seconds, before the lease. One image bigger again and the
// server fails the job while the unit is still flashing: the update goes through, the result
// arrives late, and a person has been told it failed. So before the candidate's flash, and before
// the golden image's flash on a rollback, the lease is extended whatever kExtendEveryMs says and
// for the whole of what the server allows. (meshmaster.dk stops shortening leases in its task 227.
// A unit must not depend on that.)
constexpr int kLeaseFlashSeconds = 1800;

// **And what a step's lease has to cover beyond the step itself** (task p18-03): the posting of
// its lines and the calls that follow, before the loop is anywhere it could ask for more. A step
// of the small room is one post of 8 192 bytes and one of the big room is eight, and after the
// last step come the `room` line, the golden image's lease and the result - so three minutes,
// against a step of at most `core::update::kStepSecondsMax` (300 s). The two together are 480
// seconds, inside `kLeaseExtendSeconds`, which is why one ordinary extension always covers a step
// and the lease's five-minute timer never has to fire inside one.
constexpr std::uint64_t kLeaseAfterStepMs = 180000;
static_assert(core::update::kStepSecondsMax * 1000u + kLeaseAfterStepMs <=
                  static_cast<std::uint64_t>(kLeaseExtendSeconds) * 1000u,
              "one ordinary extension must cover the longest step and the posting of its lines");

// A progress report every two of the download's 64 KB ranges: the job's page prints *412 kB of
// 1.2 MB*, and a report per range would be a request per range on a metered link.
constexpr std::uint32_t kProgressEveryBytes = 2 * 64 * 1024;

// The result's journal, as the server bounds it (meshmaster.dk's FirmwareJournalBounds): the unit
// truncates to this, and the server flags a row that carried more.
constexpr int kJournalMaxEntries = 40;
constexpr std::size_t kJournalMaxChars = 2000;
// A note of 72 bytes, which is also exactly what a session's `room` line needs
// (core::update::kRoomLineMax), so that the heap's five figures reach the server whole.
constexpr std::size_t kJournalNoteBytes = 72;
static_assert(kJournalNoteBytes >= core::update::kRoomLineMax,
              "a session's room line has to fit a journal note");

// One line of the journal a result and a progress report carry, as this object keeps it. At
// namespace scope and not inside the class, so that the writer below can be given an array of
// them by a test with the contract fixture's own values in it (task p16-04).
//
// `step` is a **pointer** and not a copy: every step word this firmware writes is static text
// (`stepWord`, `kSessionStepWords`, the stage names of core/update/), and forty copies of a word
// would be .bss the main task's stack has to be found around (rail R22).
struct JobJournalLine {
  std::uint32_t at_epoch = 0;
  const char* step = "";
  char note[kJournalNoteBytes] = {};
};

// The `journal` array of a result or a progress report, written once: an apply's and a session's
// are the same shape, and a reader who followed a job live must not see the story change when it
// finished.
void writeJournalLines(mm::JsonWriter& w, const JobJournalLine* lines, int count);

// The result's data buffer: a state result is some 700 bytes and an apply's journal at its bound
// a little over 2 kB with its envelope; 4 kB holds both with room, inside the library's own 8 kB.
constexpr std::size_t kDataBytes = 4096;
// An owed result's whole envelope (postOwedResult): the data above and the JobReport around it.
constexpr std::size_t kEnvelopeBytes = kDataBytes + 512;

// -- the report (task p13-01) --------------------------------------------------------------------

// The contract's ceiling on the whole data object. A reader who has to find a fault without the
// cable wants as much of the console in one answer as the library will carry, and the library's
// own buffer is 8 192 (mm::JobRunner::kDataCap).
constexpr std::size_t kReportDataBytes = 8000;
// The most names one payload may ask for, and the longest a name may be: a-z, as the contract has
// it. Both are the server's bound as well as this end's.
constexpr int kReportSectionsMax = 12;
constexpr std::size_t kReportNameMax = 16;
// What is kept back for `],"left":[...],"unknown":[...]}` while the sections are being written:
// every name asked for could end up in one of the two lists, each costing its quotes and a comma.
constexpr std::size_t kReportTailBytes = kReportSectionsMax * (kReportNameMax + 3) + 40;
// A section is not begun with less than this much room left for its text: an entry whose text
// could only be a few characters says less than naming the section in `left` does.
constexpr std::size_t kReportLeastText = 64;
// `{"name":"<name>","text":"","cut":false},` with the name at its longest.
constexpr std::size_t kReportEntryBytes = 40 + kReportNameMax;

// **The report's result and an owed result's envelope share one array**, because the DRAM of this
// board is counted to the byte (task p11-01, rail R22: the main task's stack has to come out of
// one free block, and 4 kB more of .bss moves the agent's 20 kB scratch into another heap). The
// two uses cannot overlap: `postOwedResult` runs after the heartbeat, outside any job, and a
// report is never owed - it is written, posted and done inside the one call that runs it.
constexpr std::size_t kResultBufferBytes = kDataBytes + kEnvelopeBytes;
static_assert(kResultBufferBytes > kReportDataBytes, "a report's result has to fit the buffer");

// After a power cycle the radio has the update machine's boot window to answer HELLO in.
constexpr std::uint32_t kPowerCycleHelloWindowMs = core::update::kBootWindowMs;
constexpr std::uint32_t kPowerCycleHelloIntervalMs = core::update::kBootHelloIntervalMs;

// The slices an apply is driven in: the machine's own idle, and **what the machine may take**,
// which is what this wake is held open for.
//
// It was `kRaisedBoundMax` - the most a wake could ask for, thirty minutes - until task p14-04.
// A whole run of the radio's machine is a flash and a proof **twice**, because a rollback is the
// path it exists for, and the unit's own journal says that is 38 min 40 s
// (`core::update::kWholeRunMs`). At thirty minutes the loop below broke out in the middle of the
// second flash: no result could be posted, the lease was left, and the next boot's resume put the
// radio right while meshmaster.dk failed the job. The bound is the machine's own number now, and
// `core/cycle/wake_guard.h`'s ceiling was raised to three quarters of an hour to leave room for
// it - because the guard counts from the **boot** and this machine from here, which is why
// `allow()` below is asked for what this wake has already spent as well.
constexpr std::uint32_t kApplyIdleMs = core::update::kStepIdleMs;
constexpr std::uint32_t kApplyBoundMs = core::update::kWholeRunMs;
static_assert(kApplyBoundMs <= core::cycle::kRaisedBoundMax,
              "an apply's bound has to be one a wake may ask for");

// -- a session as a job (task p16-04) ------------------------------------------------------------
//
// `twinoak.noisescope.session` is `core/update/scanner_session.h`'s machine driven by a claimed
// job instead of by a typed command: the program comes out of the payload, each step's lines are
// posted as the step hands them over, the journal goes out as progress a line at a time, and the
// result says how it ended. **Nothing of the session is decided here** - the machine checks, the
// machine flashes, the machine ends - and nothing of a scanner's line is kept, logged or
// journalled by this end (S-12): it goes into a post and nowhere else.

// The slices a session is driven in, and what the wake is held open for while it runs: the
// machine's own listening idle and two passes of the radio's update machine with the twenty-minute
// ceiling between them (`core::update::kSessionBoundMs`, 58 min 40 s - the number that set
// `core/cycle/wake_guard.h`'s ceiling).
constexpr std::uint32_t kSessionIdleMs = core::update::kListenIdleMs;
constexpr std::uint32_t kSessionBoundMs = core::update::kSessionBoundMs;
static_assert(kSessionBoundMs <= core::cycle::kRaisedBoundMax,
              "a session's bound has to be one a wake may ask for");

// The most one post of a scanner's lines carries, as the contract bounds it. A step's lines are
// cut into bodies of at most this, **at a line's end**, so that every line the server holds is a
// line the scanner sent whole. One room of 8 192 bytes is one body; the 64 kB of PSRAM task p16-05
// gives a step is eight.
constexpr std::size_t kLinesPostBytes = 8192;

// `NoiseScopeStepEndings`: how a step ended, in the contract's words - the machine's own five
// (`core::update::name`) and the sixth that is this end's, a step the session ended before. Not
// an overload of `name()`: the argument's namespace is `core::update`, so a call would find that
// one too and neither would win.
constexpr const char kStepNotRun[] = "notRun";
const char* endWord(core::update::StepEnd end);

// The result's `outcome`: the three ways a session ends (`NoiseScopeSessionOutcomes`).
enum class SessionOutcome : std::uint8_t { kNone = 0, kRestored = 1, kRefused = 2, kStuck = 3 };
const char* name(SessionOutcome outcome);

// One row of the result's `steps`, as `NoiseScopeStepResult.json` has it: how the step ended, and
// what it handed to its posts.
struct SessionStepResult {
  const char* ended = kStepNotRun;
  std::uint32_t lines = 0;
  std::uint32_t bytes = 0;
};

// The whole result, as `NoiseScopeSessionResult.json` has it, member for member and in its order.
// `scanner` and `refusal` are left out when they are null or empty, as the contract says.
struct SessionResult {
  SessionOutcome outcome = SessionOutcome::kNone;
  const char* scanner = nullptr;   // the version of the scanner image that ran
  SessionStepResult step[core::update::kStepsMax];
  std::size_t steps = 0;           // one for every step of the payload, in order
  std::uint32_t lines = 0;         // what the unit handed to posts in all
  std::uint32_t lines_unanswered = 0;  // ... and of those, the ones in posts nothing answered
  const char* refusal = nullptr;   // one of the session's own words; absent unless refused
};

// The result into `out`; the length, or 0 when it did not fit. A free function with the journal
// passed in, so that a test can write the contract fixture's own values and compare the bytes
// (host_test/agent/test_a_session_is_a_job.cpp).
std::size_t writeSessionResult(const SessionResult& result, const JobJournalLine* journal,
                               int journal_count, char* out, std::size_t cap);

// The payload into a program, by task p16-03's own rules (`core::update::judge`): the slot and one
// to six steps. False when it is not a program this firmware will run - too many steps, a command
// that is not a measuring one, seconds outside their bounds, a payload the claim could not keep -
// and `why` is then the one phrase that says which rule, for the journal's `check` line.
bool readSessionPayload(const char* payload, std::size_t len, core::update::Program* program,
                        long long* slot, const char** why);

// -- the radio's base as a job (task p20-03) -----------------------------------------------------
//
// `twinoak.fw.provision` is `core/provision/`'s seven steps - the same object, the same door, the
// same grant type - driven by a claimed job instead of by a typed line (spec/SYSTEM.md S-5a as
// amended 2026-12-22; `tasks/phase-20/CONTRACT.md` §3). **Nothing the server says decides
// anything**: the five conditions below are asked by this unit of what it finds, in the
// contract's order, and the payload's `radio` is only the name a person typed, which the door
// compares with FICR itself.
//
//   golden    the store holds no golden image for this slot: this unit has never installed this
//             radio. Asked first, and **the debug port is not opened at all** where it refuses -
//             a radio in service is never touched by this job, and that holds for a check too
//   answers   nothing answers a HELLO on the slot's link in this wake. The same: no port
//   closed    the access port is open at attach. A closed port is the cable's - a job never
//             carries `locked` or `locked:<key16>`, and `grantFromJobCommand` cannot express them
//   held      the chip does not hold this base already. One that does is left exactly as it is:
//             it needs an image, not a base, so a job run twice erases once
//   radio     the payload's `radio` is this chip's device id
//
// A payload with no `radio` is a **check**: the unit reads the radio, writes nothing, and reports
// what a provision would be refused with now. The debug port's rules above hold for it too.

// `FirmwareProvisionOutcomes`: the five ways the job ends. `checked`, `provisioned` and `held`
// are an envelope outcome of `ok`; `refused` and `failed` are `failed`.
enum class ProvisionOutcome : std::uint8_t {
  kNone = 0,
  kChecked = 1,
  kProvisioned = 2,
  kHeld = 3,
  kRefused = 4,
  kFailed = 5,
};
const char* name(ProvisionOutcome outcome);

// `FirmwareProvisionRefusals`: every word `refusal` may say. The five conditions first, in the
// contract's order, then the eight a precondition of the sequence's own step 1 and step 2 becomes.
// **Every `core::provision::Status` maps to one of these or to `failed`**, in one table in the
// .cpp (`refusalFor(core::provision::Status)`), with a test per row.
enum class ProvisionRefusal : std::uint8_t {
  kNone = 0,
  kGolden = 1,       // the store holds a golden image for the slot
  kAnswers = 2,      // something answered a HELLO in this wake
  kClosed = 3,       // the access port was closed at attach
  kHeld = 4,         // the chip holds this base already
  kRadio = 5,        // `radio` is not this chip's device id
  kNoBase = 6,       // the store holds no base for the slot
  kOtherBase = 7,    // it holds another file than the payload names
  kBaseRefused = 8,  // the stored base fails §4a's rules again
  kBattery = 9,      // a reading that is low or falling (no reading at all refuses nothing)
  kBusy = 10,        // an update, the supervisor or another slot holds the radio
  kNotNrf52840 = 11,
  kVariant = 12,     // INFO.VARIANT is not in this build's table
  kSwd = 13,         // the debug port did not answer
};
const char* name(ProvisionRefusal refusal);
// The sequence's status as one `refusal` word, or kNone where the status is a failure after the
// work began and the outcome is `failed` instead. One table, one row a status.
ProvisionRefusal refusalFor(core::provision::Status status);
// ... and whether that status is a `refused` (nothing was written and nothing was going to be) or
// a `failed` (a step did not end). The two together are the whole of §3's mapping.
bool refusedRatherThanFailed(core::provision::Status status);

// `FirmwareProvisionResult.json`, member for member and in the contract's order. Every field is
// written every time - the fixture's own `reason` says *every field of the shape, so a parser
// meets each* - so a reader never has to know which outcome leaves which out.
struct ProvisionResult {
  ProvisionOutcome outcome = ProvisionOutcome::kNone;
  long long slot = 0;
  char device_id[17] = {};  // 16 hex digits, upper case; empty when the chip was not read
  char variant[5] = {};     // the chip's variant as it reads; empty when not read
  const char* port = "unread";  // `open`, `closed` or `unread`
  bool answers = false;
  bool golden = false;
  char base_sha256[2 * core::image::kSha256Size + 1] = {};  // the base the unit holds; empty when none
  bool holds_base = false;
  ProvisionRefusal refusal = ProvisionRefusal::kNone;
  char reason[121] = {};    // the unit's own sentence, at most 120 characters
  int step = 0;             // 0 to 7: the last of S-5a's steps that ended
  bool erased = false;
  std::uint32_t ms = 0;
};
// The result into `out`; the length, or 0 when it did not fit. A free function, so that a test can
// write the contract fixture's own values and compare the bytes.
std::size_t writeProvisionResult(const ProvisionResult& result, char* out, std::size_t cap);

// **What a whole run of this job may hold the wake open for.** The arithmetic, from
// `docs/bench.md` §4a's measured and predicted figures for a real ~180 KB base at 125 kHz:
//
//   the check's compare pass      every word read back, 866 µs a word      ~40 s
//   the erase                     tERASEALL 169 ms typical, polled         <1 s
//   the write                     447 µs a word                           ~21 s
//   step 6's compare again        866 µs a word                           ~40 s
//   the pin reset and bootloader  spacing plus kBootloaderSettleMs         ~2 s
//   the base's reader over the stored HEX, ~98 passes a walk, three walks  the rest
//
// which is the typed command's *about a minute and a half* and one compare pass more: under three
// minutes on the figures this firmware has. Ten minutes is more than three times that, and a
// **bound, not a budget** - a run that ends sooner gives the time back. The lease asked for before
// the sequence is `kLeaseFlashSeconds`, the server's ceiling, because the seven steps are one call
// that cannot stop to ask again, exactly as a flash is.
constexpr std::uint32_t kProvisionBoundMs = 600000;
static_assert(kProvisionBoundMs <= core::cycle::kRaisedBoundMax,
              "the provision's bound has to be one a wake may ask for");
static_assert(static_cast<std::uint64_t>(kLeaseFlashSeconds) * 1000u >= kProvisionBoundMs,
              "one lease has to cover the whole of a run this end cannot interrupt");

// -- the words of the result shapes --------------------------------------------------------------

// `FirmwareApplyOutcomes`: the four ways an apply ends.
enum class ApplyOutcome : std::uint8_t { kNone = 0, kCommitted = 1, kRolledBack = 2, kRefused = 3, kStuck = 4 };
const char* name(ApplyOutcome outcome);

// `FirmwareRefusals`: the eight preconditions the server has a word for. A precondition without
// one (no candidate, the wrong role or board, an unreadable image, the candidate another file than
// the one offered) is `refused` with no word and the reason in the journal's `check` line - and
// `host_test/agent/test_every_refusal_has_a_word.cpp` is where the ones with none are named, one
// by one, so that a refusal added later is in neither list and fails a test rather than a unit.
enum class Refusal : std::uint8_t {
  kNone = 0,
  kBattery = 1,
  kLink = 2,
  kClock = 3,
  kInProgress = 4,
  kNoGolden = 5,
  kBadList = 6,
  kOrder = 7,
  // **The flash did not begin** (task p18-06): the debug port gave up twice before anything was
  // written, and the radio is as the job found it. `flash` in `FirmwareRefusals` and in
  // `NoiseScopeRefusals` alike (meshmaster.dk's task 260).
  kFlash = 8,
};
const char* name(Refusal refusal);
// The machines' own reasons, in the server's words where there is one.
Refusal refusalFor(core::update::Reason reason);
Refusal refusalFor(core::update::SelfReason reason);
// The radio update's states as the journal's `step` words (unit-protocol.md §5: `check`,
// `flashing-candidate`, `booting`, `proving`, `committing`, `rolling-back`, `restored`, `done`).
const char* stepWord(core::update::State state);

// -- the journal entry: kind::kAgentJob, 48 bytes ------------------------------------------------
//
//    0  job_id      i64   the server's job id
//    8  state       u8    kOwed: a Walter apply switched, or a session was opened, and the result
//                         is owed to the next boot; kPosted: the owed result went; kEnded: an
//                         apply or a session ended, for `state`'s lastUpdate
//    9  outcome     u8    an ApplyOutcome (kEnded and kPosted). **A session's three outcomes are
//                         carried in the same byte** (task p16-04): `restored` is kCommitted,
//                         `stuck` is kStuck and `refused` is kRefused, and nothing but this
//                         object's own log line reads it back for a session - the result's word
//                         is written from the journal's session mark, not from here
//   10  product     u8    0 the radio's, 1 the Walter's, 2 a session of the radio as a scanner
//   11  slot        u8
//   12  at_epoch    u32   0 when the unit had no time of day
//   16  hash16      16 B  the first sixteen bytes of the image's SHA-256
//   32  to_version  12 B  `X.Y.Z` the slot ran afterwards (core/update/self_update.h's short form)
//   44  steps       u8    a session's payload had this many steps
//   45  spare       1 B
//   46  http        u16   kNotTaken: the status the server answered the result with (0 otherwise)
//
// **`kNotTaken` is how a result stops being owed** (task p18-06). The server's door answers a
// result whose body it will not take with a 400, a 404 or a 409 - its verdict on the body, which
// the same body will get again at every wake for ever - and this entry is what says the verdict
// was heard: it is written after the owed one, so `resultOwed()` (which reads the newest agent
// entry) finds it and nothing is posted again, and the status it carries is the one answer the
// journal keeps of it.
enum class JobEntryState : std::uint8_t {
  kNone = 0,
  kOwed = 1,
  kPosted = 2,
  kEnded = 3,
  kNotTaken = 4,
};

struct JobEntry {
  long long job_id = 0;
  JobEntryState state = JobEntryState::kNone;
  ApplyOutcome outcome = ApplyOutcome::kNone;
  std::uint8_t product = 0;
  std::uint8_t slot = 0;
  std::uint32_t at_epoch = 0;
  std::uint8_t hash16[core::update::kHash16] = {};
  char to_version[core::update::kShortVersion] = {};
  // A session's payload had this many steps (task p16-04), in the first spare byte: a result
  // posted after a restart has no payload to count them from, and the contract wants a row for
  // every step. 0 on an apply's entry and on every entry written before that task.
  std::uint8_t steps = 0;
  // The status the server answered a result with, on a `kNotTaken` entry and nowhere else
  // (task p18-06). 0 on every other entry and on every entry written before that task.
  std::uint16_t http_status = 0;
};

// The `product` byte's four values, for the entries this object writes and reads back.
constexpr std::uint8_t kProductForRadio = 0;
constexpr std::uint8_t kProductForWalter = 1;
constexpr std::uint8_t kProductForSession = 2;
// **The radio's base by job** (task p20-03). S-5a gives the console's own command no journal - a
// failure leaves the radio erased and the command starts from erased, so there is nothing to
// resume - but a command that arrived from somewhere else leaves the unit's own record of it:
// that a job asked, which job, which radio, and how it ended. On an entry of this product the
// `outcome` byte carries a **ProvisionOutcome** and `hash16`'s first eight bytes carry the
// chip's DEVICEID, FICR's word 1 first, as the sixteen digits are written - the same overloading
// a session's three outcomes already make of that byte, and nothing but this object's own log
// line reads either back.
constexpr std::uint8_t kProductForBase = 3;
constexpr std::size_t kDeviceIdBytes = 8;

constexpr std::size_t kJobEntryBytes = 48;
static_assert(kJobEntryBytes <= core::update::kPayloadMax, "the entry has to fit a journal payload");
void encode(const JobEntry& entry, std::uint8_t out[kJobEntryBytes]);
bool decode(const core::update::Entry& entry, JobEntry* out);  // false unless it is an agent job entry

// The entry in words, for the console's `journal` (task p25-04): which job, of which product, in
// what state and for which version; and under it the slot, the image and when. The `outcome` byte
// is read as the product's own (a session's three words, the base's five).
void describe(const JobEntry& entry, char* first, std::size_t first_cap, char* second,
              std::size_t second_cap);

// -- what one wake tells the jobs ----------------------------------------------------------------

struct WakeContext {
  bool uplink_up = false;
  core::power::Band band = core::power::Band::kUnknown;
  core::power::Allowance may{};
  bool on_trial = false;        // this firmware is proving itself (S-6): no apply
  bool update_running = false;  // an update of either MCU is mid-run (S-7): no apply
  // **Nothing about the radio's health is passed in here** (task p9-03). There are two facts and
  // they are not the same one:
  //   - *this end has no key to tell a job for its own repeater by* - what the **claim** needs,
  //     and it is the radio's identity, read before every wake and reported in one line
  //     (walter_agent/agent_backend.h, walter_agent/identity.h);
  //   - *the link is known down* - a **classification of the supervisor's**, which is what an
  //     apply's two refusals and a self-switch's trial read, through
  //     `core::supervisor::linkKnownDown()` / `radioKnownDown()` and off the supervisor this
  //     object is already given (`Parts::supervisor`).
  // p8-04 built one flag out of "there is no frame session" and gave it to the second, which made
  // a scanner slot and a slot awaiting its first install into dead radios.
  // The battery as this wake read it (the median of the wake's readings), for the power cycle's
  // own floor - the supervisor's rung 3's (core/supervisor/supervisor.h, kPowerCycleMinMv).
  bool battery_known = false;
  std::uint16_t battery_mv = 0;
  std::uint64_t deadline_ms = 0;
  // The most an offer's download may fetch this wake, in bytes: an LTE plan is metered in bytes,
  // and a wake that would pass it stops at a resumable range boundary and the next wake continues
  // (core/net/download.h). 0 is the whole file. The library prices a job by transactions and a
  // download is minutes, so the wake's **time** cannot be what stops a half-done download - it
  // would stop the library starting the job at all - which is why the cap is bytes.
  std::uint64_t download_bytes = 0;
};

// What the jobs of one wake did, for the seam's answer (interfaces/backend.h): the bits of the
// closed set they carried out, the one update step that went, and the time the machines took.
struct Did {
  std::uint8_t asks = 0;
  interfaces::Ask carried = interfaces::Ask::kNothing;
  std::uint32_t outside_ms = 0;
};

struct FirmwareJobCounters {
  std::uint32_t offers = 0;
  std::uint32_t offers_stored = 0;
  std::uint32_t offers_refused = 0;      // a check, a bad URL, a denial
  std::uint32_t offers_left_leased = 0;  // the budget ended the download: no result, the lease expires
  std::uint32_t applies = 0;
  std::uint32_t committed = 0;
  std::uint32_t rolled_back = 0;
  std::uint32_t refused = 0;
  std::uint32_t stuck = 0;
  std::uint32_t switches = 0;            // the Walter's own: a switch asked for
  std::uint32_t owed_posted = 0;         // results posted after a boot, from the journal
  std::uint32_t states = 0;
  std::uint32_t reports = 0;           // `twinoak.report`: the console read out, changing nothing
  std::uint32_t reports_cut = 0;       // of those, ones whose last section did not fit whole
  std::uint32_t power_cycles = 0;
  std::uint32_t power_cycles_refused = 0;
  std::uint32_t progress_posted = 0;
  std::uint32_t extends = 0;
  std::uint64_t bytes_downloaded = 0;
  std::uint32_t malformed = 0;           // a payload this firmware could not read
  // **Down here and not beside `progress_posted`, where it belongs to a reader** (task p14-04):
  // this structure has a `std::uint64_t` in the middle of it, and a nineteenth `std::uint32_t`
  // *before* that member costs eight bytes of .bss rather than four - the padding before the
  // 64-bit field, and the padding at the end. Eight bytes is not nothing here: rail R22 and task
  // p11-01, where .bss that moved the agent's 20 kB scratch into another heap left the main task
  // 216 bytes. After `malformed` it is free.
  std::uint32_t progress_refused = 0;    // a progress call the server would not take, or did not answer
  // A session as a job (task p16-04). **Here at the end, and in fours**: the `std::uint64_t`
  // above means a member added before it costs eight bytes of .bss rather than four, and an odd
  // number of members after it costs four at the end of the structure.
  std::uint32_t sessions = 0;            // `twinoak.noisescope.session`: ones begun
  std::uint32_t sessions_refused = 0;    // ... and ones refused before the radio was touched
  std::uint32_t lines_posted = 0;        // lines of a scanner handed to a post
  std::uint32_t lines_unanswered = 0;    // ... of those, the ones in posts nothing answered
  // Task p18-03's two. **In fours, for the reason above**: two more members after the
  // `std::uint64_t` cost the eight bytes they are, where one would cost eight as well.
  std::uint32_t steps_lossy = 0;         // steps that ended having lost bytes at the port
  // **The tripwire, and it must stay nought** (task p18-03): a call to the server this end
  // refused to make because a step's command had been said and the step had not ended. The three
  // methods that reach the server during a session ask first, so the shape of the loop is not the
  // only thing holding the rule - and if the loop's shape is ever broken, no byte goes out
  // mid-step and this number says it did not. Every session test checks it.
  std::uint32_t calls_in_step = 0;
  // **Results the server's door would not take** (task p18-06): a 400, a 404 or a 409 on the body,
  // which is a verdict the same bytes would get again for ever. The entry is settled when one
  // comes and the journal keeps the status; this is how many times it has happened. An eighth
  // member after the `std::uint64_t` above, which is where the padding already was.
  std::uint32_t results_not_taken = 0;
  // The radio's base by job (task p20-03), in a pair for the reason the two above are one: a
  // check and a provision that was asked for, and of those the ones that wrote the base. A
  // refusal is `provisions - provisioned - checks`, so three numbers answer every question and
  // two of them are all that is kept.
  std::uint32_t provisions = 0;   // `twinoak.fw.provision`: jobs run, checks and provisions alike
  std::uint32_t provisioned = 0;  // ... of those, the ones that ended `provisioned`
};

class FirmwareJobs final : public mm::IJobExtension, public ResultGate {
 public:
  // What the jobs map onto. The pointers may be null in a build that has no store, no journal,
  // no machine: the job then answers `failed` in one sentence. `guard` raises the bound on the
  // wake for an apply; null in a test that drives the clock itself.
  struct Parts {
    core::image::Store* store = nullptr;
    core::update::RadioUpdate* update = nullptr;
    core::update::SelfUpdate* self = nullptr;
    core::update::Fetch* fetch = nullptr;
    core::update::Journal* journal = nullptr;
    core::supervisor::Supervisor* supervisor = nullptr;
    core::cycle::WakeGuard* guard = nullptr;
    // What `twinoak.report` reads the unit out of (task p13-01): the console, behind the seam
    // core/console/report_source.h. Null in a build with no console - every host test but the
    // report's own - and the job then answers `failed` in one sentence.
    core::console::ReportSource* report = nullptr;
    // A session of the radio as a scanner (task p16-04): **the same object the wake cycle is
    // given**, which is what makes "one a wake" and "an open one is ended, never begun again"
    // true of a job and of a typed command together. Null in a build with no store, no journal or
    // no update machine - every host test but this job's own - and the job then answers `failed`
    // in one sentence. Rail R20 holds `start()` to this caller and the console's verb.
    core::update::ScannerSession* session = nullptr;
  };

  FirmwareJobs(const Parts& parts, core::board::RadioPins& pins, core::board::SlotLock& slots,
               lc::Client& radio, ModemUplink& server, core::settings::Settings& settings,
               interfaces::Clock& clock, interfaces::WallClock& wall);

  // The console `twinoak.report` reads the unit out of (task p13-01). Not in Parts, because the
  // console is built **after** this object - it is handed the agent's four probes - so main/ and
  // the bench hand it over here, in the one line after the console exists.
  void readTheUnitFrom(core::console::ReportSource* report) { parts_.report = report; }

  // **The one sequence of S-5a this build has** (task p20-03), the console's own member - handed
  // over here for the same reason the console is above, and because there is one of it: eleven
  // kilobytes of the base's reader and two run buffers, and a slot lock that makes *one at a
  // time* true of the typed command and the job together. Null in a build with no console, and
  // `twinoak.fw.provision` then answers `failed` in one sentence.
  void theRadiosBaseFrom(core::provision::Provision* provision) { provision_ = provision; }

  // Once a wake, before the loop runs: what this wake knows (the band's say, S-7's state).
  void beginWake(const WakeContext& context);
  // What this wake's jobs did, since beginWake().
  const Did& did() const { return did_; }

  // **Straight after the heartbeat of a wake that owes one, before its claim** (task p25-02;
  // `AgentBackend::run()`) - and, for a trial confirmed later in the wake than that, as soon as it
  // is confirmed (task p26-04; `AgentBackend::trialConfirmed()`): the result owed for a Walter apply whose trial has ended since, or for
  // **a session this board restarted in the middle of** (task p16-04), posted from the journal.
  // True when one went. A job whose entry this settles - by the post, or by the door's verdict on
  // the body - stays named in the claims of this wake.
  bool postOwedResult();
  // Whether a result is owed at all (a Walter apply switched, or a session was opened, and
  // neither has been reported).
  bool resultOwed(JobEntry* out = nullptr) const;
  // ... and whether the trial it belongs to has **ended**, so the next answered heartbeat can
  // carry it (task p14-05). True at the boot of the old image after a rollback and at the boot
  // that confirmed, until the result has gone; false while a trial is still in the air. It is
  // what makes that boot's first wake one this firmware will not hold a wait against: a result
  // the server is waiting for is the one thing a boot after a restart has to say.
  bool owedResultDue() const;
  // The last job of this product that ended, for `state`'s lastUpdate; false when none has. The
  // product is asked for (task p16-04) because the entries of all three share one kind: without
  // it a session, whose entry is the newest, would hide the radio's last update from
  // `twinoak.fw.state`.
  bool lastEnded(JobEntry* out, std::uint8_t product = kProductForRadio) const;

  // ------------------------------------------------------------------ mm::IJobExtension
  int typeCount() const override { return kFirmwareJobTypes; }
  const char* type(int i) const override;
  bool run(const mm::ClaimedJob& job, mm::JobContext& ctx, mm::ResultWriter& out) override;

  // ------------------------------------------------------------------ ResultGate
  bool withhold(long long jobId) override;
  // **What this firmware holds that the library's buffer knows nothing of** (task p18-02,
  // `walter_agent/modem_uplink.h`): the job the result gate is leaving to its lease, and the
  // session or apply the journal holds as owed. Both are leased, in hand, and in no buffer of the
  // library's, so a claim that did not name them would be handed them straight back by a server
  // that hands back every running lease without a result (meshmaster.dk's task p4.47-254) - and
  // this unit would download a file twice, or begin a second flash of a radio it is flashing.
  int holdsOutsideTheBuffer(long long* out, int max) const override;
  // **The server's door gave its verdict on the body** (task p18-06): a 400, a 404 or a 409, which
  // the same bytes would be answered with at every wake from now on. The journal entry of this job
  // is settled - a `kNotTaken` entry with the status - so that nothing is posted again, and the
  // line says it once. A result that is **owed** and one the library posted inside the job come
  // here alike: the entry is the same entry.
  void resultNotTaken(long long jobId, int status) override;

  // ------------------------------------------------------------------ what the console reads
  const FirmwareJobCounters& counters() const { return counters_; }
  // The last apply's journal lines, as the result carried them.
  int journalLines() const { return line_count_; }

 private:
  using Line = JobJournalLine;

  // **Where a step's lines go** (task p16-04): the session hands each step's lines over the
  // moment the step ends, and this posts them - in bodies of at most kLinesPostBytes, cut at a
  // line's end - before the next step begins. It is a **local of the job's own call** and not a
  // member: everything it keeps is wanted only while the session runs and once more for the
  // result, and every byte of this object is .bss the main task's stack has to be found around
  // (rail R22). Nothing of a line is copied into it (S-12): the room is read where it lies and
  // posted from there.
  class SessionLines final : public core::update::SessionSink {
   public:
    SessionLines(FirmwareJobs& jobs, long long job_id) : jobs_(jobs), job_id_(job_id) {}

    void onStepLines(const core::update::StepReport& report) override;

    // What the result reads off it afterwards.
    std::uint32_t handed = 0;      // lines handed to posts, which is what the next `{from}` is
    std::uint32_t unanswered = 0;  // ... of those, the ones in posts nothing answered
    bool full = false;             // the server said its room for this job is used up
    std::uint32_t lines[core::update::kStepsMax] = {};
    std::uint32_t bytes[core::update::kStepsMax] = {};
    core::update::StepEnd end[core::update::kStepsMax] = {};

   private:
    FirmwareJobs& jobs_;
    long long job_id_;
  };

  bool runOffer(const mm::ClaimedJob& job, const char* payload, mm::JobContext& ctx, mm::ResultWriter& out);
  bool runApply(const mm::ClaimedJob& job, const char* payload, mm::JobContext& ctx, mm::ResultWriter& out);
  bool runSelfApply(const mm::ClaimedJob& job, const char* expected_hex, mm::JobContext& ctx,
                    mm::ResultWriter& out);
  bool runState(const mm::ClaimedJob& job, mm::JobContext& ctx, mm::ResultWriter& out);
  bool runPowerCycle(const mm::ClaimedJob& job, const char* payload, mm::JobContext& ctx, mm::ResultWriter& out);
  // The console's own lines by section (task p13-01), into the shared result buffer. The length,
  // or 0 when the payload named no sections at all.
  bool runReport(const mm::ClaimedJob& job, const char* payload, mm::JobContext& ctx, mm::ResultWriter& out);
  // A session of the radio as a scanner (task p16-04): the program out of the payload, task
  // p16-03's machine driven in slices inside this wake, the lines posted step by step, the
  // journal posted as it is written, and the result.
  bool runSession(const mm::ClaimedJob& job, const char* payload, mm::JobContext& ctx, mm::ResultWriter& out);
  // The radio's base by a person's command on meshmaster.dk (task p20-03): the five conditions of
  // the contract's §3 asked of what this unit finds, then - and only then - the console's own
  // sequence with a grant made from the device id the payload carries.
  bool runProvision(const mm::ClaimedJob& job, const char* payload, mm::JobContext& ctx,
                    mm::ResultWriter& out);
  // One ending of that job: the result into data_, the envelope's outcome, the journal line and
  // the counter. Every path out of runProvision goes through it, so there is one place the shape
  // is written and one place the journal is told.
  bool endProvision(const mm::ClaimedJob& job, mm::ResultWriter& out, ProvisionResult& result,
                    const std::uint32_t* device_id_words);
  // One refused session: the word, the `check` line and the result, with nothing touched.
  bool refuseSession(mm::ResultWriter& out, core::update::Refusal refusal, const char* note,
                     std::size_t steps);
  // A session's result owed to a later boot (deliverable 9), posted from the journal: `restored`
  // or `stuck` by what the session mark says now, the session's own entries as the journal, and
  // `notRun` for every step this end cannot vouch for.
  bool postOwedSessionResult(const JobEntry& owed);
  // The post itself, for an entry that is owed: the session's above, or the Walter's own apply
  // from the self-update's story since the switch.
  bool postWhatIsOwed(const JobEntry& owed);
  // The session's journal entries, back to the one that opened it, into lines_: the stages as the
  // journal wrote them, a step's command as its note, the `room` line as the room entry's.
  void readSessionJournal();
  // One post of a scanner's lines: at most kLinesPostBytes, cut at a line's end, sent once more
  // when nothing answers. Answers the **bytes** it took of `lines`, with `*count` the whole lines
  // in them; `*answered` is false when neither try was answered, and `*full` is what the server
  // said about its room. 0 when there was nothing to post.
  std::size_t postSomeLines(long long job_id, const char* lines, std::size_t len,
                            std::uint32_t from, std::uint32_t* count, bool* answered, bool* full);

  // The result shapes, into data_; the length, or 0 when it did not fit.
  std::size_t writeOfferResult(bool stored, const char* image_id, const char* sha256_hex, std::uint64_t bytes,
                               int check, const char* reason, bool resumed);
  // `reason` and `trial` are the rolled-back case's (task p11-03): the sentence a person reads on
  // the job page, and what ended the trial - the reset reason, whether a core dump was attributed
  // to the trial image, its panic line and the task that crashed. Both null everywhere else.
  std::size_t writeApplyResult(ApplyOutcome outcome, const char* from, const char* to, Refusal refusal,
                               const char* reason = nullptr,
                               const core::update::SelfUpdate::LastTrial* trial = nullptr);
  // The `lastTrial` object of an apply's result and of `twinoak.fw.state`: one shape, written once.
  void writeTrial(mm::JsonWriter& w, const core::update::SelfUpdate::LastTrial& trial);
  std::size_t writePowerCycleResult(std::uint32_t off_ms, bool radio_back, bool has_boot_id, std::uint32_t boot_id);
  std::size_t writeStateResult();
  // The journal array of an apply, as both the result and the progress report carry it: the same
  // lines, the same bounds, written once (task p14-04).
  void writeJournal(mm::JsonWriter& w);
  // One line of the apply's journal, bounded to the shape.
  void line(const char* step, const char* note);
  // One line at the **front**, with the epoch given rather than read off the clock: a session
  // read back out of the journal is read newest first, and a result's journal is oldest first
  // (task p16-04). Bounded as `line()` is, and it drops rather than replacing - what a backwards
  // walk would drop is the oldest, which is the end to lose.
  void lineAtFront(const char* step, const char* note, std::uint32_t at_epoch);
  // **The journal as it is written** (task p14-04, the contract in tasks/phase-14/04; and a
  // session's journal through the same call, task p16-04): one
  // `POST /agent/v1/jobs/{id}/progress` per journal line of a radio's apply, carrying the lines
  // written so far and the newest one's step as the note - so that the job's page says *flashing
  // since 15:03* instead of *nothing has come back yet* for a quarter of an hour. Called between
  // two steps of the machine and never inside one; a call that fails is counted and changes
  // nothing about the apply.
  void postApplyProgress(long long job_id);
  void clearLines() { line_count_ = 0; line_chars_ = 0; }
  // A `refused` apply with its one `check` line, written and reported.
  bool refuseApply(mm::ResultWriter& out, Refusal refusal, const char* note, const char* from);

  // The lease and the token (an offer's progress is the download listener's, in the .cpp).
  // `seconds` is kLeaseExtendSeconds everywhere but before a flash, which asks for the ceiling.
  void extendLease(long long job_id, mm::JobContext& ctx, int seconds = kLeaseExtendSeconds);
  // **Nothing may leave this end between a step's command and the step's end** (task p18-03): the
  // one question the three methods that reach the server during a session ask first. True means
  // *do not call* - and it counts, because a true answer here is a loop whose shape has broken.
  bool quietInAStep();
  const char* bearer();
  void wipeBearer();
  // The journal entries this object writes.
  bool journal(const JobEntry& entry);
  std::uint32_t nowEpoch() const;

  // What the supervisor has classified the radio as, for the two questions of
  // core/supervisor/supervisor.h (`linkKnownDown`, `radioKnownDown`). Asked of the supervisor
  // itself, so that an apply's refusals and a self-switch's trial read a classification and not
  // this wake's luck with a `HELLO`; a build with no supervisor has classified nothing, which is
  // `kUnknown` and lifts neither refusal.
  core::supervisor::Health radioHealth() const {
    return parts_.supervisor != nullptr ? parts_.supervisor->health() : core::supervisor::Health::kUnknown;
  }

  // **After a job that took the radio away** (task p18-02): an apply of a radio image, a session
  // and a power cycle all end with the radio starting again, and a wake that may claim again must
  // not take on more work when it did not. `back` is the machine's **own** ending - the apply's
  // outcome, the session's, the HELLO inside the power cycle's boot window - and the supervisor's
  // classification is asked beside it, because the two answer different halves: the supervisor
  // classifies at step 3 of a wake and cannot have seen a radio this job lost, and the machine
  // cannot know of a silence the supervisor had already found. Anything but *the radio came back
  // and the supervisor calls it healthy* ends the wake's claims with *the radio is away*, which
  // is conservative where the supervisor's word is merely stale - a radio that has just had its
  // first install, say - and that is the right way round for a wake with a radio in hand.
  void theRadioAfterAJob(bool back);

  Parts parts_;
  // The console's own `Provision`, handed over by `theRadiosBaseFrom()` (task p20-03). A pointer
  // and not a member: there is one of it in this build and it is eleven kilobytes.
  core::provision::Provision* provision_ = nullptr;
  core::board::RadioPins& pins_;
  core::board::SlotLock& slots_;
  lc::Client& radio_;
  ModemUplink& server_;
  core::settings::Settings& settings_;
  interfaces::Clock& clock_;
  interfaces::WallClock& wall_;

  WakeContext context_;
  Did did_;
  FirmwareJobCounters counters_;

  // The job whose result is not to be posted this wake (ResultGate), 0 for none - and, since task
  // p25-02, the job whose owed result this wake has settled: both are named in its claims.
  long long left_leased_ = 0;
  // When the lease is next extended, on the clock.
  std::uint64_t extend_due_ms_ = 0;
  // **When what the server last granted runs out**, on the clock (task p18-03): every extension
  // sets a lease to *now plus what was asked* (meshmaster.dk's own behaviour, which task p14-04
  // paid for), so this end knows the moment without asking. A step is never begun on a lease that
  // would end inside it, because the loop cannot stop in the middle of one to ask for more.
  std::uint64_t lease_until_ms_ = 0;

  Line lines_[kJournalMaxEntries];
  int line_count_ = 0;
  std::size_t line_chars_ = 0;
  // One array, three uses that cannot overlap (see kResultBufferBytes above): a result's `data`
  // in the first kDataBytes, an owed result's whole envelope in the rest, and - for a report,
  // which is never owed - the whole of it.
  char buffer_[kResultBufferBytes] = {};
  char* data_ = buffer_;
  char* body_ = buffer_ + kDataBytes;  // an owed result's whole envelope
  char secret_[kBearerBytes] = {};
  char base_url_[core::settings::kMaxUrlLen + 128] = {};
};

}  // namespace agent
