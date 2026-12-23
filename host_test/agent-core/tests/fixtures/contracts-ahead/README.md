# The fixtures that wait

**Twenty-five wait today**: `RouteFloodPayload.json`, the payload of the `route.flood`
job type of task p1.29-86, written from the contract text meshmaster.dk's task
p4.58-282 carries word for word; the console's six of task p1.31-88, written
from the contract text that repository's task p4.63-291 carries in the same
words — that pile had not run when this one did; and the followed log's three of
task p1.31-89, from that repository's task p4.63-293, which had not landed on its
`master` when this one ran; and the region load's five of task p1.33-96, which are
the one exception to the paragraph below — they were **copied** from that
repository's `master`, because its task p4.64-294 had landed by the time this task
ran and the only thing missing was the sync; and the access list's four of task
p1.33-97, which were copied as well, but from that repository's **task branch**
for its task p4.64-296 rather than its `master`; and the way home's one of task
p1.34-98 beside the job's paths' three of task p1.34-99, all four copied from
that repository's `master` once its task p4.65-297 had landed there; and the claim's firmware level
of task p1.36-103, written from the line because that repository's pile 4.66 had run its task 298
and no more when this one ran; and the result's firmware level of task p1.37-104, written from the
line for the same reason — the task that puts the member in a result on that side, its 303, had not
run either. Everything else this side needs is in the
copied tree ([`tests/fixtures/contracts/`](../contracts/README.md)), which is
the contract. Ten have waited here and all ten came across the same bytes as the
lines that had waited — the neighbours result of task p1.15-56 and the update's five of
task p1.15-61 in the sync of 19 November, and pile 1.20's four in task
p1.25-77's sync of 4 December: the claim of a wake that has already made one,
the answer to a result that says more work is waiting, and the two claims that
say what the exit node holds. The directory stays, because the two repositories'
piles will run side by side again.

**Not a copy — ever.** Every file here is an envelope of the agent protocol that
twinoak/meshmaster.dk has not put on its `master` at the time the task that needs
it ran, written here **from the line the task carries** so that this side can be
built and tested against the same bytes. The two repositories' piles run at the
same time, and neither waits for the other.

**The console's six were compared on 17 December, before any release.** meshmaster.dk's pile
4.63 landed that day (`df4ae5d`, its task p4.63-291) while task p1.31-88 waited for the release's
own pull request, and the six copied files were read from its `master` and compared with the six
here. **Five are the same bytes.** `HeartbeatReplyConsole.json` was not: it had been written in
`HeartbeatReplySettings.json`'s shape, which carries `pollIntervalS` 30, where the contract's own
sentence - *while an ask is out the reply's `pollIntervalS` is 15* - and the copied file both say
15. The waiting file and the two tests that hold it were corrected to the copied bytes, so all six
now agree. The sync itself is still the next pile's (`tasks/phase-1.31/FOLLOWUPS.md`): bringing the
set across also brings task p1.29-86's `RouteFloodPayload.json` and a second flood sample, which are
that task's to point at the copied tree.

**The region load's five were copied, not written, on 17 December.** meshmaster.dk's task
p4.64-294 was on that repository's `master` (`07f9d97`, the clone beside this one) when task
p1.33-96 ran, so the five files - `ClaimedJobCloseRegionLoad.json`, the three results, one for each
`state`, and `RegionLoadReport.json` - were read from the copied tree of the other side and written
here byte for byte. The comparison a waiting fixture waits for is therefore already done, and these
bytes are the contract's own rather than a reading of a line. They wait here all the same, for the
one reason the other ten do: `tools/sync-fixtures.ps1` brings the whole set, the console's nine and
`RouteFloodPayload.json` with it, and pointing those at the copied tree is the `[next]` item of pile
1.31's `FOLLOWUPS.md`. The sixth file of that task, `CliPayloadCloseRegionLoad.json`, is the
server's own tick on a `cli` payload and no envelope this firmware reads, so it is not here.

