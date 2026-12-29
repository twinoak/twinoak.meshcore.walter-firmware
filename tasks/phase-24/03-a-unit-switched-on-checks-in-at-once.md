# 03 — A unit that is switched on checks in at once

**Depends on:** — (it touches nothing of 01 and 02).
**Spec:** `components/agent/agent_backend.cpp` (`loadState()` ~L283–356, with the two boots that owe no wait ~L308–345; `layAsideForPerson()` ~L384–397; the exchange ~L418–431) and `include/walter_agent/agent_backend.h` (`LaidAside` ~L198); `components/core/include/core/cycle/wake_reason.h` (`Wake::kPowerOn`, and what crosses a sleep) and `wake_reason.cpp` (the boot's reason ~L133–165, `timeAwayMs()` ~L384); `components/core/cycle/wake_cycle.cpp` (the sleep's length, ~L1453–1460) and `core/power/interval_policy.cpp`; `components/core/cycle/duty_cycle.cpp` (a unit being built, ~L101–127); `docs/cycle.md` (*How long the board was away* ~L92, *The radio's uptime measures the other wakes* ~L117, *A wake a person asked for owes no wait* ~L156, *The sleep, and when it is shortened* ~L565); `docs/field.md` (~L241–262); `docs/provisioning.md`.
**Size:** one session, a short one.
**Model:** claude-opus-5-6

## Goal

Thomas, 29 December, of two units he had just switched on after five days off: *"their
repeater shows them online, but the exit-node does not.... i would like the walter to do
a check when they turn on, instead of needing to wait a periode(or more?) before doing
the first checkin.... i'd like to get a checkin as soon as they power on(or at least
shortly after)"*.

The unit in service showed why the same day. Its two power-on wakes each brought the
modem up, sent nothing and slept a quarter of an hour: `nothing sent: a wait still owed,
49 s`, then `104 s`, `(the time away: nothing measured it)`. A failed call leaves a wait
behind, the time away is measured by the sleep's timer or by the radio's uptime, and a
power-on has neither: the timer did not run and the radio was reset with the Walter. So
the wait is owed whole, however long the unit was off. And a wait is nearly always
there, because the `observations` post fails at most wakes.

A person switched it on. That is the same as a person asking for it, which already owes
no wait (task p14-06).

## Deliverables

1. **A power-on owes no wait.** A boot whose wake is `Wake::kPowerOn` lays the wait
   aside, whatever left it, where the two restarts that owe none already do
   (`loadState()`), with a `LaidAside` of its own. The module's reset button reads as a
   power-on (seen on 29 December) and is one for this rule. **Not** a restart that was
   asked for, a crash, a brown-out or a watchdog: each keeps its wait, and the reason is
   said where the line is drawn (a board that restarts in a loop must not call the server
   at every turn).
2. **A minute between wakes until the server has answered once.** After a power-on,
   while no call since it has come back 2xx, the sleep is a minute, three times at most;
   after that, or once the server has answered, the interval the policy gives. The count
   lives in the retained record, which a power-on empties, so it begins with one.
   Nothing changes where the band does not allow the modem, where the unit has no token,
   or for a sleep a person asked for; beside the five minutes of a unit being built, the
   shorter of the two is taken.
3. **The unit says it**: `agent state`'s words for what was laid aside and why, the
   wake's record, and the journal at the first such sleep (*switched on, not heard by the
   server yet: a minute, 2 more*). A heartbeat that did go out says the ordinary
   `nextCheckInS`.
4. **The documents**: `docs/cycle.md`'s section on who owes no wait gets its fourth case
   and the sleep's section its new line; `docs/field.md` says *switch it on and it is
   heard within about a minute*, and is corrected at ~L256: **the module's reset button
   reads as a power-on and empties `wake` and `reboots`**; a `reboot` and a restart by
   the firmware do not; the journal keeps either way. `docs/provisioning.md` where it
   tells a person to wait for a first check-in.

## Acceptance criteria

- [ ] A power-on boot whose stored state owes 104 s sends its heartbeat in that wake (the test's name).
- [ ] A watchdog boot, a crash boot and a boot after `reboot` with the same state send nothing, as before (the tests' names).
- [ ] A power-on wake whose heartbeat failed sleeps 60 s; so do the next two if they fail; the fourth sleeps the policy's interval (the test's name).
- [ ] A power-on wake whose heartbeat was answered sleeps the policy's interval, on the beat (the test's name).
- [ ] In a band that does not allow the modem, and on a unit with no token, a power-on wake sleeps what it slept before (the tests' names).
- [ ] The two restarts that already owed no wait, and a person's wake, are what they were (their tests, unedited).
- [ ] No bound of a wake moves.
- [ ] `tools\verify.ps1` green (rails, host tests, the QEMU boot). CI green.

## What only a board can show

A unit switched off and on at the desk: heard on meshmaster.dk within two minutes of the
switch. I read it there.

## Out of scope

meshmaster.dk. The radio's attention. The wait after a crash or a watchdog. Why the
`observations` post fails. A release.
