// What the board sends the server, as structs that mirror MeshMaster.Contracts field for field.
//
//   AgentHeartbeat(string AgentVersion, string Transport, DateTime At, string? CompanionPublicKey,
//                  string? CompanionFirmware, RadioParameters? Radio, IReadOnlyList<string>? JobTypes,
//                  AgentBudget? Budget, bool CompanionConnected, int QueueDepth,
//                  IReadOnlyDictionary<string, long>? Errors, string? Board, int? NextCheckInS,
//                  int? MaxTransactionsThisWake, AgentObserver? Observer, AgentFlood? Flood,
//                  HeartbeatUpdate? Update, HeartbeatSettings? Settings, HeartbeatConsole? Console)
//   HeartbeatSettings(string Revision, long? Id)
//   HeartbeatConsole(IReadOnlyList<string> Commands, bool? Log)
//   ConsoleResult(DateTime At, string Output, bool Cut)
//   ConsoleLog(DateTime At, long Run, long First, int Lost, string Text)
//   SettingsReport(string Revision, IReadOnlyList<SettingDescription> Keys)
//   SettingDescription(string Key, string Kind, string? Value, bool? Set, string? Fallback,
//                      string? Help, double? Min, double? Max, int? MinLength, int? MaxLength,
//                      IReadOnlyList<string>? Choices)
//   SettingsResult(string Outcome, string? Revision, string? Key, string? Reason)
//   AgentObserver(string? Iata, IReadOnlyList<AgentObserverSlot>? Slots)
//   AgentObserverSlot(int Slot, string? Preset, string? Host, string State, DateTime? Since,
//                     long Published, long Dropped, string? LastError)
//   AgentFlood(string? Scope, bool UnscopedRetry, long AnsweredScoped, long AnsweredUnscoped,
//              long Unanswered)
//   AgentUpdate(string Table, long? Id, string? Step)
//   UpdateResult(string Outcome, string FromVersion, string ToVersion, string? Refusal, int? Check,
//                IReadOnlyList<FirmwareJournalEntry> Journal)
//   FirmwareJournalEntry(DateTime At, string Step, string? Note)
//   RadioParameters(double? FreqMHz, double? BwKHz, int? Sf, int? Cr)
//   Observation(DateTime At, string Kind, string PublicKey, IReadOnlyList<string>? Path, int? Hops,
//               double? Snr, double? Rssi, ObservationFields? Fields)
//   ObservationFields(string? Name, double? Lat, double? Lon, string? Role, long? Flags)
//   ObservationBatch(string ClientId, IReadOnlyList<Observation> Items)
//
// (src/MeshMaster.Contracts/Envelopes.cs in twinoak/meshmaster.dk.) The bytes are what
// ContractsJson.cs makes of those records and nothing else: camelCase, the record's own field
// order, no spaces, no indentation, and a null field left out entirely - which is why every
// optional field here has a way of saying "absent" rather than "empty".
//
// Host-portable, like the reply parser beside it (ConfigReply.h): test/test_envelopes holds the
// heartbeat against tests/fixtures/contracts/AgentHeartbeat.json byte for byte, for the input
// that fixture was written from - and against AgentHeartbeatNoWake.json and
// AgentHeartbeatObserver.json for the two other shapes the same sample has.

#pragma once

#include <cstddef>
#include <cstdint>

#include <agent/ConfigReply.h>

