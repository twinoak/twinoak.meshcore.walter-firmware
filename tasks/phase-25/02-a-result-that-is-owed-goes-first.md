# 02 — A result that is owed goes first

**Depends on:** — (it touches nothing of 01).
**Spec:** `components/agent/agent_backend.cpp` (`run()` ~L445–655: the library's wake ~L540, the trial's steps and `postOwedResult()` ~L566–586; `beat()` ~L669–700; `loadState()` ~L340–365 for who owes no wait) and `include/walter_agent/agent_backend.h` (`kWakePostBytes` ~L86, `kTrialBeatPostBytes` ~L111, `LaidAside` ~L323); `components/agent/firmware_jobs.cpp` (`owedResultDue()` ~L1453, `postOwedResult()` ~L1501, what a claim says it holds ~L448–470, the owed entry ~L1396); `components/agent-core/src/AgentLoop.cpp` (the order of a wake's calls ~L990–1245: config, heartbeat, results, settings, claim, jobs, observations) — a copy, **never edited here**; `components/core/update/self_update.cpp` (the trial); `docs/update.md`, `docs/cycle.md`; `tasks/phase-14/` task 05 (the trial's heartbeat); `tasks/phase-24/FOLLOWUPS.md`, *Found on the board, 30 December*.
**Size:** one session.
**Model:** claude-fable-5-2

## Goal

The result a Walter's own apply owes is posted after the library's wake has returned, and
that wake's last call is `observations`, the one call that fails. On v0.1.18 a failed
receive ends all asking for the boot, so the result was never posted: `owed the result of
the Walter's own apply, job 110139, follows its trial`, at every wake, while the server
ended two applies *failed* on a unit that was running the image.

A result the server is waiting for is the most important thing a wake has to say after
its heartbeat. It goes first, and nothing of this firmware's own is left for after the
call that can fail.

## Deliverables

1. **An owed result is posted straight after the heartbeat this wake sends**: before the
   claim, the jobs and `observations`. For a boot on trial that means after the heartbeat
   that ends the trial and the steps that follow it, as today; for a boot that owes a
   result from an earlier boot, after its first heartbeat. The library is not edited:
   the way is the session's (a first pass with a budget that fits a heartbeat, as
   `beat()` has, is one), and the report says what it costs in calls a wake.
2. **A wake that owes nothing makes the calls it made before, in the order it made
   them.**
3. **Nothing of this firmware's own is asked of the server after the library's wake has
   returned.** If something else is found there, it moves or the report says why not.
4. **A result that could not be posted stays owed** and is the first thing after the
   heartbeat of every wake until it is, as it is the first thing owed a wait today.
5. **The words**: `LaidAside::kResultOwed` reads *a result is owed*, since it is said of
   a commit's result as of a rollback's.
6. **`docs/cycle.md`** has the order of a wake's calls in one place and why
   `observations` is the last; **`docs/update.md`** says when an apply's result goes.

## Acceptance criteria

- [ ] A trial boot whose `observations` receive is not answered posts its apply's result in that wake, and the post precedes the claim in the call log (the test's name).
- [ ] The boot after a rollback, with the same fault, posts the rollback's result the same way (the test's name).
- [ ] A wake that owes nothing: its call log is what it was before this task (the test's name).
- [ ] A result whose post fails stays owed and is posted first at the next wake (the test's name).
- [ ] The trial's three conditions and its tests are unchanged (the tests of p14-05, unedited).
- [ ] `tools\verify.ps1` green. CI green.

## What only a board can show

The unit in service: the apply that puts this image on it reads *succeeded* on
meshmaster.dk within minutes of the switch. I read it there.

## Out of scope

The library and the order inside it. meshmaster.dk. The receive itself (task 01).
