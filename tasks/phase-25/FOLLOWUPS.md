# Phase 25 — follow-ups

Review findings, by the reviewer. Only the reviewer ticks a box.

## What only a board can show

- [x] **The unit in service, after the update** (01): `calls` in a report, the
  `observations` post answered and the sizes its reads asked for. If it failed again:
  what the library's response held, which says whether the README's reading was right.
  *31 December, v0.1.19 on the unit since 09:10 UTC, read from its report five minutes
  later (jobs 111978, 111979): no failed call in its first three wakes (the eight listed
  are wakes 46 to 49, v0.1.18's); the trial's wake was `awake 18 s`, steps all `y`, where
  v0.1.18's were 44 s; no `the modem did not answer` entry after wake 49. The answered
  call on record, a claim: `0 receives answered "nothing buffered yet"`, rings of 1500,
  374 and 5, a read asked at +246 ms that returned 1500 and one asked at +387 that
  returned 379. An `observations` post that worked is not itself in the record (only the
  newest answered call is kept, and that is the claim): still to be seen is a day of
  wakes without the failure, and the heartbeat's `httpFailures` standing still.*
- [x] **The same unit** (02): the apply that put the image on it reads *succeeded* on
  meshmaster.dk, within minutes of the switch. *31 December, job 111975: taken and
  switched at 09:10:28 UTC, its own result `committed (0.1.18 → 0.1.19)` on the server
  the same minute. The journal: `its result is owed`, `switching`, `on trial`,
  `confirmed: all three conditions`, `its result was posted: committed`, `ended`.*
- [x] **The same unit, a clean hour** (01 and 03 together): the radio's totals (LPP
  channels 12 and 14) read what v0.1.16 read, 15 to 17 mA, and not 25. *31 December,
  ticked on what could be had: the unit's check-in interval is set to 15 minutes since
  about 10:27 UTC, so no hour has one wake in it. 12:41:42 to 13:41:31 UTC: 17.83 mAh in
  3 582 s, **17.9 mA**, with four wakes, one of them the claim that fails and its boot
  that puts the modem down. 10:36:44 to 12:41:42 UTC: 37.98 mAh in 7 500 s, 18.2 mA, with
  eight or nine wakes and about five such failures. v0.1.18 read 25.3 mA with one wake
  an hour. So the modem is down between wakes again. An hour with one ordinary wake has
  not been read.*
- [ ] **The desk** (03): `stall unanswered` with the cable out, then the radio's totals
  over the hour after it: 15 to 17 mA and not 25. (`stall modem`, as this line first said,
  never reaches that boot: 03's first deviation.)
- [x] **The desk, before any other unit is updated** (01, its fourth item, and the one its
  session would not skip): **a download through the new loop.** *Seen on the unit in
  service instead, 31 December: the radio's v0.1.10, 433 kB, offered to it on v0.1.19
  (job 111990 on meshmaster.dk): taken 09:21:55 UTC, stored 09:23:14. Seventy-nine
  seconds with the manifest and its signature, so the modem does ring for the pieces of
  a long answer while earlier ones are read.* The host cannot say
  whether the modem rings for every piece of a long answer while earlier pieces are being
  read. If it does not, each 1500 bytes waits for the ask a second apart: about 45 s for a
  64 kB range where it took two or three, and an update takes several wakes. The update
  that brings this image onto a unit is downloaded by the image before it, so the first
  download through the new loop is the next offer after it.
- [ ] **The server** (02): a second heartbeat a second or two after the first is taken.
  Read in meshmaster.dk: the agents' limit is a count a minute for a token
  (`Hardening/RateLimiting.cs`), so it is one call more. Not seen on a unit.
- [ ] Pile 24's own list, as task 04 leaves it in `docs/bench.md` §36.

## Found on the board, 31 December (the unit in service, v0.1.19, its first three hours)

Read from the unit's own reports (jobs 111978/111979 at 09:15 UTC and 112099/112100 at
10:42) and from meshmaster.dk's jobs. Times UTC.

- **02 and 03 work on a board.** The apply's result was on the server in the minute of
  the switch. After a call that was not answered: `wake 54: its modem had been reset by
  its line; one boot more to put it down by a call - the library started and the
  take-down asked, in 3 s; then asleep for the 60 s left of 63`. Twice, and no loop.
- **01: the `observations` post has not failed since** (wakes 50 to 52: no failed call;
  the trial's wake 18 s where v0.1.18's were 44), and a download of 433 kB took 79 s.
