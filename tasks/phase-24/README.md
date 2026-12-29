# Phase 24 — a wake that cannot be stuck

Written on 29 December, the day the unit in service was found to have been awake for
forty-six hours.

**What was asked.** Thomas, 29 December: *"We need to find out why that watchdog failed.
That is very important, since i won't be able to do a reset when it is mounted in the top
of a mast"* and *"It is top priority to make this not happen again"*; then, with the
reading in hand: *"We need to write up the fixes to this"*. And of two units he had just
switched on: *"i would like the walter to do a check when they turn on, instead of
needing to wait a periode(or more?) before doing the first checkin.... i'd like to get a
checkin as soon as they power on(or at least shortly after)"*.

**What was found.** From the unit's own journal and report (exit node 5, jobs 108091 and
108092), the radio's readings, and the code at v0.1.16 and `walter-modem` 1.5.0. Times
are UTC, from the unit's clock, which was the network's.

- **Where it stopped.** Wake 722, 27 December: the `heartbeat` call began at 14:10:53 and
  ended *the modem refused the connection*; the wake's record is at 14:11:23, thirty
  seconds on (`steps yy-yyyrx-y, awake 37 s`); the radio's last request from the Walter,
  the sleep notice, is at 14:11:25. After that: no sleep, no restart, no byte on the SIM,
  and a steady 42 mA on the unit's load where a sleeping one draws 10. So it stopped
  between the sleep notice and deep sleep, which is `uplink_.takeDown()`:
  `WalterModem::setOpState(WALTER_MODEM_OPSTATE_MINIMUM)`, called with no deadline.
- **Why that call never returned** (read in the library, not reproduced on a bench). Two
  timers are both 30 s: the modem's own bound on a dial (`kSocketConnectTimeoutS`) and
  the library's command time-out. The library's starts first, so on a dial that finds
  nothing the library gives up first and the modem's own `ERROR` arrives a moment later.
  1. On its time-out the library marks the command *notified*; the caller wakes, marks
     it *complete* and leaves. The dial returns false.
  2. The command stays the current one: the library's task frees a complete command only
     on its next turn, and it is back in its queue for up to 30 s.
  3. The modem's late answer is the next thing in that queue. It is handed to the current
     command **before** the switch that would have freed it, and an error line finishes
     it a second time: *notified* again, with no caller left to complete it.
  4. The switch's case for that state waits for the other thread. The current command is
     never given up, every later command is queued behind it and never sent, and its
     caller waits on a condition variable that has no time-out, because only the current
     command is ever timed.
  In wake 722 the failed dial was the wake's last modem call and two seconds of other
  work came before the take-down: room for exactly that late answer.
- **After one time-out nothing the library says can be trusted.** In the wake of 29
  December 12:13 the first dial timed out and the next call ended *the request did not go
  out … 0 bytes sent … the modem said nothing at all after that*: answers were being
  paired with the wrong commands.
- **Why nothing ended it.** The task watchdog (30 s, panic) watches the two idle tasks,
  and a main task that is blocked starves neither. The bound on a wake is asked by the
  main task as its loop turns, and the main task was the one blocked. There is nothing
  else.
- **What mended it.** The module's reset button, pressed at 12:08:29 and again at
  12:22:16 on 29 December. `WalterModem::begin()` pulses the modem's reset line on every
  boot that is not a wake from deep sleep, and the library's state is RAM.
- **A unit that is switched on says nothing for a whole interval.** Both power-on wakes
  ended `nothing sent: a wait still owed` (49 s, then 104 s) `(the time away: nothing
  measured it)`. A failed call leaves a wait, a power-on has nothing to measure the time
  away with, and `observations` posts fail at most wakes, so nearly every unit owes one
  when it is switched on.
- **The module's reset button reads as a power-on** and empties `wake` and `reboots`
  (both counted 2 afterwards). `docs/field.md` says a reset does not. The journal in
  flash is what answered all of the above.