**The log's three were compared on 17 December, off a branch.** meshmaster.dk's
task p4.63-293 was being written in the clone beside this one while task p1.31-89
ran: its three generated files were read from that **task branch** and compared
with the three here, and all three are the same bytes. One of them moved to get
there — `HeartbeatConsoleLog.json` had been written with the contract's own
three-line sample of commands, where the generated file carries this board's
twelve with `log` appended, which is `HeartbeatConsole.json` plus the field. A
branch is not a contract, so the sync and the byte-for-byte comparison against
`master` are still owed and are in the pile's `FOLLOWUPS.md` with the other six.

**The access list's four were copied on 18 December, off a branch.**
meshmaster.dk's task p4.64-296 was written in the clone beside this one while
task p1.33-97 ran, and its `master` did not carry the member yet, so the four
files - `AgentHeartbeatAccessList.json` for the heartbeat's member,
`ClaimedJobLoginNone.json` for the claim's, and `JobResultReportLoginNone.json`
and `JobResultReportLoginAfterSilence.json` for the two words the result's
member can carry - were read from that **task branch** (`e501057`) and written
here byte for byte. So these are generated bytes and not a reading of a line,
as the region load's five are; but a branch is not a contract, so the sync and
the comparison against `master` are both still owed, exactly as they are for the
log's three above.

**`JobResultReportLoginAfterSilence.json` is what an *older agent* sends**
(task p1.36-102). This firmware wrote that word for one pile: a `login: none`
job whose request went unanswered made a blank login to learn why, and said
`afterSilence` where that login was answered and the packet went once more. Task
p1.36-102 took the login off - on a path that carries about one exchange in seven
a login that is not answered says nothing - and a `none` job now sends the same
packet again instead, up to three times, and reports `login: none` whatever comes
of it. The word is still **read**, by meshmaster.dk from an exit node older than
that task, and `mm::kJobLoginAfterSilence` stays in `agent/JobEnvelopes.h` as the
word this end reads and never writes. So this file waits here as the shape of an
older agent's result rather than as an envelope this firmware builds, and the
comparison it waits for is a comparison of that shape. It is not deleted: the
server's reader is the contract, and the bytes it must keep accepting are these.

**The way home's two were written on 18 December, from the line, off a branch
that was being written.** meshmaster.dk's task p4.65-297 was **in the working
tree** of the clone beside this one while task p1.34-98 ran — `PathInfo.Home`
already written in `src/MeshMaster.Contracts/JobTypes.cs` and not committed to
any branch — so the two files here, `DiscoverResultPathHome.json` and
`ClaimedJobPathHome.json`, are each their copied envelope with
`,"home":[…]` inside its `path`, placed **after** `learnedAt` because that is
where a C# record puts a property declared after its positional parameters.
Nothing generated them: that repository's fixtures had not been regenerated, so
unlike the region load's five and the access list's four these are a reading of
the contract's own text and not its bytes. The comparison is owed twice over,
and `ClaimedJobPathHome.json` may never get a twin at all — that task's
deliverable 5 is a test that **no claim** carries the member — in which case the
file stays here as the shape this firmware reads.

**The way home's two were compared on 18 December, and one of them was wrong.**
meshmaster.dk's task p4.65-297 landed on that repository's `master` (`5bbffa5`)
while task p1.34-99 ran, so the generated bytes could be read at last.
`ClaimedJobPathHome.json` is **the same bytes**: the reading of the line held.
`DiscoverResultPathHome.json` was not, and not because a member sat in the wrong
place — the server generated a **named second sample**, `DiscoverResultHome.json`,
carrying its own hops and its own `learnedAt`, where this side had guessed
`DiscoverResult.json` with the member appended under a name of its own choosing.
The waiting file was deleted, the generated one copied here under its own name
and the tests pointed at it: a name is as much of the contract as a member is.
Two more files came across in the same reading, for task p1.34-99's own three
members — `JobResultReportPaths.json`, a result that says the way its reply came
home, and `JobAir.json`, the `air` member as a record of its own. All three
copied that day are generated bytes rather than a reading of a line, as the
region load's five are, and they come from `master` rather than a branch — so the
only thing still owed for them is the sync itself.