namespace mm {

// RadioParameters: what the board's own SX1262 is programmed with. Doubles, because the record's
// fields are doubles and 869.618 carried through a float is 869.617981.
struct RadioParameters {
  double freqMHz = 0;
  double bwKHz = 0;
  int sf = 0;
  int cr = 0;
};

// One entry of the heartbeat's `errors`, which is an open key space on both ends. No member
// initialisers: the board is built as gnu++11, where a struct that has them is not an aggregate
// and `{"overheard", 41}` would not compile.
struct ErrorCounter {
  const char* name;
  long long value;
};

// How many of them this library keeps itself (AgentLoop.cpp, doHeartbeat): `overheard`,
// `wifiReconnects`, `httpFailures`, `observationsDropped`, `resultsDropped` and `reboots`. A
// consumer's own are added after them and are bounded apart (AgentLoop.h, kExtraCounterCap).
constexpr int kHeartbeatCounters = 6;

// One broker a consumer publishes to as an *observer*, as the heartbeat reports it
// (AgentObserverSlot; meshmaster.dk's D-46 and its task p4.17-140). This library knows nothing
// about what an observer is or does - no broker, no topic, no key - and nothing here is filled
// in by it: a consumer that has one gives the loop a provider (AgentLoop.h,
// `IHeartbeatObserver`) and the provider fills these. The field names and their order are the
// record's, because the bytes are this library's to write.
//
// The server bounds every string (AgentObserverRules: preset 32, host 64, state 32, lastError
// 120 characters, and at most six slots) and **a field over its bound is refused by name while
// the rest of the heartbeat is still taken** - a bad observer object must never take an exit
// node off the air. Nothing is bounded here: a provider that sends more than the server accepts
// loses the object and keeps its exit node.
struct HeartbeatObserverSlot {
  int slot = 0;                        // which slot, as its console numbers them: 1, 2
  const char* preset = nullptr;        // nullptr: the field is left out
  const char* host = nullptr;          // nullptr: the field is left out
  const char* state = "off";           // one word; the server keeps one it has not heard of
  uint32_t since = 0;                  // when the slot entered this state; 0: the field is left out
  long long published = 0;             // always written, as the record's non-nullable long is
  long long dropped = 0;
  const char* lastError = nullptr;     // nullptr: the field is left out
};

// The observer's state as the heartbeat reports it (AgentObserver): the region and one entry per
// slot. `hasSlots` false leaves `slots` out entirely, which is not the same as an empty array.
struct HeartbeatObserver {
  const char* iata = nullptr;  // nullptr: the field is left out
  bool hasSlots = false;
  const HeartbeatObserverSlot* slots = nullptr;
  int slotCount = 0;
};

// The flood scope as the heartbeat reports it (AgentFlood; meshmaster.dk's D-47 and its task
// p4.20-151). Like the observer above, this library knows nothing about what a scope *is*: it
// writes the bytes a consumer fills in. MeshMaster keeps the newest object on the exit node's row,
// shows one line of it and configures nothing - the scope is set where the exit node runs.
//
// `scope` nullptr is **the companion's own**: the exit node says nothing about scope and whatever
// its radio holds decides. The serializer omits a null member, so on the wire that is the absence
// of `scope` inside a `flood` object that is present, which is not the same as no `flood` at all.
struct HeartbeatFlood {
  const char* scope = nullptr;      // a region's name, "*", or nullptr: the member is left out
  bool unscopedRetry = false;       // the second try of a flooded transaction drops the scope
  long long answeredScoped = 0;     // always written, as the record's non-nullable longs are
  long long answeredUnscoped = 0;
  long long unanswered = 0;
};

// What this board can do about an update, as the heartbeat reports it (AgentUpdate; task
// p1.15-61 and meshmaster.dk's task p4.42-244). Like the observer and the flood scope above,
// **this library does not know what an update is** - not a slot, not a release, not a signature,
// not a trial - and it is not going to: a consumer that can be updated from the server gives the
// loop a provider (AgentLoop.h, `IUpdateProvider`) and the loop writes whatever it says.
//
// `table` is the one word that says what the board can do at all, and it is the consumer's
// vocabulary to keep: this firmware's is `one`, `two` and `other` (src/platform/PartitionTable.h).
// `id` and `step` are written **only while an ask is in hand** - `hasAsk` - and then they are the
// ask's own id and the newest step of its journal, which is all the server hears before the
// result.
struct HeartbeatUpdate {
  const char* table = "other";
  bool hasAsk = false;        // false: neither `id` nor `step` is written
  long long id = 0;
  const char* step = nullptr; // nullptr with hasAsk writes an empty string
};

// What this board says about its settings, as the heartbeat reports it (HeartbeatSettings; task
// p1.25-77 and meshmaster.dk's task p4.52-271). Like the observer, the flood scope and the update
// above, **this library does not know what a setting is** - not a key, not a kind, not a value,
// not a bound - and it is not going to: a consumer whose settings can be set from the server
// gives the loop a provider (AgentLoop.h, `ISettingsProvider`) and the loop writes whatever it
// says.
//
// **Writing the member at all is what says the board can be set from the server**, and its
// absence says *this board's settings are its console's*: such an exit node is never asked, and
// is asked for no report either. The server forgets the member - and the report it holds with it
// - the moment a heartbeat comes without it.
//
// `revision` is a short opaque text the consumer changes **whenever what it would report
// changes**, by whatever hand: a `set` on its console, an erase, an ask applied. The server
// compares it as text against the report it holds and never for order, so a counter, a hash or a
// time are all the same to it. At most 32 characters, and a longer one has the whole member
// refused by name while the rest of the heartbeat is still taken; nothing is bounded here.
//
// `id` is written **only while an ask is in hand** - `hasAsk` - and is then that ask's own id,
// which is all the server hears about it before the result.
struct HeartbeatSettings {
  const char* revision = "";
  bool hasAsk = false;  // false: `id` is not written
  long long id = 0;
};

// What this board will answer when the server asks it what its console would print (HeartbeatConsole;
// task p1.31-88 and meshmaster.dk's task p4.63-291). Like the observer, the flood scope, the update
// and the settings above, **this library does not know what a console is** - not a command, not a
// report, not a line of output - and it is not going to: a consumer that can be asked gives the
// loop a provider (AgentLoop.h, `IConsoleProvider`) and the loop writes whatever it says.
//
// **Writing the member at all is what says the board can be asked**, and its absence says *this
// board's console is its cable's*: such an exit node is never asked. The server keeps the newest
// member and forgets it the moment a heartbeat comes without one.
//
// `commands` is the consumer's own list, as its console spells each line and in the order to offer
// them. At most `kMaxConsoleCommands` rows of at most `kMaxConsoleCommandLen` characters, and a
// member over a bound has the whole member refused by name (`console.commands`) while the rest of
// the heartbeat is still taken; nothing is bounded here. The array and its strings are borrowed
// until the heartbeat has been posted, as `HeartbeatIdentity`'s strings are.
// `log` is **a build that can follow its log** (task p1.31-89 and meshmaster.dk's task
// p4.63-293): `true` says a person on the exit node's page may follow this board's log, and
// `false` - the default - writes no member at all, which is what every board wrote before and
// what a board whose log is its cable's says. It is written inside this object because that is
// where the contract has it: a board that writes no `console` at all says nothing about its log
// either.
struct HeartbeatConsole {
  const char* const* commands = nullptr;  // nullptr or a count of 0 writes an empty array
  int commandCount = 0;
  bool log = false;  // false: the member is left out
};

struct Heartbeat {
  const char* agentVersion = "";
  const char* transport = "onboard";
  uint32_t at = 0;  // UNIX seconds; written as "YYYY-MM-DDTHH:MM:SSZ"

