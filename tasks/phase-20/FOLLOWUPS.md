# Phase 20 — follow-ups

Items for a later task of this phase are tagged with it. Only the reviewer ticks an item.

- [ ] **[after both releases] The five fixtures, byte for byte.** Each file of this pile
  in `host_test/fixtures/contracts-ahead/` is compared with meshmaster.dk's own and then
  replaced by it.
- [ ] **[later] A closed port after a job that failed half-way.** The unit could keep a
  mark of its own erase and finish what it began; until then it is the cable's.
- [ ] **[phase 21, 01] The hour between two wakes** of a unit with no battery reading and nothing
  installed. A unit on a bench could wake every quarter of an hour.
- [ ] **[later] The unit's name from the server**: the exit node's label, where
  `unit.name` is unset.
- [x] **[the sync pile's 03] The agent's library is at 0.7.7 here**
  (`components/agent-core/library.json`); the exit nodes run 0.7.19. On 22 December #102
  (to 0.7.8) was merged with no check run and broke `main`; #106 reverts it, #103 and
  #104 were closed by Thomas, #105 (to 0.7.19) is `tasks/sync/03-agent-core-v0-7-19.md`.
- [ ] **[later] The wake's period is 60.5 minutes**, not 60 (the unit at Bellevue, 15 to
  22 December, 171 intervals), so its hourly reading slides over a clock hour about every
  two days and the chart on meshmaster.dk draws a gap. Asked about on 22 December;
  offered, not written.

## Review of 01, 02 and 03, and of the sync pile's 03 (23 December, from the reports; the code was not read)

Phase 20 ended at 03:34 CET on 23 December (#107 to #109), the sync pile's 03 at 05:45 CET
(#105). `VERSION` is 0.1.15 and four lines wait in `release-notes/unreleased/`.

- **01.** Nothing of the firmware changed for the first check-in: a bench session ends in
  a reset at the later of the cable going plus 60 s and the boot plus 300 s, and the boot
  after it runs the wake cycle. What was added is the saying of it, at the boot and at
  `set server.token`.
- **02.** The update machine already took a first install with no reading; what refused
  was `runApply`'s own band check, a step above it. An empty slot's words come from the
  rule a candidate is picked by, in one function.
- **03. One box is not ticked, and the fault is the task's, mine:** it asked for S-5a
  amended in `spec/`, which is a copy of the design repository's `software/spec` and is
  never edited here. The paragraph is in the report, ready to paste there; `docs/` says
  both ways meanwhile. `closed` stands for four of the door's statuses, and a check
  writes a journal line too.
- **The sync pile's 03.** `IUplink::postJobResult` has a third answer: a result the
  server will never take is dropped and no longer posted at every wake. **The heartbeat
  says `accessList`**, as the library's loop does, so meshmaster.dk will send this unit
  jobs with `login: none`. 36 of the library's 206 runner cases are not run through the
  link shim, each for a request the link protocol does not have (the way back and the way
  home, the air overheard, the clock off a text reply). Static RAM +112 bytes; the heap
  at start 46 736 to 54 816 bytes free. The sync script now carries two files of
  upstream's firmware its test fake needs.

- [ ] **[the design repository] S-5a's second way**, pasted into
  `twinoak.meshcore.standard-repeater-design-v2/software/spec/SYSTEM.md` from report 03
  and copied here with `specsync.py copy`.
- [ ] **[bench, starred] A job marked `login: none` on a real repeater** with this unit's
  key in its access list. If a bare request is answered with nothing, `accessList` is a
  word this unit stops saying (one line in `components/agent/identity.cpp`).
- [ ] **[bench, starred] The radio's base from meshmaster.dk** on the unit on the desk:
  the device id the check reports against `rak swd id`, and `ms`.
- [ ] **[upstream] The exit-node firmware's changelog says *Nothing yet* for v0.7.8**, the
  release that moved `postJobResult`.
- [ ] **[by hand] Branches on origin:** `task/p20-01-a-token-is-enough`,
  `task/p20-02-a-base-by-an-offer`, `task/p20-03-the-radios-base-is-a-job` (the driver
  could not delete them) and `revert-102-upstream/v0.7.8`.

## Found in production, 23 December

- The unit on the desk took 0.1.15 by cable, kept its token, and checked in a few minutes
  after the cable went: **01's first bench item holds**, untimed.
- **Its first job failed before it began**: *the repeater's public key is not 64 hex
  characters* (meshmaster.dk's job 94868). The library begins every job, an extension's
  too, with the mesh's `beginJob`, and a repeater with no key has none to give. The cure
  is the server's (its pile 4.69: 64 zeros in the claim), and `CONTRACT.md` §3 says so
  since today in both repositories.
- [ ] **[later] An extension's job for a repeater with no key**, here and in the library:
  that `LinkMesh::beginJob` answers true for 64 zeros with a silent radio was read, not
  run. A host test of it, with the scripted server as strict as meshmaster.dk.

## The bench, 23 December, afternoon

Two units, each a Walter on 0.1.15 with a factory RAK (variant AAD0), each from
meshmaster.dk with no cable after the token (its exit nodes 14 and 15, after its pile
4.69 gave a repeater with no key a name in a claim).

- **The check read a real chip**, twice: a device id each, port open, nothing answered,
  no golden image held. Not compared with `rak swd id` at a cable yet, which is what
  keeps the starred item above open, with `ms`.
- **`provisioned`, twice** (meshmaster.dk's jobs 95129 and 95120), the second in
  3 min 57 s. **The first install committed** on exit node 15 (job 95125, 18 min 48 s, of
  which the flash 15 min 30 s; repeater firmware 0.1.4+cd60bf3); exit node 14's ran when
  this was written.
- *Prepare*, four jobs, ran in **one wake** of about three minutes: 02's offer into the
  base and the empty slot's three words both met the server for the first time there.
- The wake ended after each provision and the first install waited for a reset: phase 21.
- `ms` in the provision's result was not read.
