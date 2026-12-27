# 01 — The library's bump brings its own line

**Depends on:** — (phase 22 is on `main`; v0.1.17 is released).
**Spec:** `.github/workflows/upstream.yml` (*Re-copy at the new tag* ~L174, *What upstream changed* ~L181, *Push the bump and open the pull request* ~L231–260: the one commit, `agent-core $TAG`, and the pull request's body); `tools/upstream-check.ps1`, `tools/sync-agent-core.ps1` and `tools/new-sync-task.ps1`; `tools/release/release_notes.py` and `test_release_notes.py` (what a waiting line is and what it may hold), and where in `tools/release/` a release is refused for want of one; `release-notes/README.md` and `release-notes/unreleased/`; `docs/upstream.md` and `docs/release.md`; `tasks/sync/` (what a sync session follows) and `tasks/RUNBOOK.md` (the line a task leaves); the same thing solved in the repeater firmware, read only: `..\twinoak.meshcore.repeater-firmware\tasks\phase-3.19\01-a-bump-brings-its-own-line.md` and its report; `tasks/phase-13/FOLLOWUPS.md` (~L69: the body `.github/workflows/release.yml` ~L439 writes, and `docs/release.md` ~L88).
**Size:** one session, a short one.
**Model:** claude-opus-5-6

## Goal

A release needs a line waiting in `release-notes/unreleased/`. A task leaves one in its
own pull request. The weekly bump of the agent library is made by a workflow and leaves
none, so a bump that is merged green cannot be released by itself. The repeater firmware
met exactly this on 23 December and was mended; this is the same mend here.

## Deliverables

1. **The bump's commit carries a line**: one file under `release-notes/unreleased/`,
   named for the library and its tag, in the same commit as the re-copy, written by the
   workflow from the two tags it already has. One sentence, by the rules
   `release_notes.py` holds: that the unit's agent is built on the library at the new
   tag where it was at the old one. No list of what changed in the library: the pull
   request's body has that.
2. **The pull request's body says so**: that the line is there, what it says, and that
   it may be edited before the merge.
3. **A sync task's session keeps or rewrites that line** and adds no second one for the
   same bump: what a sync session follows, and the runbook, say it.
4. **Proven without a real bump**: by the workflow's own rehearsal if it has one, and by
   a host test of the line it writes against `release_notes.py` for a tag of today's
   form. The report says which, with the run's link if there is one.
5. **`docs/upstream.md` and `docs/release.md`** say in a sentence each that a green bump
   can be released as it is.
6. **Riding along:** the release's own notes pull request says in its body what is true
   of its check, and `docs/release.md` with it: a `ci` run is started and held for a
   maintainer's approval (phase 13's follow-up). Words only: no step of the release
   changes.

## Acceptance criteria

- [ ] The line the workflow writes for a tag of today's form passes the release notes' own rules (the test's name).
- [ ] A bump whose line is already there gains no second file (the test's name).
- [ ] What a sync session follows, and the runbook, say what it does with the line.
- [ ] The notes pull request's body no longer says no check runs.
- [ ] `tools\verify.ps1` green (rails, host tests, the QEMU boot). CI green.

## Out of scope

The library's change list in the notes. A release. The library itself.
