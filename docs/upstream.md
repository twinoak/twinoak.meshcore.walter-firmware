# Keeping up with the agent core

This firmware is a MeshMaster agent because somebody else already wrote the
hard half of being one. The job logic — fourteen job types and their rules, the
login sequence and its four classes, the config read and apply engines, the
session cache, the airtime budget, the agent API's envelopes, the reply codec,
the observation ring, the offline result buffer and the image a sleep keeps it
in, the backoff and the server policy, and the loop that drives all of it — is
`twinoak/twinoak.meshmaster.exitnode-firmware`'s `lib/agent-core/`, a library
that stands on three interfaces (and an optional fourth, for a consumer that
sleeps) and knows nothing of Arduino, the ESP-IDF,
WiFi, NVS or MeshCore (`spec/proposals/03`, `spec/SYSTEM.md` §8).

This firmware is built **against** that library, not forked from it. The pin is
one line, twice:

```
components/agent-core/MANIFEST.txt   # source: twinoak/twinoak.meshmaster.exitnode-firmware/lib/agent-core at commit be692347…
host_test/agent-core/MANIFEST.txt    # source: … at commit be692347…
```

`be692347` is the tag **`v0.7.7`** itself, which is what `AGENT_CORE_VERSION` in
the copy says. The pin is a *commit* and not always a tag, because the work a
consumer needs is sometimes in the library before its next release: task p9-05
is the first such pin — the exit-node firmware's tasks p1.10-40 and p1.10-41,
which the local door could not do without — and task p10-01 was the second, for
p1.10-42 and p1.10-43, which the unit's nights could not do without. The two manifests are the
only places the commit is written down, and
`host_test/rails/test_rail_agent_core.cpp` fails if they disagree: the board
would be running one release of the agent and the suites testing another.

The library moves — a release when an interface changes or a job type is
added — and this page is how this repository moves with it. Three tiers, and
the first one is the common case.

## How the library gets here, and why it is a copy