  const char* companionPublicKey = nullptr;  // nullptr: the field is left out
  const char* companionFirmware = nullptr;   // nullptr: the field is left out

  bool hasRadio = false;
  RadioParameters radio;

  // `jobTypes: []` until task 03 has a handler: an empty array is not the same as no field.
  bool hasJobTypes = true;
  const char* const* jobTypes = nullptr;
  int jobTypeCount = 0;

  bool hasBudget = true;
  AgentBudget budget;

  bool companionConnected = false;
  int queueDepth = 0;

  const ErrorCounter* errors = nullptr;  // nullptr or errorCount 0: the field is left out
  int errorCount = 0;

  const char* board = nullptr;  // nullptr: the field is left out

  // The agent's own promise, for an agent that paces itself (EXIT-NODES §6, *An agent that paces
  // itself*; meshmaster.dk's task p4.14-120). Both are optional and are written only when set:
  // **an agent that sends neither is an agent as before, byte for byte**, which is what the
  // Heltec is and what test/test_envelopes holds.
  //
  //   nextCheckInS             how long until this agent will be back. The server accepts it
  //                            between AgentLimits.MinCheckInS (60) and MaxCheckInS (86 400),
  //                            clamping rather than refusing, and the reply's `pollIntervalS`
  //                            is then what was accepted
  //   maxTransactionsThisWake  what this wake has the airtime and the energy for. The server
  //                            hands out jobs until the next one's price would take the wake
  //                            past it, and always at least one (task p4.14-121)
  bool hasNextCheckInS = false;
  int nextCheckInS = 0;
  bool hasMaxTransactionsThisWake = false;
  int maxTransactionsThisWake = 0;

