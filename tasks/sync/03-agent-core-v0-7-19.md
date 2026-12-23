# 03 — agent-core v0.7.19

**Depends on:** nothing.
**Written by:** the reviewer on 22 December 2026, from `tasks/sync/TEMPLATE.md` as `tools/new-sync-task.ps1 -Tag v0.7.19 -Pr 105` fills it (the tag's commit read from the exit-node repository's clone beside this one).
**Size:** one session.
**Model:** claude-opus-5

## What happened

The agent core — `twinoak/twinoak.meshmaster.exitnode-firmware`'s
`lib/agent-core/`, copied here at a commit (`docs/upstream.md`,
`docs/ARCHITECTURE.md` §13) — released `v0.7.19`, and the bump from
`be69234713e738ef2bc46761f00ec9661b19a7f0` to `74ccc272a68c39e3f96960799b54629332d314f5` is **not green**, which is the only case that
needs a session: a green bump is merged by a person and costs nobody anything.

pull request #105

The failing job:

    Pull request #105's own check has not run: it waited for a person's approval, and from
    22 December it conflicted with #102 (v0.7.8), merged that day and reverted the same evening.
    With the revert in (pull request #106) it has no conflict. Its own run is not needed:
    a push to the branch by this session runs the check.

    The one failing job there is, of the v0.7.8 copy on `main` (ci #271, 22 December):
    https://github.com/twinoak/twinoak.meshcore.walter-firmware/actions/runs/51119949759

      components/agent/include/walter_agent/modem_uplink.h:345:8: error:
      'bool agent::ModemUplink::postJobResult(long long int, const char*, std::size_t, bool&)'
      marked 'override', but does not override

    three times (agent_backend.cpp for the host, agent_backend.cpp and firmware_jobs.cpp for
    the board); `host-tests` and `build` red, `partitions` and `release` after them for want
    of an image.

## What was read before the run (the reviewer, 22 December)

Twelve releases in one bump, `v0.7.8` to `v0.7.19`. Nothing of the library was read for
this file; what follows is what is known from the other end, the exit-node firmware's own
piles and meshmaster.dk, and it says where to look first.

- **`IUplink::postJobResult` moved in `v0.7.8`**: the error above. It is the first compile
  error and will not be the last.
- **What a heartbeat says decides what meshmaster.dk sends.** Since the exit nodes' 0.7.16
  an agent whose heartbeat says `accessList` is sent jobs with `login: none`, and from
  0.7.18 and 0.7.19 a claim may carry `firmwareLevel` and a result may say it. Since 0.7.15
  a heartbeat may carry a `console` member and be asked for console lines and a followed
  log. **Find where the library takes each of those words from, and let this unit say only
  what it does**: its mesh is `LinkMesh` over the box link, its console is not the exit
  nodes'. A word said and not kept is worse than a word not said: the server sends the
  old claim to an agent that does not say `accessList`.
- **Tries.** From 0.7.18 a job without a login sends its own packet up to three times,
  where the request or the line may be repeated. This repository's rail *one send per
  command* (below) is about a `set` sent twice, and the library's rule is about what may
  be repeated: read both, and say in the report how the link's `client_tx` and the
  runner's count stand to each other now. The rail is not loosened to make a test pass.
- **Paths.** From 0.7.16 a job says the way out and the way home it used, a claim may
  carry `path.home`, and after a flood the reply's own path is the way home. What of that
  `LinkMesh` can know is the link's to say (`MeshReply`'s fields at the new pin).
- **A job's own log.** The library keeps one per job since 0.7.16 (2 048 bytes on the exit
  nodes, where it cost 3 144 bytes of static RAM), a table of ways back (eight rows, 737
  bytes) and more. **This board had 27 412 bytes of heap free on 18 November.** The report
  gives `.data` + `.bss` and the heap the QEMU boot prints, before and after, and names
  anything that can be made smaller by a constant the library lets a platform choose.
- **The fixtures.** The copied contract tree moves with the pin. Each file in
  `host_test/fixtures/contracts-ahead/` that the new tree now carries is compared byte
  for byte and then removed from *ahead*, with its README row; phase 20's five are not
  among them.
- **Phase 20** (22 December) adds a job type and changes `firmware_jobs.cpp`. If it has
  landed, this bump is answered on top of it; if it has not, it will be answered on top
  of this.

## The task

Bring this firmware to `v0.7.19`.

