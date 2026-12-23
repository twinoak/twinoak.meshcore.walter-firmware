# Phase 21 — a unit being built wakes every five minutes

Written on 23 December, the day the first two radios got their firmware from
meshmaster.dk. That repository's half of what was asked the same day is its phase 4.70.
Neither waits for the other.

**What was asked.** Thomas, 23 December: *"i'd also like to change such that we don't
need the reboots... when powered on and while not fully provisioned, it pulls from
meshmaster every 5min instead of every hour"*, *"No need for a cap....it has an
off-button"*, and then: *"Lets build that"*.

**What was found.**

- **Phase 20 works on real radios.** Two units, a factory RAK each (variant AAD0): the
  check, the base written in four minutes, the first install committed in nineteen.
- **Three resets a unit**, because `no-reading` sleeps an hour.
- **The wake ends after a provision** (*the radio is away*), so the first install waits
  for the next wake though it is queued seconds later.

**What this pile builds.** 01: five minutes between wakes while the unit has a token and
its slot holds no golden image, said in the heartbeat and on the console; and the first
install in the provision's own wake where the bound allows it.

**Chosen by me, his to change before the run:**

- **The rule asks the store**, *no golden image*, and not a flag somebody has to clear.
- **A set `wake.interval` and a real `saving` or `critical` are not overridden.**
- **A unit with no token sleeps as before**: it makes no call, so waking it buys nothing.

## Order and dependencies

| # | Task | Depends on | What it leaves behind |
|---|---|---|---|
| 01 | [a-unit-being-built-wakes-every-five-minutes](01-a-unit-being-built-wakes-every-five-minutes.md) | — | five-minute wakes for a unit with a token and no golden image, said in the heartbeat, on the console and in the journal; a first install in the provision's own wake where the bound holds both; what a day of it costs |

```powershell
.\tasks\run-all.ps1 -Phase '21'
```

## Before the run (Thomas)

- **Merge the notes pull request of v0.1.15** (#110, *Release notes: v0.1.15, and VERSION
  0.1.16*). It was open on 23 December at 14:30 CET, read in his browser.

## Models

- **Opus**: 01.

## Afterwards (Thomas)

- A release when the next unit is to be built: it is flashed with the newest factory file
  at the cable anyway. The two units of 23 December do not need it.

## Follow-ups

Review findings go into [FOLLOWUPS.md](FOLLOWUPS.md).