Not a dependency the component manager resolves, which is what
[`docs/library.md`](https://github.com/twinoak/twinoak.meshmaster.exitnode-firmware/blob/master/docs/library.md)
§2 describes and what task p4-01 set out to do:

```yaml
# what a consumer with access to a public upstream would write
dependencies:
  twinoak/agent-core:
    git: https://github.com/twinoak/twinoak.meshmaster.exitnode-firmware.git
    path: lib/agent-core
    version: be69234713e738ef2bc46761f00ec9661b19a7f0
```

**That repository is private.** The component manager resolves a `git` source by
cloning it, and the clone happens *inside the build*: in the ESP-IDF container
on this machine, which has no credential, and on the CI runner, whose
`GITHUB_TOKEN` is scoped to this repository alone. Both fail with *Repository
not found*, so a build pinned that way is a build nobody can run — including
the one CI runs, which is the one that decides whether a branch may merge.

So the library arrives the way `spec/` arrives, which is this repository's own
answer to exactly this question: **a checked copy at one commit, never edited
here, held byte for byte against a manifest.**

| | |
|---|---|
| `tools/sync-agent-core.ps1 -Ref v0.6.0` | `git archive` of that commit out of a clone beside this one, into the two trees, and a `MANIFEST.txt` of SHA-256, size and commit for each. Reads the exit-node clone; writes nothing in it |
| `tools/sync-agent-core.ps1 -Verify` | every file of both trees against its manifest line, plus the two commits against each other. No network, no clone. `tools/verify.ps1` runs it **before the container starts**, and so does CI |
| `components/agent-core/` | the library, as an ESP-IDF component — its own `CMakeLists.txt` and `idf_component.yml`, unedited; ArduinoJson 7.4.3 comes from the public component registry, which needs no credential |
| `host_test/agent-core/` | the four fakes, all three fixture sets - the contracts, the companion frames and the envelopes that **wait** for meshmaster.dk (`tests/fixtures/contracts-ahead/`, which the suites read and the sync pile's task 02 added) - the library's own two suites and upstream's `platformio.ini`, at **upstream's own paths**, so that every case of both suites runs here unmodified |

What the copy costs, stated plainly, is the thing a dependency gives for free:
nobody can bump it without a machine that can read the upstream repository. The
weekly watch below is that machine's job, and it needs one secret to be it.

**What would make the component manager's way work**, whenever somebody wants
it: the exit-node repository made public, or a fine-grained token with
*Contents: read* on it available to **both** the container (a git credential
inside `tools/verify.ps1`'s `docker run`) and CI. The second is two secrets, one
of them on every session's machine, for a library whose bytes are already in
this repository and verified; the first is one decision. Either way the change
here is small: `main/idf_component.yml` gains the `git`/`path`/`version` block
above, `host_test/CMakeLists.txt` points `AGENT_CORE` at
`managed_components/twinoak__agent-core`, and the sync script keeps the fakes
and the fixtures (which the component manager does not carry — they are not
part of the library). Not one line of `components/agent/` changes: the include
path is `<agent/X.h>` either way.

## What a bump actually costs us

Four things, and nothing else of that repository needs watching
(`docs/library.md` §10). The first three stop the build; the fourth does not,
and is the dangerous one.

| Watch | Where | Why we care |
|---|---|---|
| the interfaces | `agent/IMesh.h`, `agent/IUplink.h`, `agent/IPlatform.h`, `agent/IRetained.h`, and `agent/IJobExtension.h` and `agent/TextOut.h` | they are *our* code's contract. A method added, removed or re-signatured is a compile error in `components/agent/` — which is the whole point of them being a contract |
| the `MeshReply` constants | `kMeshReplyDataCap`, `kMeshPathCap` in `agent/IMesh.h` | MeshCore's `MAX_PACKET_PAYLOAD` and `MAX_PATH_SIZE` at *upstream's* pin, written as the library's own. A reply that does not fit is an overrun and not a truncation, so the link's caps are held against them with a `static_assert` |
| `library.json` | the library's version, and ArduinoJson's exact version | the one dependency we also have to resolve, and the version `dependencies.lock` must agree with |
| `tests/fixtures/contracts/MANIFEST.txt` | the dialect's commit | the envelopes the library *writes* are meshmaster.dk's at that commit. **Nothing of ours stops compiling when this moves**, which is why it is watched by name |

`CHANGELOG.md` at the root of the exit-node repository is written for exactly
this reader — one section per tag, naming any change to those four — and a
bump's pull request quotes it.

## Tier one — the weekly pull request (automatic, with one secret)

[`.github/workflows/upstream.yml`](../.github/workflows/upstream.yml), Monday
mornings and on demand:

1. `tools/upstream-check.ps1` reads the exit-node repository's `v*` tags and
   compares the newest with the version in the copy. Nothing newer: it says so
   and stops. **It compares versions and not commits**, so a pin taken past a
   tag — as task p10-01's was, eight commits past `v0.6.0` — reads as *up to date*
   until the next tag is cut. That is the right answer for a watch whose job is
   to notice releases, and it is why the row in *The pin's history* below carries
   the commit as well as the version.
2. Something newer: `tools/sync-agent-core.ps1 -Ref <tag>` over a clone the job
   made in `/tmp`, a branch `upstream/<tag>` carrying both re-copied trees and
   both rewritten manifests, pushed, and a pull request **agent-core \<tag\>**
   whose body is the upstream changelog section and `git log` between the two
   pins — what changed, in their words. The same commit carries the bump's
   release line, `release-notes/unreleased/agent-core-<tag>.md`: one sentence
   naming the two versions, written by `tools/release/release_notes.py bump`,
   quoted in the pull request and open to editing there before the merge.
3. CI runs on it like any pull request. **Green means the bump compiled for the
   board and for the host, the library's own runner and loop suites still pass
   against the copied fakes, and every rail still holds.** A person merges it,
   and because its line came with it, **a green bump can be released as it is**
   ([`release.md`](release.md)).

**The one secret.** That repository is private and a workflow's own
`GITHUB_TOKEN` cannot read it, so the watch needs `AGENT_CORE_READ_TOKEN` — a
fine-grained personal access token with *Contents: read* on
`twinoak/twinoak.meshmaster.exitnode-firmware` and nothing else:

```powershell
gh secret set AGENT_CORE_READ_TOKEN --repo twinoak/twinoak.meshcore.walter-firmware
```

### What the watch cannot do without a credential

Without that secret the workflow stops at its first step, **green**, with the
whole explanation in the run summary, and changes nothing. That is deliberate:
a watch that failed red every Monday would be noise, and one that pretended to
have looked would be worse. Until it is set, the check is a command on a machine
that has the clone — which is every machine a session runs on:

```powershell
.\tools\upstream-check.ps1 -Upstream ..\twinoak.meshmaster.exitnode-firmware
.\tools\sync-agent-core.ps1 -Ref v0.3.0     # the bump, when there is one
python tools/release/release_notes.py bump --tag v0.3.0 --previous v0.2.0   # its release line
.\tools\verify.ps1                          # and then the test of it
```

Nothing is lost but the Monday morning: the bump is the same commands, and
CI on the branch is the same test.

**One click before CI runs**, once the secret is there. The pull request is
opened by `github-actions[bot]` with the workflow's own `GITHUB_TOKEN`, and
GitHub holds workflows on such a pull request as *action required* rather than
starting them — its guard against a workflow that sets itself off. So the run
waits for **Approve and run** on the Actions tab (or
`gh api -X POST repos/twinoak/twinoak.meshcore.walter-firmware/actions/runs/<id>/approve`),
and that click is the same click as reading the bump.

Only one bump is open at a time: if `upstream/<tag>` is already on `origin`, the
workflow leaves it alone.

You can rehearse the "something newer" path without waiting for upstream:
*Run workflow* with `version = 0.1.4` makes the check believe the copy is three
tags back, so it bumps to the newest one on a real branch and a real pull
request. Close it and delete the branch afterwards — the rehearsal is a test,
not a bump.

## Tier two — a red bump is one command

CI red on such a pull request is the case that needs a session, and there is one
command for it:

```powershell
.\tools\new-sync-task.ps1 -Tag v0.3.0 -Pr 12 -LogUrl <the failing job>
.\tasks\run-all.ps1 -Phase sync
```

It writes `tasks/sync/NN-agent-core-<tag>.md` from
[`tasks/sync/TEMPLATE.md`](../tasks/sync/TEMPLATE.md) — the tag, the pull
request, the failing log, and the standing instructions: read the changelog in a
consumer's terms, answer the compile errors rather than shimming them, re-read
the constants a `static_assert` of ours is held to, compare the fixtures'
manifest commit (the change that stops nothing compiling), and run the
library's own two suites, which are the proof the copy is whole. The template
also lists the six rails that must survive a bump, because a bump is exactly
when one gets quietly lost.

If the watch pushed `upstream/<tag>`, the session continues that branch; if the
watch had no credential, the session branches from `main` and makes the copy
itself. Both are in the template, and so is the bump's release line: the session
keeps it or rewrites it in place, and adds no second one.

## Tier three — a change to the wire protocol

Rare, and not a firmware change first. If the *dialect* moves — an envelope the
library writes, a result shape, a field the server reads — then the reference is
the server and not the library:

1. **meshmaster.dk first.** `MeshMaster.Contracts`' round-trip tests generate
   the fixtures, and that is where the new shape is established.
2. **The exit-node repository second.** Its
   `tools/sync-fixtures.ps1 -Commit <that commit>` brings the fixtures across
   and the library is brought to them; a release follows.
3. **Here third**, as an ordinary tier-one or tier-two bump.

The order is not negotiable: there is one dialect, it is the .NET agent's, and a
firmware that invents a second one is a bug however well it works. Nothing in
this repository may answer a dialect question by editing a fixture: both
fixture sets arrive under `host_test/agent-core/tests/fixtures/` as copies with
manifests of their own, naming the meshmaster.dk commit they came from, and
`-Verify` holds them to it.

## Reading the library you build against

It is on disk, in this repository, at the pin:

```
components/agent-core/include/agent/     the three interfaces and everything else
components/agent-core/src/               the twenty-three sources the board compiles
host_test/agent-core/test/support/       the fakes the suites run against
```

That is not a transcription of it and not a memory of it — it is upstream's
bytes, and `-Verify` says so. The page that explains how to *use* it, method by
method, is `docs/library.md` in the exit-node repository (§11 of it is this
firmware's own mapping, interface by interface); the page for how it fits into
this firmware is [`ARCHITECTURE.md`](ARCHITECTURE.md) §13.

## The modem library, and the one patch on it

The other library this firmware is built against is `dptechnics/walter-modem`, QuickSpot's driver
for the Walter's modem. It is public and in the component registry, so it arrives the ordinary
way: `components/modem/idf_component.yml` pins it to exactly **1.5.0**, `dependencies.lock` holds
the hash of its files, and the component manager fetches it into `managed_components/`, where
nothing edits it. Nothing watches it for releases; a bump is a task.

**One file of it is not compiled as it comes** (task p26-01, 31 December 2026).
`src/WalterModem.cpp` is compiled from a copy in the build directory with
[`components/modem/patches/walter-modem-1.5.0/parser-keeps-the-ok.patch`](../components/modem/patches/walter-modem-1.5.0/parser-keeps-the-ok.patch)
applied: two changes in `_parseRxData`, the library's receive parser. At 1.5.0 a read of the UART
that ended between the CR and the LF after a payload made the parser queue the answer with the
lone CR and open the next buffer with the LF, so the command task was handed `\n\r\nOK` where it
should have been handed `OK`, and a receive whose bytes had all come was given up after thirty
seconds. On a board that was no chance: the driver hands bytes over 120 at a time, and every read
of 100, 220, 340, 460, 580, 700, 820 or 940 bytes lost its `OK` - the hourly claim's last read, and
the whole `observations` answer, among them. The patch completes a CRLF split over two reads
(upstream's own lines, from its 1.6.0) and takes a buffer for complete only when it *ends* in
CRLF. Why a patch and not 1.6.x: upstream's mend came with a rewritten receive path, changed TLS
and changed pool memory, which is a sync of its own.

Three things keep it one patch on upstream's library and not a library of our own, and
`tools/modem_patch.py` is all three (rail R28 holds `tools/verify.sh` to running them):

| | |
|---|---|
| `modem_patch.py apply` | the only thing that makes the patched file: exactly, refused unless the library's file is the one the patch was made against and the result is the one the `PIN` beside the patch names. The firmware build exchanges the one source in the library's target with it (`tools/cmake/patched_walter_modem.cmake`), and the host tests lift the parser out of its output |
| `modem_patch.py check` | **what is built is upstream's 1.5.0 and the patch and nothing else**: every file under `managed_components/dptechnics__walter-modem`, hashed as the component manager hashes a component, against the hash in `dependencies.lock`; the one file before and after the patch. In `verify.sh`'s `deps` step, before anything is compiled |
| `modem_patch.py built` | the build's own `compile_commands.json`: the patched file compiled once, as part of the library; its other six sources from `managed_components/`; upstream's `WalterModem.cpp` nowhere. In the `build` step, with every source's path and hash in `out/verify/build.log` |

**The test** is `host_test/modem-library/`: the library's own parser, lifted by name out of the
file the firmware compiles, fed the modem's answers cut into reads in every way a UART can -
the record of 31 December, the board's rhythm for every read length from 1 to 1500, a forced cut at
every position, cuts by a seeded generator. ctest runs it twice: `modem_library` on the patched
file, where every case passes, and `modem_library_as_upstream_has_it` on the registry's, which is
**held to failing**. Its last two cases name what 1.5.0 does not hold, patched or not: a line glued
to a send's prompt.

**How the patch is dropped.** The day the pin moves to 1.6.0 or later the patch goes and the test
stays. `modem_library_as_upstream_has_it` will say so by itself - it begins to pass, which fails
the build - and what goes with the patch is listed in
[the patch directory's own page](../components/modem/patches/walter-modem-1.5.0/README.md). The
library's licence (DPTechnics, five clauses) is why that one directory carries a notice of its
own: the patch holds lines of the library.

## The pin's history

| Tag | Commit | When | Why |
|---|---|---|---|
<!-- upstream.yml inserts the newest row directly under this line -->
| `v0.7.21` | `757711f97011c5d88659515556ddb59e9ac36223` | 28 December 2026 | the weekly bump (`upstream.yml`), pull request below |
| `v0.7.19` | `74ccc272` | 21 December 2026 | the weekly bump (`upstream.yml`, pull request #105), red in CI and taken by the sync pile's task 03. **Twelve releases in one bump**, of which five carry something: `v0.7.8` moved `IUplink::postJobResult`, which gained `int& refusedWith` - a status the library calls the server's verdict (400, 404, 409, 410, 413, 422) is now a **third answer**, so a result the server will never take is dropped rather than re-posted at every wake for ever; `v0.7.11` appended **`route.flood`** and made `mm::kJobTypeCount` fourteen, which the heartbeat, `agent id` and three documents say; `v0.7.16` grew a job's log to 2 048 bytes and took `ResultBuffer::kCapacityBytes` from 12 288 to 11 264, so `mm::kMaxKeptImageLen` is **18 344** and `sizeof(mm::JobRunner)` is 5 976 bytes smaller; `v0.7.18` and `v0.7.19` are a claim member and a result member of the repeater's firmware level, both of which the library fills off a login reply this end already hands it. **What acts on this unit with nothing here asking for it:** every heartbeat now says `accessList`, so the server may mark a claim `login: none` and such a job is one send and no login at all. Nine methods arrived with bodies and `LinkMesh` takes every one defaulted, because §6 of the link protocol has no request behind it: the way home a flood proved, a claim's `path.home`, the relay an exit node overhears, a region named for one flood (§6.5 has three modes and none that names one) - thirty-six of the runner suite's 206 cases are not run through the link shim for it, where sixteen of 136 were. Upstream's loop suite is 127 cases and all 127 run through `ModemUplink`, settings and console calls included, which a Walter answers with no provider at all. The copy was not whole: upstream's `test/support/FakeMesh.h` has included `mesh/TransportScope.h` - upstream's **firmware**, not the library - since `v0.7.11`, so both files come across now and the `<SHA256.h>` they ask for is a shim over `core::image::Sha256` held to RFC 4231. The contract fixtures moved to meshmaster.dk `d1fe99b` (95 -> 109 files, no existing file's bytes changed) and **ten of this end's waiting fixtures graduated**; the companion frames are still `28daabd` (48). `kMeshReplyDataCap` 184 and `kMeshPathCap` 64 unmoved; ArduinoJson still 7.4.3. **+15 824 bytes of image, and 8 080 bytes more internal heap** |
| `v0.7.7` | `be692347` | 22 November 2026 | the weekly bump (`upstream.yml`, pull request #92), red in CI and taken by the sync pile's task 02. Eight of upstream's tasks and four releases, of which only `v0.7.6` carries anything: **two methods of `IUplink` moved** and `IMesh` gained one with a default. `claimJobs` takes `transactionsLeft`, `holding` and `holdingCount` and `postJobResult` a `bool& jobsWaiting` - both passed straight to the library's own writer and reader, and the claim's request buffer is now `mm::kMaxClaimRequestLen` (256) where 32 bytes could not hold a list of held jobs. **What acts on this unit with nothing here asking for it:** a claim whose answer did not come back whole is made *once* more in the same wake, which a wake of 9.2 s does inside its 300 s bound, and a job handed over again whose result this end keeps is answered with that result rather than run twice. `maxClaimsThisWake` stays unset: one claim a wake, as before. The way back (`IMesh::tellTheWayBack`) is defaulted here - §6 of the link protocol has no request that sends a PATH packet - so `LinkMesh` is untouched, a reply's route reads *not known*, and sixteen of the runner suite's 136 cases are not run through the link shim (eleven for the way back, three for a job log that is full, two from `v0.7.3`). Upstream's loop suite is 91 cases and all 91 run through `ModemUplink`. The host suites needed upstream's third fixture directory, `tests/fixtures/contracts-ahead/`, which the copy now carries. `kMeshReplyDataCap` 184 and `kMeshPathCap` 64 unmoved; the contract fixtures still meshmaster.dk `28daabd`; ArduinoJson still 7.4.3. +3 200 bytes of image |
| `v0.7.3` | `b6d4cfb2` | 20 November 2026 | the weekly bump (`upstream.yml`, pull request #87), red in CI and taken by the sync pile's task 01. Thirteen of upstream's tasks and four releases; **no interface moved and no constant of `MeshReply` moved**, so nothing of this repository stopped compiling. What it cost: the shim of the library's loop suite grew the four knobs the original grew (an update asked for in a heartbeat's reply, and a batch whose answer was lost); the kept image is **version 2** and `mm::kMaxKeptImageLen` is **19 368** bytes, 40 more than before, which this repository now reads off the library instead of adding up itself (`agent::kLargestKeptImage`; the scratch of 19 456 holds it with 88 bytes over); every console line of a job now carries a prefix the repeater reflects, which the simulated RAK had to learn; and a console line nobody waits for - the region loader's - needed `LinkMesh` to give up the exchange before the next send, or the radio answers it `ERR_BUSY`. The contract fixtures moved to meshmaster.dk `28daabd` (95 files) and the companion frames are the same bytes at that commit. ArduinoJson is still 7.4.3. +10 224 bytes of image |
| `v0.6.0`+8 | `6290e092` | 8 November 2026 | task p10-01, for the night of 8 November: `AgentLoop::restore` gained a second parameter, *how long the board was away*, and takes it off a hold or a `Retry-After` (p1.10-42) — without which one failed call bought six hours of silence at the unit's hourly wake. `IMesh::answersLocallyFor(key)` came with it (p1.10-43), so the wake prices a job the local door answers at its reply waits instead of at airtime gaps it never spends, and `cliReplyValue` reads a bare `>` as the empty value rather than a raw line (p1.10-44). No release between the two pins, so `AGENT_CORE_VERSION`, `library.json`, `idf_component.yml` and ArduinoJson's 7.4.3 are all unmoved: this bump is three commits of behaviour and not one byte of version |
| `v0.6.0`+4 | `8c24da5b` | 8 November 2026 | task p9-05, and the first pin that is not a tag: `IMesh` gained `answersLocally()` (p1.10-40) and `loginMaterialFor` a second parameter (p1.10-41), which together are the local door's *no airtime, no password* — the work the unit needed four commits before the library's next release. Three releases came with it (`v0.3.1` the UTF-8 strings, `v0.4.0` the heartbeat's observer and `failedAt`, `v0.5.0` the flood scope and the neighbours, `v0.6.0` a lighter TLS on a Heltec), every one of them additive: nothing of this repository changed to compile against them |
| `v0.3.0` | `cc5a3436` | 22 October 2026 | the pin task p4-01 landed with (its second session): `IRetained` and the image a sleep keeps, a wake that keeps its budget, `IMesh::supports()`, `MeshReply` without `viaPath`/`snr`, and both of p4-01's upstream findings taken — so this repository compiles the library in its own dialect and exempts no warning of it |
| `v0.2.0` | `bbe7ae05` | 15 October 2026 | the first copy (task p4-01, first session): the first release of the library a consumer may pin, and the first ESP-IDF build of it anywhere - never on `main` |