- **Also read, for later:** an error line with no command in hand reaches
  `_finishModemCMD(NULL, …)` in the library; its 1.6.1 polls where 1.5.0 waits, which
  narrows the window of step 2 and does not close it; the first connection of a wake
  took 10.6 s on a good signal.

**What this pile builds.**

- **01**: a modem call that timed out is the last one of its wake, the modem is put down
  by its reset line where it cannot be asked, and the modem's bound on a dial is under
  the library's.
- **02**: a wake is ended from outside the task it guards: a modem call that does not
  return, and the wake's own bound, asked by a second task.
- **03**: a unit that is switched on checks in in that wake, and a minute later if that
  failed.
- **04**: the chip's own watchdog under the bound, for the day nothing of the firmware
  answers.
- **05**: the bench can stall a wake on purpose, so that 01, 02 and 04 are seen to work
  on a board before a unit goes up a mast.

**Chosen by me, his to change before the run:**

- **20 s for the modem's bound on a dial**, 10 s under the library's. It ends a slow
  connection sooner than today; the 10.6 s above is what it is measured against.
- **After one command that was not answered, no more calls in that wake**, even where
  the modem might have come round. That wake loses its remaining calls and the next one
  has them.
- **The modem is put down by its reset line** where it cannot be asked, and at every
  boot that is not a wake from sleep and did not start it.
- **A modem call may take the library's time-out for each command it sends, and 15 s.**
- **The boot after a wake that was ended from outside is a wake**, as it is after the
  bound today; the second in a row does not start the modem.
- **Switched on means no wait is owed**, and up to three sleeps of a minute until the
  server has answered once. A crash, a watchdog and a restart asked for keep their wait.
- **The chip's watchdog is held off by a USB host and by `stay`**, as the bound is.
- **`stall` at the console**: a fault on purpose in the firmware that ships, armed by a
  person at a cable, for one wake.
- **Not in the pile:** a newer or a patched library; a new counter in the heartbeat
  (meshmaster.dk would have to read it); why a dial found nothing on a good signal.

## Order and dependencies

| # | Task | Depends on | What it leaves behind |
|---|---|---|---|
| 01 | [a-call-that-timed-out-is-the-last-of-its-wake](01-a-call-that-timed-out-is-the-last-of-its-wake.md) | — | one door for every call into the library; no call after one that was not answered; the modem down by its reset line; a dial bounded at 20 s |
| 02 | [a-wake-is-ended-from-outside-its-own-task](02-a-wake-is-ended-from-outside-its-own-task.md) | 01 | a second task that ends a modem call past its ceiling and a wake past its bound; the boot after saying which call |
| 03 | [a-unit-switched-on-checks-in-at-once](03-a-unit-switched-on-checks-in-at-once.md) | — | no wait owed at a power-on; a minute between wakes until the server has answered once, three times at most |
| 04 | [the-chips-own-watchdog-under-the-bound](04-the-chips-own-watchdog-under-the-bound.md) | 02 | the RTC watchdog armed with each wake's bound and a margin, held off where the bound is, never ending a sleep |
| 05 | [the-bench-can-stall-a-wake](05-the-bench-can-stall-a-wake.md) | 01, 02, 04 | `stall modem`, `stall main`, `stall all` for one wake; the bench's procedures and what each must leave in the journal |

```powershell
.\tasks\run-all.ps1 -Phase '24'
```

## Before the run (Thomas)

- Nothing. No pull request was open on 29 December at about 14:15 CET (read in his browser).

## Models

- **Fable 5.2** (`claude-fable-5-2`): 01, 02, 04, 05.
- **Opus 5.6** (`claude-opus-5-6`): 03.

## Afterwards (Thomas)

- A release, and its import.
- **The bench before any mast**: the three stalls of task 05 on a unit at the desk, each
  read back with a report. I read them.
- Then the unit in service, by *Offer and apply*, started by a person.
- **The library's maintainers**: what is under *Why that call never returned* above is
  theirs to know. His to send; the four steps are written to be pasted.

## Follow-ups

Review findings go into [FOLLOWUPS.md](FOLLOWUPS.md).
