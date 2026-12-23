# Phase 22 — a wake keeps its beat

Written on 23 December. meshmaster.dk's half is its pile 4.73 (task 313).

**What was asked.** Thomas, 22 December, of four gaps in the charts of the unit in
service: *"it looks very periodic?"* Two things were offered, and on 23 December: *"yes,
write both up"*.

**What was found.** The unit checks in every 60.5 minutes on an hour's interval, because
it sleeps the interval from the end of a wake. Its reading steps over a clock hour about
every two days.

**What this pile builds.** 01: a wake is due one interval after the one before it began.

**Chosen by me, his to change before the run:**

- **A beat from the wake's own start**, not the clock's hours: nothing needs the time for
  it, and a unit with no clock keeps it too.
- **A minute at least**, and nothing caught up after a long wake.

## Order and dependencies

| # | Task | Depends on | What it leaves behind |
|---|---|---|---|
| 01 | [a-wake-keeps-its-beat](01-a-wake-keeps-its-beat.md) | — | a sleep of the interval less the wake, a minute at least; the journal and `status` saying both figures |

```powershell
.\tasks\run-all.ps1 -Phase '22'
```

## Before the run (Thomas)

- **Merge the notes pull request of v0.1.16** (#112, *Release notes: v0.1.16, and VERSION
  0.1.17*). It was open on 23 December at 20:45 CET, read in his browser.

## Models

- **Opus 5.6** (`claude-opus-5-6`): 01.

## Afterwards (Thomas)

- A release when it suits, and the unit in service by *Offer and apply*.

## Follow-ups

Review findings go into [FOLLOWUPS.md](FOLLOWUPS.md).