**The claim's firmware level was written from the line on 19 December.** meshmaster.dk's task
p4.66-301 - the server's half of this one - had not run when task p1.36-103 did: that repository's
`master` was at `c2a7234`, its pile 4.66's task 298 landed and `firmwareLevel` in no file of it,
generated or otherwise. So `ClaimedJobFirmwareLevel.json` is a reading of the contract's own line
and not a copy, as `RouteFloodPayload.json` and the console's six were. The line is exact about the
bytes, which is the one thing that makes such a reading as good as a copy until the sync proves it:
*the bytes of `ClaimedJobLoginNone.json` with `,"firmwareLevel":2` before the closing brace*, and
`WaitingFixtures.TheFirmwareLevelIsTheNoneClaimWithTheMemberLast` holds the two files to each other
rather than to a transcription. The comparison and the sync are both owed, and are in the pile's
`FOLLOWUPS.md` with the rest.

**The result's firmware level was written from the line on 20 December.** meshmaster.dk's task
p4.67-303 - the half that reads it - had not run when task p1.37-104 did: that repository's `master`
was at `fa7ba77`, its pile 4.66 landed whole and `JobResultReportFirmwareLevel.json` in no directory
of it. So the file here is a reading of the contract's own line and not a copy, as
`ClaimedJobFirmwareLevel.json` is. The line is exact about the bytes - *the bytes of
`JobResultReport.json` with `,"firmwareLevel":2` before the closing brace* - and
`WaitingFixtures.TheResultsFirmwareLevelIsTheResultWithTheMemberLast` holds the waiting file to the
**copied** one rather than to a transcription, which is the firmest footing a waiting fixture gets:
the base it is built on is the contract already. One thing about it is worth saying out loud,
because it reads like a mistake and is not: `JobResultReport.json`'s own `log` says *login ok
(session reused)*, and a job on a reused session makes no login and would carry **no** level. The
bytes are the contract's all the same, the sample's log is sample text, and nothing here guesses at
a better base than the line names. The comparison and the sync are both owed.

`tools/sync-fixtures.ps1` does not touch this directory and
[`MANIFEST.txt`](../contracts/MANIFEST.txt) does not list it. The copied tree is
the contract and stays the contract: when the other side lands,

```powershell
.\tools\sync-fixtures.ps1 -Commit master
```

brings the real file across, it must be **the same bytes** as the one here, the
tests are pointed at the copied tree and the file here goes. A difference is a
wire the two ends do not agree on, and it is found before any release — it is the
first item of the pile's `FOLLOWUPS.md`.

