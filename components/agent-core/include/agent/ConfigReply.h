// The server's answers, as structs that mirror MeshMaster.Contracts field for field.
//
//   HeartbeatReply(DateTime ServerTime, AgentBudget Budget, int PollIntervalS, bool JobsWaiting,
//                  UpdateAsk? Update, SettingsReply? Settings, ConsoleReply? Console)
//   ConsoleReply(ConsoleAsk? Ask, bool? Follow)
//   ConsoleAsk(long Id, string Command)
//   UpdateAsk(long Id, long ReleaseId, string Product, string Version, string Base,
//             string ExpectedSha256, long Size)
//   SettingsReply(bool Report, SettingsAsk? Ask)
//   SettingsAsk(long Id, IReadOnlyList<SettingValue> Set)
//   SettingValue(string Key, string? Value)
//   AgentConfig(long AgentId, string Label, string Transport, AgentBudget Budget, int PollIntervalS,
//               DateTime ServerTime)
//   AgentBudget(int MaxTransactionsPerMinute, int MinGapSeconds)
//   ObservationsReply(int Accepted, bool Duplicate)
//
// (src/MeshMaster.Contracts/Envelopes.cs in twinoak/meshmaster.dk.) The JSON is camelCase, nulls
// are left out and unknown members are skipped on both ends, so a field this firmware does not
// know is not an error and a field it needs but does not get is. Parsed with ArduinoJson;
// host-portable, and test/test_config_reply feeds it the .NET fixture
// (tests/fixtures/contracts/HeartbeatReply.json) so the two ends are held to the same bytes.

#pragma once

#include <cstddef>
#include <cstdint>

namespace mm {

struct AgentBudget {
  int maxTransactionsPerMinute = 0;
  int minGapSeconds = 0;
};

// AgentBudget.Default of Envelopes.cs: the conservative two transactions a minute, twenty
// seconds apart, which is what is in force until the server has answered.
constexpr int kDefaultMaxTransactionsPerMinute = 2;
constexpr int kDefaultMinGapSeconds = 20;

// The ask in a heartbeat's reply: a person on meshmaster.dk pressed *Update* for this exit node
// (UpdateAsk; task p1.15-61 and meshmaster.dk's task p4.42-244). It is not a job - a job belongs
// to a repeater and this is about the exit node itself - so it arrives in the reply to every
// heartbeat from the moment it was asked for until the result is recorded, or it is withdrawn or
// runs out, and the same `id` twice is the same ask.
//
// `base` is the release's route prefix on the configured server, on the agent's own token: the
// manifest is `{base}/manifest.json`, its signature `{base}/manifest.json.sig` and a file
// `{base}/files/{nameOrSha256}`. `expectedSha256` and `size` are the file the server expects the
// board to choose - information, as in an offer: the manifest names the files and the manifest is
// what is checked.
//
// **This library does nothing with any of it** but hand it to the consumer's provider
// (AgentLoop.h, `IUpdateProvider`): what a slot, a release or a signature is lives on the other
// side of that seam.
struct UpdateAsk {
  long long id = 0;
  long long releaseId = 0;
  char product[64] = {0};
  char version[33] = {0};
  char base[65] = {0};
  char expectedSha256[2 * 32 + 1] = {0};
  uint32_t size = 0;
};

// The bounds of an exit node's settings, as meshmaster.dk's `ExitNodeSettingsLimits` has them
// (task p1.25-77; its docs/dev/exit-node-settings.md). They are the server's numbers, and they
// are here because a reader and a writer on this side need a buffer sized from them - not
// because this library knows what a setting is.
constexpr int kMaxSettingsKeys = 48;             // keys in a report, and therefore in an ask
constexpr size_t kMaxSettingKeyLen = 64;         // the console's own name for one
constexpr size_t kMaxSettingValueLen = 192;      // a value as the console prints and takes it

// And the bounds of what a board answers for the server, as meshmaster.dk's task p4.63-291 has
// them (task p1.31-88; its `docs/dev/exit-node-console.md`). The server's numbers again, and here
// for the same reason: a reader and a writer on this side need a buffer sized from them, not
// because this library knows what a console is.
constexpr int kMaxConsoleCommands = 24;         // rows of a board's own list
constexpr size_t kMaxConsoleCommandLen = 32;    // one of them, as its console spells it
constexpr size_t kMaxConsoleOutputLen = 8192;   // the most output one result may carry
constexpr size_t kMaxConsoleLogTextLen = 8192;  // and the most log text one post may carry

// **Where the keys of an ask are put**, which is the caller's RAM and never this library's
// (task p1.25-77). The library allocates nothing, as it allocates nothing for a kept image: a
// consumer whose settings can be set from the server gives the loop one of these with its
// provider (`AgentLoop::setSettingsProvider`), and nothing else pays for it.
//
// The keys are **offsets into one text block** and not an array of char buffers, because 48 keys
// of a 64-character name and a 192-character value are twelve kilobytes of struct and this is
// carried in a heartbeat's reply on a board with 320 kB of RAM. `kTextCap` holds any ask that can
// arrive in a two-kilobyte reply body - the bound this firmware's uplink reads a reply into - and
// an ask whose names and values do not fit it is handed over with `SettingsAsk::truncated` set
// rather than silently shortened: **all of it or none** is the contract's own rule, so such an
// ask is one to refuse whole and not one to apply in part.
//
// It is trivially copyable on purpose - offsets and not pointers - so a `HeartbeatReply` may be
// copied without the keys dangling, and `wipe()` is what takes a secret's value out of it the
// moment the provider has been handed the ask.
struct SettingsAskKeys {
  static constexpr int kMaxKeys = kMaxSettingsKeys;
  static constexpr size_t kTextCap = 2048;
  static constexpr uint16_t kNoValue = 0xFFFFu;  // the key carries no value: *unset it*

