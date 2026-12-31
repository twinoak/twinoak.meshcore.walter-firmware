# Phase 26 — the answer that lost its OK

Written on 31 December, the morning v0.1.19 went onto four units.

**What was asked.** Thomas, 31 December, with the radio's update of the unit at the desk
handed over four times and never held: *"they all succeed, except for Skovlund which
seems to hang..."*, and, the cause found: *"Yes, lets write up a pile....do we have
anything leftover we could fix at the same time?"*. Of what was left over he chose: one
connection for a wake, a modem left awake remembered, and the small things.

**What was found.** From the unit in service's reports on v0.1.19 (meshmaster.dk jobs
111978/111979 and 112099/112100), the server's record of two units, and the modem
library's own parser run on a host. `tasks/phase-25/FOLLOWUPS.md`, *Found on the board,
31 December*, has the lines quoted.

- **v0.1.19 does what pile 25 built**: an apply's result is on the server in the minute
  of the switch, a modem reset by its line is put down by a call three seconds later, and
  the `observations` post has not failed since.
- **A receive is still not answered, now on other answers.** The claim that hands a unit
  an hour's `status` and `telemetry` fails at its last read, every hour; the claim that
  hands over a radio's apply failed on one unit once and on another four times of four.
  The server leases the jobs and the unit never holds them.
- **The record pile 25 added says what it is**: *it asked for 220 bytes, with 220
  announced and not yet read; the library's response held a receive's answer counting 220
  bytes*. The answer came whole. Only the `OK` after it was missing. The README of pile
  25 read it as a count that moves; that reading was wrong.
- **The cause is in the library's parser** (`walter-modem` 1.5.0, `_parseRxData`), shown
  on a host with the library's own functions lifted unedited and the modem's answer cut
  into reads in 40 000 ways:
  1. A read of the UART ends between the CR and the LF that follow a payload.
  2. The lone CR is appended to the buffer that holds the header and the payload. The
     parser asks whether a CRLF stands *anywhere* after the buffer's first two bytes; the
     header line's does; the buffer is queued.
  3. The LF opens the next buffer. The command task is handed `\n\r\nOK`, which does not
     begin with `OK`. Nothing finishes the command: thirty seconds.
- **On the board the cut is not chance.** The library's receive task reads one byte when
  nothing is buffered and then what has arrived (`_handleRxData`), and bytes arrive from
  the driver 120 at a time, so reads end at 120 k and at 120 k + 1 from an answer's first
  byte. The fatal place is header + payload + 1. **A read of 100, 220, 340, 460, 580,
  700, 820 or 940 bytes loses its `OK` every time** (and of 1059, 1179, 1299, 1419).
  - **820 is the whole `observations` answer**, 815 bytes and 5: the stall of November,
    whenever the modem held both pieces when it served a read for 1500.
  - **220** is the last read of the hourly claim on v0.1.19. Pile 25's task 01 cured the
    first by asking for 815 and then 5, and moved the fault to other lengths.
  The 120 is read off those two lengths, not off the driver's source.
- **Upstream mended it in 1.6.0** (its pull request 183: payloads streamed straight into
  the caller's buffer, and *Complete a CRLF that was split over two UART reads*).
  Upstream's five lines alone do not cure 1.5.0: the buffer is still queued too early. With
  one more change, *a buffer is complete only when it ends in CRLF*, the harness loses no
  `OK` in 40 040 cuts a case.
- **Left over, and taken into this pile:** every call to the server opens a connection of
  its own, a TLS handshake a call and some five a wake, because every request says
  `Connection: close`
  (`core/net/http1.cpp`); a modem left awake by its reset line is not remembered across
  the sleep (pile 25's 03, *Not built*); a trial that ends late posts its result a wake
  late (02's second deviation); older tests and the bench's examples show records no
  board can make any more (01's fifth).

**What this pile builds.**

- **01**: the library's parser keeps the `OK` of a receive however the bytes are cut. The
  pinned 1.5.0 with a patch of two changes, and a host test that runs the library's own
  source and fails without it.
- **02**: one connection for a wake. Requests no longer ask for the close; an answer is
  read to the end its framing gives; the connection is kept for the next call.
- **03**: a modem left awake by its line is remembered across the sleep, and the next
  wake puts it down by a call whatever the band says.
- **04**: a result that becomes owed during a wake is posted in it; the records in tests
  and documents are the ones a board makes; a `2xx` in the list of failed calls says which
  failure it was; the documents say the cause as found.

**Chosen by me, his to change before the run:**

- **A patch on the pinned library, not the library at 1.6.1.** 1.6.1 rewrites the receive
  path, changes TLS and the pools' memory; it is a sync of its own for another day. The
  patch is two changes in one function.
- **The patched source is in the repository** if that is what the build needs, with a
  check that it is upstream's 1.5.0 and the patch and nothing else. The session reads the
  library's licence first and stops if it does not allow that.
- **A call on a kept connection that fails before a byte of its answer came is made once
  more on a new one**, and is no failure. After a byte of an answer, a failure is a
  failure as today.
- **The connection is closed from this end** before a job that keeps the board busy for
  long, and before the sleep.
- **Not in the pile:** the first try of a scanner's flash, which I offered as left over
  and which pile 19 mended in November (the boxes in pile 18's follow-ups were never
  ticked; they are now); the library at 1.6.1; what ends a power-on's minutes; the agent
  library's next sync, which waits for the exit nodes' firmware's next release.

## Order and dependencies

| # | Task | Depends on | What it leaves behind |
|---|---|---|---|
| 01 | [the-librarys-parser-keeps-the-ok](01-the-librarys-parser-keeps-the-ok.md) | — | walter-modem 1.5.0 with two changes in `_parseRxData`; a host test on the library's own source, cut everywhere; the check that nothing else of the library moved |
| 02 | [one-connection-for-a-wake](02-one-connection-for-a-wake.md) | 01 | no `Connection: close`; answers read to their framing's end; one TLS handshake a wake; one more try on a kept connection that had gone |
| 03 | [a-modem-left-awake-is-remembered](03-a-modem-left-awake-is-remembered.md) | — | a retained word for a modem left by its line; the next wake starts the library and takes it down, band or no band |
| 04 | [small-things-and-true-records](04-small-things-and-true-records.md) | 01, 02 | a late trial's result posted in its wake; records of the board's shape in tests and documents; the failed calls' list telling its `2xx` apart; the cause in the documents |

```powershell
.\tasks\run-all.ps1 -Phase '26'
```

## Before the run (Thomas)

- Nothing. No pull request was open on 31 December at about 13:10 CET (read in his
  browser); the notes of v0.1.19 are merged and `VERSION` is 0.1.20.

## Models

- **Fable 5.2** (`claude-fable-5-2`): 01, 02, 03.
- **Opus 5.6** (`claude-opus-5-6`): 04.

## Afterwards (Thomas)

- A release, and its import.
- The unit at the desk first, by *Offer and apply*. **What I read after it:** a claim
  that hands over an hour's `status` and `telemetry` held and run by the unit itself;
  `calls` with no receive unanswered; the handshakes of a wake; then the radio's totals
  over a clean hour, which v0.1.19 never gave.
- Then the other three.
- **The library's maintainers** have mended this in 1.6.0; nothing to send them for it.
  Pile 24's four steps about a late answer are still theirs to know.

## Follow-ups

Review findings go into [FOLLOWUPS.md](FOLLOWUPS.md).
