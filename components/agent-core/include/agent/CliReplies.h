// How the firmware's CLI replies are read, on both ends (task p4-54; MeshMaster.Contracts'
// CliReplies in twinoak/meshmaster.dk).
//
// CommonCLI at a2921870 (src/helpers/CommonCLI.cpp; since 1.18 the radio keys answer from
// src/helpers/CommonRadioPrefs.cpp, with the same words) has no status code. A `set` it took starts
// with `OK` - `OK` for most keys (line 511, advert.interval), `OK - repeat is now OFF`/`ON`
// (541), `OK - 50.0%` for dutycycle (CommonRadioPrefs.cpp:97); a `get` it answered starts with `> `; a value it
// refused starts with `Error` or `ERROR` (`Error, max 64` at 557/566/575, `ERROR: dutycycle must
// be 1-100` at CommonRadioPrefs.cpp:91, `Error: interval range is 60-240 minutes` at 506); a clock it would not move
// back is `ERR: clock cannot go backwards` (218) or `(ERR: clock cannot go backwards)` (237); a
// key handleSetCmd does not know is `unknown config: …` (696), one handleGetCmd does not know is
// `??: …` (833), a command handleCommand does not know is `Unknown command` (482), and the
// repeater's own `Err - bad params` a malformed setperm (simple_repeater/MyMesh.cpp). Everything
// else - `clock`'s time, `ver`, a neighbour list - is an answer and not an error.
//
// One reading, shared with the server, so the job's outcome here and the settlement there cannot
// disagree. Host-portable: string functions and nothing else.

#pragma once

#include <cstddef>
#include <cstdint>

