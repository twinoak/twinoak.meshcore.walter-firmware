# Phase 23 — follow-ups

Items for a later task of this phase are tagged with it. Only the reviewer ticks an item.

- [ ] **[next, with the library at 0.7.20] meshmaster.dk prices a unit's tries from a
  table of agent and version** (its pile 4.74, task 338): the release here that first
  carries the library at 0.7.20 is a line to move there.
- [ ] **[next, with the next sync of the library] A read claimed with `facts: false`**
  (the library's 1.39, task 107) **and `clock.sync` from the network's time** (108) come
  with it.
- [ ] **[his] S-5a in the design repository** still has its old text; phase 20's report
  has the paragraph ready.

## Review of 01 (28 December, from the report; the code was not read)

Merged, every box ticked. The bump's commit carries one line under
`release-notes/unreleased/`, written by `release_notes.py bump --tag --previous`, which
the workflow calls and a test holds it to; a tag that is not newer, or not `vX.Y.Z`,
stops the bump; the by-hand bump in `docs/upstream.md` has the same command.

- **Deviation, accepted: deliverable 6 was already done** (p14-03, November). Phase 13's
  item was out of date and is ticked now. The orchestrator's: it was not checked.
- **To know:** the line ends *not yet on a board* and has to be edited if a bump is on a
  board before its release.
- **Next:** upstream's newest tag is `v0.7.20` and the copy is at `v0.7.19`, so Monday's
  run should open that bump with its line. Whether it is green nobody knows yet.
- **Ticked with it:** phase 22's *the five minutes of a unit being built are answered an
  hour*: meshmaster.dk's task 339 is merged there, not yet released.