| File | Written for | From meshmaster.dk's |
|---|---|---|
| `RouteFloodPayload.json` | task p1.29-86, the `route.flood` job type | task p4.58-282 |
| `HeartbeatConsole.json` | task p1.31-88, the heartbeat's `console` member | task p4.63-291 |
| `AgentHeartbeatConsole.json` | the same, **nesting** `HeartbeatConsole.json`: `AgentHeartbeat.json` with the member appended, as the update's and the settings' pairs are | task p4.63-291 |
| `ConsoleReply.json` | task p1.31-88, the `console` member of a heartbeat's reply, **nesting** `ConsoleAsk.json` | task p4.63-291 |
| `ConsoleAsk.json` | the ask itself: an id and one of the board's own lines | task p4.63-291 |
| `HeartbeatReplyConsole.json` | the whole reply, **nesting** `ConsoleReply.json`; written in `HeartbeatReplySettings.json`'s own shape with `console` in place of `settings`, and `pollIntervalS` 15, which is the contract's interval while an ask is out | task p4.63-291 |
| `ConsoleResult.json` | task p1.31-88, the one result: `POST /agent/v1/console/{id}/result` | task p4.63-291 |
| `ConsoleLog.json` | task p1.31-89, one post of a followed log: `POST /agent/v1/console/log` | task p4.63-293 |
| `HeartbeatConsoleLog.json` | the same task, a **variant** of `HeartbeatConsole.json` with `log` beside its commands - it nests in nothing and nothing nests it | task p4.63-293 |
| `ConsoleReplyFollow.json` | the same task, a **variant** of `ConsoleReply.json`'s shape carrying `follow` and no ask | task p4.63-293 |
| `ClaimedJobCloseRegionLoad.json` | task p1.33-96, the claim's `closeRegionLoad`: `ClaimedJob.json` with the one member appended, true or absent and never false | task p4.64-294 |
| `JobResultReportRegionClosed.json` | the same task, a result whose closing line found a load open, **nesting** `RegionLoadReport.json` | task p4.64-294 |
| `JobResultReportRegionNone.json` | the same task, one whose closing line was answered `Unknown command`: `none`, and no `regions` | task p4.64-294 |
| `JobResultReportRegionUnanswered.json` | the same task, one whose closing line went unanswered three times: `unanswered`, `unreachable`, and `failedAt` `request` | task p4.64-294 |
| `RegionLoadReport.json` | the member itself, as a record of its own: `{state, tries, regions?}` | task p4.64-294 |
| `DiscoverResultHome.json` | task p1.34-98's `path.home`, **copied** by task p1.34-99: the server's own named second sample of a discover result, with the member inside its `path`, **after** `learnedAt` | task p4.65-297 |
| `ClaimedJobPathHome.json` | the same member in the same record on a claim: `ClaimedJob.json` with it inside **its** `path`. The server writes it in no claim yet, so this one may never get a generated twin | task p4.65-297 |
| `JobResultReportPaths.json` | task p1.34-99, a result that says the way its reply came home: `JobResultReport.json` with `pathHome`, `pathHomeFrom` and `air` appended, **nesting** `JobAir.json` | task p4.65-297 |
| `JobAir.json` | the `air` member itself, as a record of its own: `{sent, relayHeard, asked, answered}` | task p4.65-297 |
| `ClaimedJobFirmwareLevel.json` | task p1.36-103, the claim's `firmwareLevel`: `ClaimedJobLoginNone.json` with `,"firmwareLevel":2` before the closing brace - the level only travels beside `login: none`, which is why the `none` claim and not `ClaimedJob.json` is the base | task p4.66-301 |
| `JobResultReportFirmwareLevel.json` | task p1.37-104, the result's `firmwareLevel`: `JobResultReport.json` with `,"firmwareLevel":2` before the closing brace - the level a login's own answer carried, last of the envelope. The **copied** base, so the two files are held to each other here and not to a transcription | task p4.66-301 |

The four that left most recently, for the record: `ClaimRequestLeft.json` and
`JobResultReplyWaiting.json` (task p1.20-69) and `ClaimRequestHolding.json` and
`ClaimRequestHoldingNothing.json` (task p1.20-70), all four from
meshmaster.dk's task p4.47-253 and all four compared byte for byte with the
copied file before they were deleted (task p1.25-77's report).

## Adding one

1. Write the file here, from the one line the task carries, with the single
   trailing newline every fixture of the copied tree has. Do not touch
   `tests/fixtures/contracts/` and do not run a sync.
2. Add its line to `kWaiting` in
   [`test/test_contract_fixtures/test_contract_fixtures.cpp`](../../../test/test_contract_fixtures/test_contract_fixtures.cpp),
   beside the bytes themselves — a file here that no test holds to its task's
   line fails the build, and so does one that is already in the copied tree.
3. Add a row to the table above, and name the task on both sides.
4. Read it in the tests exactly as a copied fixture is read, from
   `AHEAD_FIXTURES_DIR` (`platformio.ini`, `[env:native]`).
5. Put the sync, the byte-for-byte comparison and the deletion into the pile's
   `FOLLOWUPS.md`, tagged for the next pile.

A file here whose envelope **nests** — one fixture carried verbatim inside
another, as the copied tree's pairs are — says so in its row and is held to it by
the same suite.

[`docs/upstream.md`](../../../docs/upstream.md) is the page: there first, here
second, and the sync's copy is the one that holds.