namespace mm {

// The firmware took the command: the reply, with leading whitespace skipped, starts with `expect`
// - `OK` for a `set`, `OK - loaded` for the line that ends a region load, and the two sentences
// `region home` and `region default` answer with, neither of which starts with `OK` (task p4-57).
// Ordinal, case-sensitive: every refusal CommonCLI spells starts otherwise.
bool cliReplyIsConfirmed(const char* reply, const char* expect = "OK");

// A refusal in one of the spellings above, case-folded; nullptr is not a reply and not an error
// either.
bool cliReplyIsHardError(const char* reply);

// ------------------------------------------------------------------ the prefix a line carries
//
// **A console reply carries no tag, so the line carries a tag of its own** (task p1.10-49).
// `MyMesh::handleCommand` reflects an optional prefix: a line whose third character is `|` and
// which is longer than four characters has its first three characters copied to the head of the
// reply, and the rest is run (examples/simple_repeater/MyMesh.cpp:1371-1375 at a2921870, the
// same four lines in `simple_room_server`, `simple_sensor` and the companion). `a7|get name` is
// answered `a7|> Grenaa Chimney #1`. It is upstream's own feature, there for the companion
// radio's CLI, and in the repeater since commit 1209d54d of 27 February 2025 - released in
// `repeater-v1.0.0a`.
//
// Without it the first console text from the peer while one is awaited is the answer, whatever
// it answers: the reply to `get name` can arrive while `get radio` is awaited and be stored as
// the radio, and a configuration read is thirty such lines in a row. Nothing would show it
// either - a `get` answers a value and not the key it belongs to.

// The prefix's own length on the wire: two characters and the `|`.
constexpr size_t kCliPrefixLen = 3;

// **The FIRMWARE_VER_LEVEL from which a login reply says the prefix is reflected.** The level is
// in the login reply since commit c2159634 of 25 September 2025 (`repeater-v1.9.0`), seven
// months *after* the prefix, so a repeater that names any level at all reflects it. A repeater
// that names none is either older than the prefix (`rep-v6` and before, which has no access
// list either and is no exit-node target) or between the two releases - and the two cannot be
// told apart, so such a line goes unprefixed, as every line did before this task. Nothing
// looser than the level is used: the `ver` text is a console reply, which is the very thing
// being matched.
//
// **A job that makes no login is told the level by its claim** (task p1.36-103): a `login: none`
// claim may carry `firmwareLevel`, which is this level as the repeater's last answered login told
// the server, and such a job weighs it here exactly as a job weighs its own login's answer. A job
// that logs in takes its own answer and nothing else.
constexpr uint8_t kCliPrefixVerLevel = 1;

// The prefix of sequence number `n`, as `"xy|"`: two lowercase hex characters of the byte, which
// are never `|` themselves. `out` takes kCliPrefixLen + 1 bytes.
void cliPrefixFor(uint8_t n, char* out, size_t cap);

// **Whether a prefix may be put on this line at all**, which is three readings of the pinned
// firmware and not a preference:
//
//   - `strlen(command) > 4` is `handleCommand`'s own condition, so a line of fewer than two
//     characters prefixed would keep its prefix and be run as `a7|<line>`. The region loader's
//     terminator is one space, and that is how it stays bare;
//   - the reply is written into the same 160-byte window the prefix is reflected into
//     (`onPeerDataRecv`: `uint8_t temp[166]`, the reply at `&temp[5]`), so three characters of
//     the prefix are three the reply has not got. Every handler at the pin writes well inside
//     that except `region` and `region def …`, which are `RegionMap::exportTo(reply, 160)` - a
//     full map plus a prefix would run off the end of that buffer, which is the repeater's
//     stack. Those two go bare;
//   - a line whose reply nobody awaits is never prefixed, because the prefix alone is a
//     non-empty reply (`if (text_len > 0)`) and would turn a silent line into a packet. That is
//     the caller's to know, not this function's: the region loader's lines go out through
//     `IMesh::sendCli` directly and never reach here.
bool cliLineTakesPrefix(const char* command);

// ------------------------------------------------- a silence that is the answer (task p1.33-96)
//
// **Whether this line's silence is no silence to read**: three lines of this firmware are
// answered with **nothing by design**, so nothing of the silence after one of them is evidence
// about the path or about the repeater. The same three are the .NET agent's (`ConsoleOnceAsync`'s
// `silenceIsTheAnswer`, meshmaster.dk's task p4.64-294):
//
//   - **`reboot`**, which is `_board->reboot()` and does not return (CommonCLI.cpp:196-197);
//   - **`region load`** typed at the console, which is the one way a person opens the mode on
//     purpose;
//   - **`setperm <this board's own key> <level>`**, which once it has run leaves this key below
//     admin, and `onPeerDataRecv` then drops every further line from it without a word
//     (MyMesh.cpp:830). Its silence is read back with a blank login instead, which is the
//     stronger check and was there first (task p1.10-48).
//
// A region line of a load is outside the rule already: it is pushed without waiting, and there is
// no silence to read. `ownKeyHex` is this board's own public key, or nullptr for a caller that
// has none - the `setperm` clause is then the one it cannot judge and the line is read as any
// other.
//
// **Since task p1.36-102 the library itself asks this of nothing.** It was the exemption from the
// line that ends a region load after an unanswered console line, and that line is not sent for a
// silence any more: silence is what a path that loses packets sounds like, and a job does not
// spend three more packets to ask. It stays here because it is a reading of the firmware a
// consumer composing its own console lines needs as much as `cliReplyIsHardError` is - which of
// them it will be answered at all - and because it is the .NET agent's own table, kept in step.
// What the library asks instead is `cliLineMayBeRepeated` below.
bool cliSilenceIsTheAnswer(const char* command, const char* ownKeyHex);

// ------------------------------------------- a line that may be sent again (task p1.36-102)
//
// **Whether this console line may go out a second and a third time after a silence.**
//
// TwinOak Brædstrup answers about one exchange in seven through its two hops, and a console line
// had **one** try in a job: a lost answer was a failed job, and the packets a job spent instead -
// a login by key to learn why, the line that ends a region load three times - were packets the
// same path lost at the same rate. So a job on the repeater's own entry sends **the same packet
// again** on silence, three times at most, and this function is the table of which lines that is
// (meshmaster.dk's task p4.66-301, whose words these are):
//
//   may be repeated   `get …`, `set …` except `set prv.key`, `ver`, `clock`, `neighbors`,
//                     `region` and the forms of it that only read, `advert`, `advert.zerohop`,
//                     `time …`, `setperm <this exit node's own key> 0`
//   goes once         every other line
//
// The rule behind the table is *running it twice leaves the repeater as running it once does, or
// costs one more advert*, and each row is a reading of `CommonCLI` at a2921870:
//
//   - **`get …`**, **`ver`** (CommonCLI.cpp:291), **`clock`** (:224, the bare form - `clock sync`
//     at :210 **sets** it), **`neighbors`** (:241) and `board` (:293) only read;
//   - **`set …`** writes the value it carries, so the second write is the first one again.
//     `set prv.key` is the one exception the contract names: it is this repeater's identity and
//     not a preference;
//   - **`region`** (:922, the whole map), **`region get …`** (:948), **`region home`** and
//     **`region default`** in their bare two-word forms (:967 and :990) only read. Every other
//     region line changes the map or opens the loader;
//   - **`advert`** and **`advert.zerohop`** (:202-209) each cost one more advert, which is the
//     contract's own second clause: the thing asked for, once more;
//   - **`time <secs>`** (:229) sets the clock to the value in the line. A second send of the
//     **same** value is answered `(ERR: clock cannot go backwards)` because the clock is already
//     there - the repeater is where one send left it, which is what the rule asks;
//   - **`setperm <our own key> 0`** takes this exit node's key off the list, and `onPeerDataRecv`
//     then drops every further console line from it without a word (MyMesh.cpp:830). So the
//     second send runs nothing and the repeater is where the first left it. At any level **but**
//     0 the same line is `cliSilenceIsTheAnswer`'s third clause and is read back with a blank
//     login instead, which is the stronger check (task p1.10-48) - and a `setperm` of **somebody
//     else's** key is a grant or a revoke of theirs, which no silence may be spent twice on.
//
// **`board` is the one line here the contract's table does not name**, in either column. It is
// the second of a `config.read`'s two extra lines (`ConfigRead.h`, beside `ver`) and it only
// reads, so the rule above covers it where the table is silent; leaving it out would make one
// line of a thirty-line read the only one a lost answer still ends the job on.
//
// `ownKeyHex` is this board's own public key, or nullptr for a caller that has none - the
// `setperm` clause is then the one it cannot judge and the line goes once. A line matched here is
// matched **exactly** or with an argument after one space, which is stricter than the firmware's
// own `memcmp`: a line this table does not recognise goes once, which is where it was.
bool cliLineMayBeRepeated(const char* command, const char* ownKeyHex);

// **Whether a line the table above lets be repeated writes something on the repeater**: `set …`,
// `time …` and `setperm …`, and nothing else (task p1.38-105). The table's rule is *running it
// twice leaves the repeater as running it once does*, which is true of all three - and a job that
// logs in to nobody sends them again on it. **A job that logs in does not**: there the line that
// changes something goes once, as it did before that task, and what goes three times is what only
// asks and the two adverts. So this is the part of the table a job that logs in leaves out, and
// `JobRunner::mayBeSentAgain` is where the two are put together.
//
// Matched as the table matches: after the indent `handleCommand` skips, the word exactly and an
// argument after one space. False for nullptr and for every line that is not one of the three.
bool cliLineWritesAValue(const char* command);

// **How many times a packet of a job goes out before the job gives up on it**: a login, a request,
// and a console line that may be repeated. One number in every job since task p1.38-105. Until
// then it was three in a job that logs in to nobody (task p1.36-102) and two in one that logs in -
// and while a pair has not risen to admin every command is a job that logs in: on 20 December
// 2026, on a path that answers one exchange in three, jobs 89130 to 89132 were each a login twice
// and, where the login was answered, the line `advert` once.
constexpr int kMaxTries = 3;
// The same number under the name it had while only a job with no login had it (task p1.36-102),
// kept for a consumer that reads it.
constexpr int kNoLoginMaxTries = kMaxTries;

// The reply with this line's prefix taken off, or **nullptr when it is not this line's reply**:
// another prefix, or none. `prefix` is what `cliPrefixFor` wrote; an empty prefix passes every
// reply through, which is the unprefixed line's rule as it always was.
const char* cliReplyBehindPrefix(const char* reply, const char* prefix);

}  // namespace mm