  // The observer, last, as the record has it (meshmaster.dk's D-46): nullptr for every consumer
  // that is not one - which is every consumer until its owner turns one on - and then the
  // heartbeat is byte for byte what it was. The object and every string in it must outlive the
  // call that posts the heartbeat; nothing here is copied.
  const HeartbeatObserver* observer = nullptr;

  // The flood scope, after the observer as the record has it (D-47): nullptr for an exit node
  // that says nothing about scope, which is every one built before the field existed, and then
  // the heartbeat is byte for byte what it was. The object and its `scope` string must outlive
  // the call that posts the heartbeat; nothing here is copied.
  const HeartbeatFlood* flood = nullptr;

  // The update, after the flood as the record has it (task p1.15-61): nullptr for a consumer that
  // cannot be updated from the server - which is every one that gives the loop no provider, and
  // this firmware when it was built with no release key - and then the heartbeat is byte for byte
  // what it was. The object and its two strings must outlive the call that posts the heartbeat;
  // nothing here is copied.
  const HeartbeatUpdate* update = nullptr;

  // The settings, **last**, as the record has it (task p1.25-77): nullptr for a consumer whose
  // settings cannot be set from the server - which is every one that gives the loop no
  // `ISettingsProvider` - and then the heartbeat is byte for byte what it was. The object and its
  // `revision` must outlive the call that posts the heartbeat; nothing here is copied.
  const HeartbeatSettings* settings = nullptr;

  // The console, **last**, after the settings as the record has it (task p1.31-88): nullptr for a
  // consumer whose console is its cable's - which is every one that gives the loop no
  // `IConsoleProvider` - and then the heartbeat is byte for byte what it was. The object, the
  // array and every string in it must outlive the call that posts the heartbeat; nothing here is
  // copied.
  const HeartbeatConsole* console = nullptr;

  // **This exit node can run a job on the repeater's access list** (task p1.33-97;
  // meshmaster.dk's task p4.64-296): written as `true` and **left out** when false, never as
  // `false`, and **last of all** as `AgentHeartbeat` has it - after the console. It says what
  // this build can do, and the server writes `login: none` in a claim to an exit node that says
  // it and to no other, so an exit node built before this member reads every claim exactly as it
  // did (EXIT-NODES §6, §7).
  bool accessList = false;
};

struct ObservationFields {
  const char* name = nullptr;  // nullptr: the field is left out
  bool hasPosition = false;
  int32_t latE6 = 0;  // degrees x 1e6, as an advert carries them
  int32_t lonE6 = 0;
  const char* role = nullptr;  // "companion" | "repeater" | "roomserver" | "sensor" | "unknown"
  bool hasFlags = false;
  long long flags = 0;
};

// One heard node. `path` is the hop hashes the advert arrived by, lowercase hex, in order;
// an empty path with hops 0 is a direct neighbour.
struct ObservationItem {
  uint32_t at = 0;
  const char* kind = "advert";
  const char* publicKey = "";