  int count = 0;
  uint16_t keyAt[kMaxKeys] = {0};
  uint16_t valueAt[kMaxKeys] = {0};
  uint16_t textLen = 0;
  char text[kTextCap] = {0};

  // Key `i` of the ask, in the order it came, and the value wanted - **nullptr is *unset it***,
  // which is how a null member reaches this end. nullptr for an `i` past the end.
  const char* key(int i) const { return i >= 0 && i < count ? &text[keyAt[i]] : nullptr; }
  const char* value(int i) const {
    if (i < 0 || i >= count || valueAt[i] == kNoValue) return nullptr;
    return &text[valueAt[i]];
  }

  // Nothing held, and the text overwritten with zeroes: a value of an ask is a secret's as far as
  // this library knows, and the loop calls this the moment the provider has been handed the ask.
  void wipe();
};

// The ask in a heartbeat's reply: a person on meshmaster.dk pressed *Apply* on an exit node's
// *Settings* tab (SettingsAsk; task p1.25-77 and meshmaster.dk's task p4.52-271). It is not a
// job - a job belongs to a repeater and this is about the exit node itself - so it arrives in the
// reply to every heartbeat from the moment it was asked for until the result is recorded, or it
// is withdrawn or runs out, and the same `id` twice is the same ask.
//
// **This library does nothing with any of it** but hand it to the consumer's provider
// (AgentLoop.h, `ISettingsProvider`): what a key is, which keys there are and whether a value is
// good lives on the other side of that seam. The keys are read through the store the caller gave
// the loop, and they are **wiped the moment the provider has had them**, so nothing of them
// outlives the call.
struct SettingsAsk {
  long long id = 0;
  const SettingsAskKeys* keys = nullptr;  // the caller's store; never null while `hasAsk`
  int count = 0;                          // the keys the store holds, which is `keys->count`
  // More keys, or more text, than the store carries. **Refuse such an ask whole**: the keys that
  // are there are not the ask, and *all of it or none* is the contract's rule.
  bool truncated = false;
};

// The `settings` member of a heartbeat's reply (SettingsReply): *post me a report*, an ask, or
// both. Absent from every reply that wants neither - which is every reply to a board whose report
// is the revision it reports and of which nobody has asked anything, and **every** reply to a
// board that writes no `settings` of its own.
struct SettingsReply {
  // True while the server holds no report of the revision this board's heartbeat named: post one
  // (`POST /agent/v1/settings/report`). It says nothing about when, and it is asked again at
  // every heartbeat until a report of that revision has arrived.
  bool report = false;
  bool hasAsk = false;
  SettingsAsk ask;
};

// The ask in a heartbeat's reply: a person on meshmaster.dk asked this exit node what its console
// would print for one line (ConsoleAsk; task p1.31-88 and meshmaster.dk's task p4.63-291). It is
// not a job - a job belongs to a repeater and this is about the exit node itself - so it arrives
// in the reply to every heartbeat from the moment a person asked until the ask ends, and **the
// same `id` twice is the same ask**, which a board runs once.
//
// `command` is one of the board's own `commands` (Envelopes.h, `HeartbeatConsole`), whole: the
// server sends no text a person typed, and this end matches it against its own list and nothing
// cleverer. A command longer than `kMaxConsoleCommandLen`, an empty one, and one carrying a
// control character are **not of this shape**: the member is dropped and the rest of the reply is
// still taken, exactly as a bad `update` or `settings` object is.
//
// **This library does nothing with any of it** but hand it to the consumer's provider
// (AgentLoop.h, `IConsoleProvider`): what a command is, which commands there are and what one
// prints lives on the other side of that seam.
struct ConsoleAsk {
  long long id = 0;
  char command[kMaxConsoleCommandLen + 1] = {0};
};

// The `console` member of a heartbeat's reply (ConsoleReply): an ask, whether the log is being
// followed, or both. Absent from every reply that carries neither - which is nearly all of them
// - and from **every** reply to a board that writes no `console` of its own.
//
// `follow` is `true` **in every reply while a person is following this exit node's log** (task
// p1.31-89 and meshmaster.dk's task p4.63-293), with or without an `ask` beside it, and absent
// otherwise. It is a state and not an event: a reply without it ends the follow, the board posts
// nothing more and forgets where it had got to. The server ends one by itself half an hour after
// a person started it, so a board that hears nothing hears it that way too.
struct ConsoleReply {
  bool hasAsk = false;
  ConsoleAsk ask;
  bool follow = false;
};

struct HeartbeatReply {
  char serverTime[40] = {0};   // as sent
  uint32_t serverTimeUnix = 0; // as parsed (Iso8601.h)
  AgentBudget budget;
  int pollIntervalS = 0;
  bool jobsWaiting = false;