If `upstream/v0.7.19` is on `origin` — the watch had a credential and pushed
it — `git checkout` it and work there; **do not re-copy a second time**, the
branch already carries the copy. Otherwise branch from `main` as any task does
and make the copy yourself:

```powershell
.\tools\sync-agent-core.ps1 -Ref v0.7.19      # both trees and both manifests, at one commit
.\tools\verify.ps1                            # -Verify runs first, then everything
```

Then, in this order:

1. **Read what upstream changed, in a consumer's terms.** `CHANGELOG.md` at the
   root of the exit-node repository is written for exactly this reader: one
   section per tag, naming any change to the three interfaces, the `MeshReply`
   constants, the fixtures' manifest commit and the library's version
   (`docs/library.md` §10). Read it at `74ccc272a68c39e3f96960799b54629332d314f5`:
   `git -C ../twinoak.meshmaster.exitnode-firmware show 74ccc272a68c39e3f96960799b54629332d314f5:CHANGELOG.md`.
   Then the diff of the four things a consumer watches —
   `docs/upstream.md`'s table says which and why.
2. **Answer the compile errors, which are the contract working.** A method
   added, removed or re-signatured on `IMesh`, `IUplink`, `IPlatform`,
   `IClock`, `IJobExtension`, `JobContext`, `ResultWriter` or `TextOut` is a
   compile error in *our* implementations (`components/agent/`, phase 4's
   tasks 02–04) and is meant to be. Bring them to the new signature; do not
   add a shim that hides it.
3. **Re-read the constants a `static_assert` of ours is held to.**
   `kMeshReplyDataCap` and `kMeshPathCap` are MeshCore's numbers at *upstream's*
   pin, written as the library's own. A reply that does not fit is an overrun
   and not a truncation, so the link's own caps must still be held against
   them at compile time (`docs/library.md` §3.1).
4. **The dangerous one: what the library now *writes*.** An envelope or a
   result shape that moved does not stop anything compiling. It shows up as a
   moved commit in `tests/fixtures/contracts/MANIFEST.txt`, which comes across
   with the copy — compare the old and the new manifest and read the fixtures
   that changed. If the server and a fixture disagree, the server is the
   reference and the fix starts in `twinoak/meshmaster.dk`
   (`docs/upstream.md`, the third tier), never in a local edit here.
5. **The library's own two suites are the proof the copy is whole.** They run
   in this repository's host build (`agent_core_runner`, `agent_core_loop`),
   against the copied fakes and both fixture sets. They pass here as they pass
   there, or the copy is not whole.
6. **Verify**: `tools/verify.ps1`, green. `-Verify` holds both trees against
   their manifests, the rails' entry A holds the library's boundary, and
   `host_test/rails/test_rail_agent_core.cpp` holds the pin's two places equal.

## The rails that must survive this bump

A bump is exactly when one gets quietly lost. All six are the library's own
(`docs/library.md` §8) and this firmware inherits them:

- **TLS is verified.** No `setInsecure()` and no cousin of it, in the library
  or in our uplink, at any pin. The rails' entry A greps the copy for ten
  spellings of it.
- **A password is in RAM for the job and gone.** The claim is parsed in place,
  the credential lands in the job's own buffer, and the library names no store
  and no file system — entry A greps for that too. Our `sendLogin` across the
  link keeps no copy either.
- **One send per command.** A `set` sent twice is a change made twice. The
  link's `client_tx` and the runner's transaction count are equal, exactly.
- **Nothing the mesh says is logged as text.** The library cannot see a frame
  it did not ask for; our link client must drop the mesh's own chat before
  anything decrypts it.
- **Path hashes are two bytes or more, never one.**
- **The contract is the .NET agent's.** One dialect. A second one is a bug
  however well it works.

## Acceptance criteria

- [ ] `tools/verify.ps1` green at `74ccc272a68c39e3f96960799b54629332d314f5`, locally and in CI; the report gives the board image's size delta.
- [ ] Both manifests name `74ccc272a68c39e3f96960799b54629332d314f5` and nothing else does.
- [ ] The library's two suites pass here, with the same case counts as upstream's, or the report says which case changed and why.
- [ ] The six rails above still hold, each with the test or the entry that says so named in the report.
- [ ] The report says what upstream changed that mattered — not "the pin moved", but which of their changes this session had to answer.

## Out of scope

Editing anything under `components/agent-core/` or `host_test/agent-core/`.
They are a copy; a change the library needs is a change upstream, and the
report carries the diff for it. A bug found on the way gets a line in the
owning phase's `FOLLOWUPS.md`.
