# 04 — Words that were wrong, and a line the report lacks

**Depends on:** 01, 02, 03 (it writes the bench's section for all three).
**Spec:** `docs/bench.md` (§31 ~L3137–3187, whose first lines name the wrong wake; §32 to §35; a new §36) and `components/modem/include/modem/walter_uplink.h` (~L78); `tasks/phase-24/README.md` (*Where it stopped*: wake 722, 27 December); `components/core/include/core/update/journal.h` (`kAgentJob` ~L86) with `components/agent/firmware_jobs.cpp` (who writes that entry, ~L1396–1410) and `components/core/console/console.cpp` (the journal's list); `components/platform/chip_watchdog.cpp` and `components/core/cycle/chip_watchdog_entry.cpp` (the boot's line for the chip's watchdog); the report's sections in `components/agent/agent_backend.cpp` and `components/core/console/`; `tasks/phase-24/FOLLOWUPS.md` (the *next* items and the bench list).
**Size:** one session, a short one.
**Model:** claude-opus-5-6

## Goal

Small things pile 24's review and its first afternoon on a board left open. None changes
what a wake does.

## Deliverables

1. **Wake 722, not 2114.** `docs/bench.md` §31 and `walter_uplink.h` say *wake 2114 of
   the unit on the roof*. The wake that hung on 27 December was **722**, of the unit in
   service (`tasks/phase-24/README.md`). Both places are corrected, and anywhere else
   the same figure is found.
2. **The journal's `0x0007` is read.** The console's list prints an agent's entry as
   *kind 0x0007, 48 byte(s) - nothing in this build reads it*. It is the agent's record
   of a job (`kAgentJob`): the list says which job, of which product, in what state and
   for which version, in the manner of the entries beside it.
3. **The chip's watchdog in the report**: what it was armed with at this boot (the
   figure the boot's line prints), in the section the report already has for restarts,
   so that it can be read off a unit on a mast.
4. **`docs/bench.md` §36, this pile at the desk**: what 01, 02 and 03 each leave to be
   seen on a board and how it is seen, from their reports' *Not verified here*; and
   pile 24's bench list is gone through, each item kept, corrected or struck with the
   reason (the load after the bare pulse is answered: 25.3 mA against 15.4 and 16.8).

## Acceptance criteria

- [ ] No `2114` is left in the documents or the comments (the report says where it was).
- [ ] The journal's list prints an agent's entry in words (the test's name), and an entry of a kind that really is unknown still prints as it did.
- [ ] The report's section holds the watchdog's figure (the test's name).
- [ ] §36 exists and each of its steps names the line a person is to read.
- [ ] `tools\verify.ps1` green. CI green.

## Out of scope

What a wake does. meshmaster.dk reading the new line. A release.