  bool hasPath = false;
  const char* const* path = nullptr;
  int pathCount = 0;

  bool hasHops = false;
  int hops = 0;

  bool hasSnr = false;
  double snr = 0;
  bool hasRssi = false;
  double rssi = 0;

  bool hasFields = false;
  ObservationFields fields;
};

// Where a result's journal entries come from (task p1.15-61). An interface and not an array,
// because the bound is forty entries of a step and a note and a consumer that keeps them as one
// text - which is what a board with 320 kB of RAM does - would otherwise have to build four
// kilobytes of structs to post three of them.
//
// **The two strings are borrowed**: `writeUpdateResult` writes each entry before it asks for the
// next, so an implementation may hand back pointers into one buffer of its own and overwrite them
// at the next call.
class UpdateJournal {
 public:
  virtual ~UpdateJournal() {}
  virtual int count() const = 0;
  // Entry `i`, 0 being the **oldest**: the moment (UNIX seconds), the step, and the note -
  // nullptr or empty leaves `note` out of the object. False past the end.
  virtual bool at(int i, uint32_t& when, const char*& step, const char*& note) const = 0;
};

// The one result of an update the server asked for (UpdateResult; task p1.15-61). What the words
// mean is meshmaster.dk's - `committed`, `rolledBack`, `refused`, `stuck`, and a refusal's
// `inProgress`, `table`, `current`, `fetch` or `check` - and this library writes them as they are
// given: the vocabulary lives at the two ends of the protocol and a copy of it here would be a
// third that could drift.
struct UpdateResult {
  const char* outcome = "";
  const char* fromVersion = "";
  const char* toVersion = "";
  const char* refusal = nullptr;  // nullptr: the member is left out
  bool hasCheck = false;          // false: the member is left out
  int check = 0;
  const UpdateJournal* journal = nullptr;  // nullptr: an empty array, which is not an absent one
};

// One key of a settings report, as the consumer describes it (SettingDescription; task p1.25-77).
// Enough for the server to draw a form from and no more: **the board is what validates**, and the
// bounds here are what a page may refuse before the board has to.
//
// The field names and their order are the record's, because the bytes are this library's to
// write; every optional one has a way of saying *absent*, because a null member is left out
// entirely. **No real key carries all of them** - the contract's kinds table says which carries
// which - and this library checks none of that: the words of a kind are the two ends' vocabulary
// (`text`, `secret`, `integer`, `decimal`, `onOff`, `choice`) and a copy of the list here would
// be a third that could drift, as an update's outcome words would be.
//
// Every string is borrowed and nothing is copied: `writeSettingsReport` writes each key before it
// asks for the next (SettingsKeys below), so an implementation may hand back pointers into one
// buffer of its own and overwrite them at the next call.
struct SettingDescription {
  const char* key = "";             // the console's own name for it; 64 characters at the server
  const char* kind = "";            // one of the six; the server refuses one it does not know
  const char* value = nullptr;      // nullptr: the member is left out - unset, or a secret
  bool hasSet = false;              // a `secret` alone: whether a value is stored
  bool set = false;
  const char* fallback = nullptr;   // nullptr: the member is left out
  const char* help = nullptr;       // nullptr: the member is left out
  bool hasMin = false;              // a number's two bounds; the record's are doubles
  double min = 0;
  bool hasMax = false;
  double max = 0;
  bool hasMinLength = false;        // text's and a secret's two
  int minLength = 0;
  bool hasMaxLength = false;
  int maxLength = 0;
  // A `choice`'s words, in the consumer's own order; nullptr or a count of 0 leaves the member
  // out. The array and its strings are borrowed for the one `at()` call that handed them over.
  const char* const* choices = nullptr;
  int choiceCount = 0;
};

// Where the keys of a report come from (task p1.25-77). An interface and not an array, for
// `UpdateJournal`'s own reason: 48 keys of a name, a kind, a value, a fallback, a help line and
// twelve choices at the contract's bounds are tens of kilobytes of structs, and a consumer that
// keeps its table as rows of its own - which is what a board with 320 kB of RAM does - should not
// have to build them.
//
// **Every string an entry hands back is borrowed**: the writer writes each key before it asks for
// the next, so one `SettingDescription` of your own, refilled, is enough.
class SettingsKeys {
 public:
  virtual ~SettingsKeys() {}
  virtual int count() const = 0;
  // Key `i`, 0 being the first the server is to show. False past the end.
  virtual bool at(int i, SettingDescription& out) const = 0;
};

// The consumer's own table of keys: the body of POST /agent/v1/settings/report (SettingsReport;
// task p1.25-77). The server keeps **no table of keys of its own**, so a new firmware's new key
// is on the page the day the board runs it - and a key that is not reported cannot be asked for,
// which is the one rule that refuses WiFi, the server's address and the token.
struct SettingsReport {
  const char* revision = "";             // the revision this report is *of*
  const SettingsKeys* keys = nullptr;    // nullptr: an empty array, which is not an absent one
};

// **The whole report as JSON**, which is the one number a consumer's buffer is sized from
// (meshmaster.dk's `ExitNodeSettingsLimits.ReportJson`): a report longer than this is refused by
// name, nothing of it is stored, and the one the server already holds stands. It is comfortably
// over what a board's table of keys comes to and far under what the per-field bounds would allow
// if every key used every one of them, so a provider that enumerates more than this is a provider
// whose report no server will take - and `writeSettingsReport` is what says so, by writing
// nothing rather than half a body.
constexpr size_t kMaxSettingsReportLen = 16384;

// What the consumer did with an ask: the body of POST /agent/v1/settings/{id}/result
// (SettingsResult; task p1.25-77). The two words are meshmaster.dk's - `applied` and `refused` -
// and this library writes them as they are given, as it writes an update's outcome.
//
// A real `applied` carries the revision the board is at now and neither the key nor the reason; a
// real `refused` carries those two and no revision, because **nothing was stored** and the
// revision did not move. The reason is the consumer's own short words for a person to read at the
// key on the page, bounded by the server to 160 characters and bounded here by nothing.
struct SettingsResult {
  const char* outcome = "";
  const char* revision = nullptr;  // nullptr: the member is left out
  const char* key = nullptr;       // nullptr: the member is left out
  const char* reason = nullptr;    // nullptr: the member is left out
};

// What a board's console printed for the one line the server asked for: the body of
// POST /agent/v1/console/{id}/result (ConsoleResult; task p1.31-88 and meshmaster.dk's task
// p4.63-291). Every member is written, as the record's three non-nullable members are.
//
// `output` is **what the port would have printed for that line, byte for byte** - no editing, no
// redaction of its own, and nothing about who asked - and `outputLen` bounds it, because console
// output is lines and not a C string a caller should have to terminate. It goes through the one
// escaping rule this firmware has (agent/JsonWriter.h), as a repeater's name does, so a control
// character in a report cannot break the body.
//
// `cut` is `true` when the board had more than it sent: the output is then the first of it,
// except for `dump`, where it is the newest whole lines. **Which of the two it is, and how much a
// board sends at all, is the consumer's** - the contract's ceiling is `kMaxConsoleOutputLen` and a
// board may send less.
struct ConsoleResult {
  uint32_t at = 0;              // UNIX seconds; written as "YYYY-MM-DDTHH:MM:SSZ"
  const char* output = nullptr; // nullptr with a length of 0 writes an empty string
  size_t outputLen = 0;
  bool cut = false;
};

// One post of a followed log: the body of POST /agent/v1/console/log (ConsoleLog; task
// p1.31-89 and meshmaster.dk's task p4.63-293). Every member is written, as the record's five
// non-nullable members are, and this one carries no id: the route is the exit node's own and
// the token says which board it is.
//
// `text` is **whole lines, oldest first, as the port printed them** - the same bytes `dump`
// prints and no others - bounded by `textLen` because a log is lines and not a C string. It
// goes through the one escaping rule this firmware has (agent/JsonWriter.h), so a control
// character in a line cannot break the body. The contract's ceiling is `kMaxConsoleLogTextLen`
// and **a board may send less**: what this firmware sends is `mm::console::kLogTextCap`
// (src/console/Followed.h).
//
// `run` is the number the board picked when it started, the same until it restarts, so that a
// page can tell a restart from a gap. `first` is the number of the first line of `text`,
// counted from 1 since the board started, and `lost` is how many lines the ring overwrote
// before they could be sent - since the last post this run that was taken, or since following
// began.
struct ConsoleLog {
  uint32_t at = 0;            // UNIX seconds; written as "YYYY-MM-DDTHH:MM:SSZ"
  uint32_t run = 0;           // unsigned, 32 bits, written as a whole number
  uint32_t first = 0;         // the first line of `text`, from 1
  uint32_t lost = 0;          // lines overwritten before they could be sent
  const char* text = nullptr; // nullptr with a length of 0 writes an empty string
  size_t textLen = 0;
};

// Write the JSON body of POST /agent/v1/heartbeat into `out` (cap bytes, NUL-terminated).
// Returns the length written, or 0 when it did not fit.
size_t writeHeartbeat(const Heartbeat& hb, char* out, size_t cap);

// Write the JSON body of POST /agent/v1/observations. `clientId` is the client-generated batch
// id the server de-duplicates on, so a batch that is retried must carry the one it was built
// with. Returns the length written, or 0 when it did not fit.
size_t writeObservationBatch(const char* clientId, const ObservationItem* items, int count, char* out, size_t cap);

// Write the JSON body of POST /agent/v1/updates/{id}/result into `out` (cap bytes,
// NUL-terminated). Returns the length written, or 0 when it did not fit - a caller with a journal
// too long for its buffer drops the oldest entries and asks again, which is what this firmware
// does (src/update/Ask.h).
size_t writeUpdateResult(const UpdateResult& result, char* out, size_t cap);

// Write the JSON body of POST /agent/v1/settings/report into `out` (cap bytes, NUL-terminated),
// from what the report's `keys` enumerate. Returns the length written, or 0 when it did not fit -
// a body the server would refuse by length is one this writer will not half-write either, so a
// caller sizes `cap` from `kMaxSettingsReportLen` and a provider that overruns it hears so.
size_t writeSettingsReport(const SettingsReport& report, char* out, size_t cap);

// Write the JSON body of POST /agent/v1/settings/{id}/result into `out` (cap bytes,
// NUL-terminated). Returns the length written, or 0 when it did not fit.
size_t writeSettingsResult(const SettingsResult& result, char* out, size_t cap);

// Write the JSON body of POST /agent/v1/console/{id}/result into `out` (cap bytes,
// NUL-terminated). Returns the length written, or 0 when it did not fit - a caller whose output
// is too long for its buffer sends less of it and says `cut`, which is what this firmware does
// (src/console/Asked.h).
size_t writeConsoleResult(const ConsoleResult& result, char* out, size_t cap);

// Write the JSON body of POST /agent/v1/console/log into `out` (cap bytes, NUL-terminated).
// Returns the length written, or 0 when it did not fit - a caller whose lines do not fit its
// buffer sends fewer of them, which is what this firmware does (src/console/Followed.h).
size_t writeConsoleLog(const ConsoleLog& log, char* out, size_t cap);

// The length of the longest prefix of `text` that is well-formed UTF-8 with no control
// characters, at most `max` bytes. A name in an advert is whatever a stranger put there, and a
// JSON string has to be UTF-8: this is what bounds one before it is copied.
size_t validUtf8PrefixLength(const char* text, size_t max);

}  // namespace mm
