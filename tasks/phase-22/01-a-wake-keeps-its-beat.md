# 01 — A wake keeps its beat

**Depends on:** — (phase 21 is on `main`).
**Spec:** `components/core/cycle/sleep.cpp` (`sleepFor(decision.interval_seconds, …)` ~L170–178) and `duty_cycle.cpp` (`sleepFor` ~L143, `decide()`); `components/core/cycle/wake_cycle.cpp` (the pass's interval ~L828 and ~L1385; a shortened or lengthened sleep ~L1453); `components/core/power/interval_policy.cpp` (`interval_seconds` ~L310); `components/platform/sleeper.cpp` (the timer, ~L97); `docs/cycle.md`, `docs/power.md` (*The bands*); the guard's `awakeMs()`; meshmaster.dk's `tasks/phase-4.73/313-a-gap-is-a-reading-that-is-missing.md`, read only.
**Size:** one session, a short one.
**Model:** claude-opus-5-6

## Goal

A unit sleeps its interval from the moment a wake **ends**. So its rhythm is the interval
and the wake: the unit in service, on an hour, checks in every 60.5 minutes (179 readings
from 15 to 22 December: 171 of the intervals between 60.0 and 63.6 minutes). Its hourly
reading slides half a minute later each hour and about every two days steps over a whole
clock hour, which meshmaster.dk's charts drew as a gap. Thomas, 22 December: *"it looks
very periodic? I'm wondering if it is an artifact…"*; and on 23 December, of the two
halves of the cure: *"yes, write both up"*. The chart's half is meshmaster.dk's.

## Deliverables

1. **The sleep is the interval less the wake.** A timer wake is due one interval after the
   wake before it **began**, so the sleep is the interval less what this wake has been
   awake for. Where that is under a minute, a minute. A wake that outlasted its interval
   sleeps that minute and takes up the beat from there; nothing is caught up.
2. **What it does not touch**: a sleep a person asked for, a shortened or lengthened one,
   the doubling after a fault, and the five minutes of a unit being built, each read and
   said in the report with what it does now.
3. **The heartbeat's `nextCheckInS`** is what the unit will sleep, as it is today.
4. **The unit says it**: the journal's line for a sleep, `wake` and `status` give the
   interval and the sleep, where they differ.
5. **`docs/cycle.md` and `docs/power.md`** say the rule in a sentence each.

## Acceptance criteria

- [ ] Twenty-four wakes of 30 to 40 seconds on an hour's interval begin sixty minutes apart to the second the host's clock gives (the test's name).
- [ ] A wake longer than its interval sleeps a minute and the next wakes are an interval apart again (the test's name).
- [ ] A sleep asked by hand, a shortened one and a fault's doubled one are what they were (the tests' names, unedited where they exist).
- [ ] `nextCheckInS` equals the seconds slept (the test's name).
- [ ] No bound of a wake moves.
- [ ] `tools\verify.ps1` green (rails, host tests, the QEMU boot). CI green.

## What only a board can show

The unit in service after the release: a week of telemetry jobs on meshmaster.dk whose
check-ins stay at one minute of the hour. I read them.

## Out of scope

A wake aligned to the clock's own hours. The server's schedule. A release.