  // The ask, last, and optional: absent for every reply a server sends an exit node nobody has
  // pressed *Update* for, which is nearly all of them.
  //
  // **An `update` object that is not of the shape above is dropped and the rest of the reply is
  // still taken** - `hasUpdate` false and `updateRefused` true, which the loop logs. A reply the
  // parser refused whole would be a heartbeat that failed, a backoff, and in the end an exit node
  // the server reads as offline because of a member it is free not to send at all; the ask comes
  // again in the next reply, so the cost of dropping one is thirty seconds.
  bool hasUpdate = false;
  bool updateRefused = false;
  UpdateAsk update;

  // The settings, after the update as the record has it (task p1.25-77): absent from every reply
  // to a board that writes no `settings` member of its own, which is every consumer that gives
  // the loop no `ISettingsProvider`.
  //
  // **A `settings` object that is not of the shape above is dropped and the rest of the reply is
  // still taken** - `hasSettings` false and `settingsRefused` true, which the loop logs - for the
  // update's own reason: refusing the reply whole would turn a member the server is free not to
  // send into a failed heartbeat, a backoff, and in the end an exit node the page reads as
  // offline. The member comes again in the next reply, so the cost of dropping one is one
  // interval. An ask that arrives with **no store to put its keys in** is dropped the same way: a
  // caller that gave the loop no store takes no ask.
  bool hasSettings = false;
  bool settingsRefused = false;
  SettingsReply settings;

  // The console, after the settings as the record has it (task p1.31-88): absent from every reply
  // to a board that writes no `console` member of its own, which is every consumer that gives the
  // loop no `IConsoleProvider`, and from every reply to one nobody has asked anything of and
  // nobody is following the log of (task p1.31-89).
  //
  // **A `console` object that is not of the shape above is dropped and the rest of the reply is
  // still taken** - `hasConsole` false and `consoleRefused` true, which the loop logs - for the
  // update's and the settings' own reason: refusing the reply whole would turn a member the server
  // is free not to send into a failed heartbeat, a backoff, and in the end an exit node the page
  // reads as offline. The ask comes again in the next reply, so the cost of dropping one is one
  // interval.
  bool hasConsole = false;
  bool consoleRefused = false;
  ConsoleReply console;
  // **Where the ask's keys go**, and the one field of this struct the *caller* fills: the loop
  // points it at the store its consumer gave it before the call, and the parser copies the keys
  // into it. nullptr - the default - is *this caller takes no ask*.
  SettingsAskKeys* settingsStore = nullptr;
};

struct AgentConfig {
  long long agentId = 0;
  char label[64] = {0};        // the server bounds it; a longer one is cut here, not refused
  char transport[16] = {0};    // serial | tcp | native | onboard - a hint, the board is onboard
  AgentBudget budget;
  int pollIntervalS = 0;
  char serverTime[40] = {0};
  uint32_t serverTimeUnix = 0;
};

// What POST /agent/v1/observations answers: how many of the batch were taken, and whether the
// server had this clientId already (then `accepted` is 0 and nothing was stored twice).
struct ObservationsReply {
  int accepted = 0;
  bool duplicate = false;
};

// `json` need not be NUL-terminated; `len` bounds it. On refusal, `err` says which field.
bool parseHeartbeatReply(const char* json, size_t len, HeartbeatReply& out, char* err, size_t errCap);
bool parseAgentConfig(const char* json, size_t len, AgentConfig& out, char* err, size_t errCap);
bool parseObservationsReply(const char* json, size_t len, ObservationsReply& out, char* err, size_t errCap);

}  // namespace mm