- [ ] **[next, first] A receive is still not answered, now on the claim that hands work
  over: three times in three hours.** Wake 53 at 09:23:14 (the claim after an offer's
  result; the server leased the radio's apply, job 112000, and the unit never held it),
  wake 54 at 10:25:54 (the fourth claim of a wake of 1164 s; the hour's `status` and
  `telemetry` leased and not run) and, by the server's record only, the check-in of
  11:26:55 (the same two jobs of the next hour). Each time the wake lost every call
  after it, the `observations` batch with them.
- **The record 01 added says what it was not.** Wake 54:

  ```
  what the modem said in it (claim), on socket 6: 360 bytes sent, 0 receives answered "nothing buffered yet"
    +235 ms: a ring: the modem announced 1500 bytes
    +255 ms: a ring: the modem announced 215 bytes
    +275 ms: a ring: the modem announced 5 bytes
    +295 ms: the other end closed
    +379 ms (asked at +240 ms): a receive returned 1500 bytes
    +30390 ms (asked at +380 ms): a receive failed after 30010 ms: nothing answered, the library gave up on the command
      it asked for 220 bytes, with 220 announced and not yet read; the library's response held a receive's answer counting 220 bytes
  ```

  It asked for exactly what was announced, and **the library's response held the answer
  whole**. So the count did not move: **my reading in the README was wrong for this
  failure.** The modem's `+SQNSRECV` line and its 220 bytes arrived and were parsed; what
  never finished the command is the `OK` after them, lost in the library or never sent.
  The claim that worked beside it read 1500 and then 381 (rings of 1500, 376 and 5).
- **The cause, found the same day on the host with the library's own parser** (its
  `_getFreeBuffer` to `_parseRxData`, v1.5.0, lifted unedited into a harness and fed the
  modem's answer cut in 40 000 ways):
  - **`_parseRxData` loses the `OK` that ends a receive when a UART read ends between the
    CR and the LF that follow the payload.** The lone CR is appended, the buffer is taken
    for complete because a CRLF stands somewhere in it (the header's), and it is queued;
    the LF opens the next buffer, which the command task then sees as `\n\r\nOK` and not
    as `OK`. The response holds the answer, the command never finishes: the unit's record
    to the letter. About 1 cut in 21 at random.
  - **On the board the cut is not random.** The receive task reads one byte when nothing
    is buffered and then what has arrived (`_handleRxData`), and the driver hands bytes
    over in lumps of 120, so reads end at 120 k and 120 k + 1 from the answer's first
    byte. The fatal place is header + payload + 1. **A read of 100, 220, 340, 460, 580,
    700, 820 or 940 bytes (and 1059, 1179, 1299, 1419) loses its `OK` every time** when
    its answer starts on an empty line. 220 is the last read of the claim that hands over
    an hour's `status` and `telemetry`. **820 is the whole `observations` answer, 815 and
    5**: what failed since November whenever both pieces were in before a read for 1500.
    So task 01 did cure that one, for a reason other than the one I gave, and moved the
    fault to other lengths. (The lumps of 120 are read off the two lengths that fail, not
    off the driver.)
  - **Upstream mended it in 1.6.0** (#183, *stream received payloads straight into the
    caller's buffer*, with *Complete a CRLF that was split over two UART reads*). 1.6.1
    is the newest; this firmware pins 1.5.0.
  - **A patch of 1.5.0 that holds in the harness, 0 lost in 40 040 cuts a case:** upstream's
    five lines for the split CRLF, **and** a buffer taken for complete only when it *ends*
    in CRLF (where 1.5.0 asks whether a CRLF stands anywhere after its first two bytes).
    Either alone does not hold (3.2 % and 1.6 % lost).
- **On the units, 31 December:** the unit in service loses its hourly claim and a
  neighbour's exit node does those two jobs at their second attempt; the unit at the desk
  was handed its radio's apply four times (job 112143 on meshmaster.dk, 10:58 to 11:42)
  and held it never. A claim's answer of another length gets through: one more job
  waiting changes it.
- **The fix is pile 26's task 01** (written 31 December at his word): the patch above on
  the pinned 1.5.0, with the harness as a host test that fails before it. The library at
  1.6.1 is left for a sync of its own. Until then a receive whose bytes came
  could be given its answer (they are in the caller's buffer when the library gives up).
- Also seen: `agent calls` lists a claim that came back `http 200` among the calls *that
  did not come back 2xx* (wake 54, entry 3). Pile 26's task 04.
- **A job queued beside the apply does not change the claim** (tried 31 December on the
  unit at the desk, a state read, job 112216): it waits for the repeater the apply holds
  and is never handed over with it. The apply (job 112143) was handed over a fifth time
  at 11:57 UTC and not held.
- **The hourly claim, hour by hour on v0.1.19** (jobs of the unit's own repeater, slots
  made at 25 past, the unit checking in every 15 minutes; read 13:48 UTC): 10:25, not
  held, done by the neighbouring exit node; 11:25, three hand-overs (11:27 to 12:11),
  none held, **both jobs failed and that hour has no reading**; 12:25, not held at 12:26,
  run by the unit at 12:41:42; 13:25, not held at 13:26, run by the unit at 13:41:30.
  **The first hand-over after the slot failed four times of four.** A second one a
  quarter of an hour later got through twice of three. Not known what differs in its
  answer.

## Carried from pile 24, not in this pile

- [ ] **[later]** Whether the heartbeat rather than any 2xx ends a power-on's minutes.
- [ ] **[later]** A supply that comes and goes calls the server each time.
- [ ] **[later]** No `Connection: close`, and one connection for a whole wake.
- [ ] **[Thomas]** The library's maintainers: pile 24's four steps, and this pile's
  reading of a count that moves, once 01's record has said whether it holds.

## The run (30 December)

Started by Thomas in the evening of 30 December; *run complete* at 00:28:30 CET on the
31st: 01 merged 20:14, 02 at 21:23 (69 min), 03 at 23:30 (127), 04 at 00:28 (58). No
stop, no nudge. Pull requests #125 to #128. `main` green on the last merge (ci #326,
c60dbcd). `VERSION` 0.1.19, four lines in `release-notes/unreleased/`. The image grew
907 280 to 912 192 bytes over the pile; the heap at start is unchanged (*FITS, 15 636 to
spare*). **None of it has been on a board.**

## Review of 01 (31 December, from the report; the code was not read)

Every box ticked. The loop moved to `core/net/announced_reads.h` with no modem in it, so
the host runs the board's own code; the count is in `SocketRotation`, one atomic word.

- **"Fails on `main`" is shown and not run**: the host keeps v0.1.18's loop beside the
  new one and runs the same modelled modem under both. Accepted.
- **The modelled modem is the stricter of two rules** (any read asking for more than was
  announced when it arrived goes unanswered, but for a buffer that is and stays empty).
- **A download is 0.9 % slower in the model**, one hand-over of a ring a range, at half
  the commands. Accepted; the desk's download above is what matters.
- **The record's third figure says less than I hoped**, and the session is right: the
  library fills its response in only when the count and every byte behind it are in, so
  under my reading it holds nothing. **The first two figures decide:** a receive that
  asked for no more than was announced and still went unanswered means the reading was
  wrong.
- **A read answered *nothing held* takes the count down by what it thought was there.**
  Right: otherwise a wrong count would be asked for again for ever.
- A record kept by v0.1.18 still loads; an older image reading a new record stops at the
  new kind.
- [ ] **[later]** The older host tests still script v0.1.18's shape of record, and
  `docs/bench.md` §13's examples above the new item are of that shape.

## Review of 02 (31 December, from the report; the code was not read)

Every box ticked. A wake that owes a result runs the library's wake twice: a first pass
with room for a heartbeat only, the trial's steps, the post from the journal, then the
wake proper. **One heartbeat more, in that wake and no other.** Three of its five tests
fail on `main`'s backend.

- **Found by `verify`, and it would have bitten on meshmaster.dk:** with the post first,
  the claim named no job as held, and a server that had refused the result would hand the
  job straight back (an apply run twice). The job stays named for the rest of that wake.
- **One word in one assertion of p14-05's test** (*a result is owed*): deliverable 5.
- **Wider than the task:** a session's owed result goes first too.
- [ ] **[later]** A trial still waiting for the radio's HELLO when its heartbeat is
  answered posts its result a wake later than it could before (third call of the next
  wake). The unit in service's trials only waited for the heartbeat.

## Review of 03 (31 December, from the report; the code was not read)

Every box ticked but one, met in another form. The restart is taken by the sleep; two
bits cross it in the retained record; the boot is taken in `main` before the agent and
the wake cycle begin; its bound is 180 s with the chip's watchdog a minute behind.

- **`stall unanswered`, a fourth fault on purpose, is more than the task asked.** The
  session is right that `stall modem` never returns, so no line is pulsed and no such
  boot follows; my criterion could not be met as written, and §32's *by its reset line*
  was wrong. Accepted: without it the bench has no recipe for this path. Same rules as
  the other three (armed at the console, one wake, nothing at a cable).
- **A boot that is no wake from sleep and never started the library now starts it and
  asks**, in that same boot (`kStartAndAsk`), where it pulsed the line. Right.
- **The boot after two calls ended from outside stays the line.**
- **Forty wakes of a modem that never answers: forty restarts, forty sleeps.** No loop.
- [ ] **[later]** Nothing remembers across a sleep that the modem was left awake by the
  line (the two rows where the line is all there is): a wake the band or the backoff
  keeps from the modem leaves it awake another interval.
- [ ] **[bench]** What a GM02SP does when the chip restarts some hundred milliseconds
  after the pulse and the library's start pulses it again. Nothing here knows.

## Review of 04 (31 December, from the report; the code was not read)

Every box ticked. No `2114` left in documents, comments or tests (kept in pile 24's own
files, which are about it). `journal` reads an agent's entry; `reboots` and the report's
`restarts` say what the chip's watchdog was armed with; `docs/bench.md` §36.

- **One thing beyond words:** a base job that *failed* now decodes (five endings where
  `decode()` took four), and `resultNotTaken()` settles it as the others. Accepted.
- The watchdog's figure is the boot's (the longest bound and a minute), not the wake's.

## The pile's end

Four of four on `main`. Released as v0.1.19 on 31 December at Thomas's word. What stands
between it and the other units is the list at the top: the unit in service first, then a
download at the desk.
