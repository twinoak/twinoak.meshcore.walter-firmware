# Phase 25 — a wake that loses nothing to one call

Written on 30 December, the afternoon v0.1.18 went onto the unit in service.

**What was asked.** Thomas, 30 December, with two applies of v0.1.18 reading *failed* on
meshmaster.dk and the unit running it: *"we need to fix it such that the info is
correct? I wanted to roll this to the other repeaters, but i cannot do that before
bellevue reports the firmware as good"*, and then: *"lets fix the issue"*.

**What was found.** From the unit's own report (exit node 5, jobs 110169 and 110170,
13:49 UTC), the radio's totals an hour at a time, and the code at v0.1.18 and
`walter-modem` 1.5.0. `tasks/phase-24/FOLLOWUPS.md`, *Found on the board, 30 December*,
has the lines quoted.

- **v0.1.18 does what pile 24 built.** Both trials were confirmed, the check-ins are on
  their hour, and nothing hung.
- **The `observations` post ends in a receive the library gives up on, at every wake.**
  6222 bytes sent; a receive asked at +245 ms; the modem's rings for 815 and for 5 bytes
  at +259 and +279 ms; the other end's close at +299 ms; that receive never answered,
  30 s. It is November's stall (`docs/bench.md` §13), unchanged. v0.1.16 wrote it down as
  *the connection closed before the body was complete* and went on.
- **Since pile 24 that costs the rest of the wake.** A call the library gave up on ends
  all asking for that boot and the modem is reset by its line (task p24-01). Two things
  come after `observations`:
  - **The result a Walter's own apply owes.** `AgentBackend::run()` posts it after the
    library's wake has returned, and `observations` is that wake's last call. So it is
    never posted: `owed the result of the Walter's own apply, job 110139, follows its
    trial`, wake after wake, and the server ended both applies *failed*.
  - **The modem's take-down.** After the pulse nothing more is asked, and the modem is
    not asleep. The unit's load over an hour with one ordinary wake in it: **25.3 mA**
    on v0.1.18 (13:49:24 to 14:49:00 UTC, 25.12 mAh in 3 575 s) against 15.4 and 16.8 mA
    on v0.1.16 the same morning. About 8 mA for as long as the unit sleeps.
- **A reading of why that receive is not answered** (the library's parser, read on
  30 December; not reproduced, and the modem's side of it is not known).
  1. This firmware always asks for up to 1500 bytes: `AT+SQNSRECV=<id>,1500`.
  2. The library takes the count out of the modem's `+SQNSRECV: <id>,<n>` line and then
     takes exactly `n` bytes as the payload, whatever they are (`_parseRxData`, the
     branch for a payload of known size, ~L1368). The `OK` is looked for after them.
  3. So a line that says more than the bytes that follow it makes the parser take the
     `OK` for payload. The command is never finished: thirty seconds, with the bytes
     gone from the modem. Pile 15's second ask found exactly that, 35 times of 35:
     `+CME ERROR: 4`.
  4. Every failed call on record has one shape: 815 bytes and 5 more reaching the modem
     some 20 ms apart, and one read for 1500 out in that window. The one answered call
     recorded beside them (a `claim`, 18 November) was a read that came back full, 1500
     of 1873.
  A read that asks for no more than the modem has announced cannot be answered with a
  count that moves while it is being answered.

**What this pile builds.**

- **01**: a read asks for the bytes the modem announced, and no read is asked blind
  while an answer is arriving. A failed receive says what the library's response held.
- **02**: a result that is owed is posted straight after the heartbeat, before anything
  else is asked of the server, and nothing of this firmware's own comes after
  `observations`.
- **03**: a modem that was reset by its line is put down by a call before the long
  sleep: one restart, a boot that only starts the library and takes the modem down.
- **04**: words that are wrong or missing, and the watchdog's own line in the report.

**Chosen by me, his to change before the run:**

- **01 is built on a reading, not on a measurement.** If it is wrong the receive still
  fails, and 02 and 03 make that cost what it cost on v0.1.16, thirty seconds a wake and
  a restart, and nothing else. The record 01 adds says which it was.
- **With nothing announced, one ask a second at most**, and at once after the close: for
  a ring the library dropped. Today it is twenty a second.
- **A wake that owes a result may send two heartbeats** (02), if that is the way the
  session takes: the library is not edited here.
- **A restart at the end of a wake in which the line was pulsed** (03), about ten
  seconds more awake, once. A second failure in that boot ends by the line as today.
- **The line stays the way down only where the modem cannot be asked at all.**
- **Not in the pile:** no `Connection: close` and one connection for a whole wake (the
  second cure, if 01's record says the close is it; also five handshakes fewer a wake);
  a newer or a patched library; meshmaster.dk, whose own pile 4.75 is the other half of
  what was asked.

## Order and dependencies

| # | Task | Depends on | What it leaves behind |
|---|---|---|---|
| 01 | [a-read-asks-for-what-the-modem-announced](01-a-read-asks-for-what-the-modem-announced.md) | — | reads sized by the modem's rings; no blind read while an answer arrives; a failed receive's record with what the library's response held |
| 02 | [a-result-that-is-owed-goes-first](02-a-result-that-is-owed-goes-first.md) | — | an owed result posted straight after the heartbeat; nothing of this firmware's own asked after `observations`; the order of a wake's calls written down |
| 03 | [a-modem-reset-by-its-line-is-put-down-by-a-call](03-a-modem-reset-by-its-line-is-put-down-by-a-call.md) | — | one restart after a pulse, a boot that only takes the modem down and sleeps what was left; the line alone only where the modem cannot be asked |
| 04 | [words-that-were-wrong-and-a-line-the-report-lacks](04-words-that-were-wrong-and-a-line-the-report-lacks.md) | 01, 02, 03 | wake 722 where 2114 stood; the journal's `0x0007` in words; the chip's watchdog in the report; `docs/bench.md` §36 |

```powershell
.\tasks\run-all.ps1 -Phase '25'
```

## Before the run (Thomas)

- Nothing. No pull request was open on 30 December at about 18:20 CET (read in his
  browser).

## Models

- **Fable 5.2** (`claude-fable-5-2`): 01, 02, 03.
- **Opus 5.6** (`claude-opus-5-6`): 04.

## Afterwards (Thomas)

- A release, and its import.
- The unit in service, by *Offer and apply*, started by a person. It runs v0.1.18, so
  the download and the switch are v0.1.18's and the result is posted by the new image.
- **What I read after it, before any other unit:** the apply's own result on its job;
  `calls` in a report (the `observations` post answered, the reads' sizes); the radio's
  totals over a clean hour, which should read what v0.1.16 read.
- Then the two units at the desk, and only then *Release to all*.

## Follow-ups

Review findings go into [FOLLOWUPS.md](FOLLOWUPS.md).
