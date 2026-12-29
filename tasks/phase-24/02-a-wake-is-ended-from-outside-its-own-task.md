# 02 — A wake is ended from outside its own task

**Depends on:** 01.
**Spec:** this pile's `README.md`, *Why nothing ended it*; `components/core/include/core/cycle/wake_guard.h` and `wake_guard.cpp`, whole; `main/main.cpp` (the guard armed ~L587–591; the wake and the loop ~L806–837); `components/core/cycle/wake_cycle.cpp` (`duty_.tick()` ~L617, ~L743, ~L1194, ~L1334, ~L1351); `components/core/include/core/cycle/wake_progress.h`; `components/core/include/core/health/health.h` (`Restart` ~L42–48) and `core/cycle/wake_reason.cpp` (~L155–165); `components/core/include/core/uplink/failure.h`; `components/interfaces/include/interfaces/retained.h` and `restart.h`; `components/platform/boot.cpp` (~L54) and `sleeper.cpp` (the port's host, ~L84); `sdkconfig.defaults` (~L124–133, and the library's two settings ~L199–219); task 01's door; `tools/heap_at_start.py`; `docs/cycle.md` (*What a wake was doing when it was ended* ~L334, *The budget* ~L406).
**Size:** one session, a long one.
**Model:** claude-fable-5-2

## Goal

Nothing in this firmware can end a wake whose main task is blocked. The task watchdog
watches the idle tasks, which a blocked task leaves running; the bound on a wake is
asked by the main task as its loop turns (`wake_guard.h`: *`tick()` is called as the loop
turns*), on the stated ground that *every step of a wake is bounded already*. On 27
December one step was not, and the unit was awake for forty-six hours on the battery of
the repeater it serves. A unit on a mast cannot be reached with a finger.

So the two questions *has this modem call outlasted what it may take* and *has this wake
outlasted its bound* are asked a second time, by a task that is not the one being
guarded.

## Deliverables

1. **A second place that asks.** A task of the platform's own (static, nothing allocated
   after it starts, above the main task's priority) that once a second asks a piece of
   logic in `core/` (no ESP-IDF include, tested on the host) those two questions and does
   nothing else. What the main task tells it is written so that a reader on another task
   cannot read it torn; the report says how.
2. **The call in hand.** Task 01's door gives the call's name and its ceiling before it
   enters the library and takes them back when it returns. The ceiling is the library's
   command time-out for each command that call can send, and 15 s: read in the library,
   a table beside the door, held to the Kconfig by static assertions. A call past its
   ceiling ends the wake **whatever holds the bound off**: with a cable in, the console
   is as dead as the rest.
3. **The wake's bound, by the same rule as `WakeGuard::tick()`**: the same bound, raised
   where `allow()` and `raiseFor()` raise it, put back where `putBack()` does, not
   applying while disarmed, held off by a USB host and its grace and by `stay`. The host
   is asked of the port by the asking task itself, so that a blocked main task cannot
   leave a stale answer behind. `tick()` stays where it is: whichever asks first ends
   the wake.
4. **Ending it writes no flash.** The task writes what `tick()` writes, who asked, in
   retained memory: a new `health::Restart` for a modem call, with which call as a small
   number, and for the bound the one there is. Then it restarts the board. The wake's
   progress record already says the step.
5. **The boot after says it and does not loop.** A wake ended in a modem call is read as
   a watchdog, journalled at step 1 with the call's name and its seconds, printed by
   `wake` and `reboots` and so carried by a report, counted in `wakesMidway`, and counted
   as a failure of the uplink (`core/uplink/failure.h`) by that boot's own main task.
   **The second boot in a row that follows such an end does not start the modem**: it
   leaves it down (task 01, deliverable 4) and sleeps what the policy gives.
6. **What it costs** is said: the task's stack and its high-water mark in the line the
   heap already has at boot, the static RAM, and the rail of `tools/heap_at_start.py`
   still holding.
7. **The documents say what is true now**: the first paragraph of `wake_guard.h`,
   `walter_uplink.h`'s *the deadlines, honestly*, `docs/cycle.md`'s section on the bound
   (asked from two places, and what each can and cannot see), `docs/field.md`.

## Acceptance criteria

- [ ] A library call that never returns ends its wake at its ceiling, with the call's name in the record the next boot reads (the test's name).
- [ ] A main loop that never turns again ends its wake at the bound, and at a raised bound where one was raised: a wake allowed 46 min 10 s is not ended at five minutes (the tests' names).
- [ ] With a USB host on the port, and with `stay`: the bound ends nothing, and a modem call past its ceiling still ends the wake (the tests' names).
- [ ] The two askers agree: every sequence `test_wake_guard` runs through `tick()` gives the same verdict at the same second through the second asker (the test's name).
- [ ] The boot after a wake ended in a modem call: the journal's line, `wake`'s line, `wakesMidway` one more, one failure of the uplink more (the test's name).
- [ ] Two such ends in a row: the second boot makes no call to the fake modem and reaches sleep (the test's name).
- [ ] A call that returns a second inside its ceiling restarts nothing and the month of wakes is what it was.
- [ ] No flash is written from the second task (the report says what guarantees it).
- [ ] `tools\verify.ps1` green (rails, host tests, the QEMU boot). CI green.

## What only a board can show

Task 05's `stall modem` and `stall main` on a unit at the desk.

## Out of scope

The chip's own watchdog (task 04). The task watchdog's settings. A journal entry written
by the second task. meshmaster.dk.
