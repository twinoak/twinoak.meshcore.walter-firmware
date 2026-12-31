# 01 — The library's parser keeps the OK

**Depends on:** —
**Spec:** `managed_components/dptechnics__walter-modem/src/WalterModem.cpp` at 1.5.0 (`_parseRxData` ~L1355–1446; `_getCRLFPosition`; `_checkPayloadComplete` ~L1150; `_expectingPayload` ~L1194; the receive task `_handleRxData` ~L1478–1512); `components/modem/idf_component.yml`, `components/modem/CMakeLists.txt`, `dependencies.lock`; `tools/check_rails.py` (R26, and every place that names `managed_components`); `docs/upstream.md`; `tasks/phase-25/FOLLOWUPS.md`, *Found on the board, 31 December*; `tasks/phase-26/harness/` (the harness as the reviewer ran it, and its README). Upstream's 1.6.0, its pull request 183, is for reading.
**Size:** one session.
**Model:** claude-fable-5-2

## Goal

A receive whose bytes all came is given up after thirty seconds, because the library's
parser hands the command task `\n\r\nOK` where it should hand it `OK`. It happens when a
read of the UART ends between the CR and the LF that follow a payload, and on the board
that is every read of 100, 220, 340, 460, 580, 700, 820 or 940 bytes (README, *What was
found*). The unit at the desk cannot be handed its radio's update; the unit in service
has not run an hour's `status` and `telemetry` itself since v0.1.19.

Two changes in `_parseRxData` cure it in the harness: 40 040 cuts a case, none lost.

```cpp
// 1. where the loop looks for the next CR or LF in what was just read:
if(_parserData.buf && _parserData.buf->size > 0 &&
   _parserData.buf->data[_parserData.buf->size - 1] == '\r' && message[0] == '\n') {
  /* Complete a CRLF that was split over two UART reads (upstream 1.6.0, #183) */
  message_len = 1;
} else if(_getCRLFPosition(message, rx_remaining, false, &crlfPos)) {

// 2. where a buffer is judged complete: only when it ENDS in CRLF, where today a CRLF
//    anywhere after its first two bytes will do:
if(_parserData.buf && _parserData.buf->size > 2 &&
   _parserData.buf->data[_parserData.buf->size - 2] == '\r' &&
   _parserData.buf->data[_parserData.buf->size - 1] == '\n') {
```

The first alone (upstream's lines) still loses 3.2 % of random cuts on 1.5.0; the second
alone 1.6 %.

## Deliverables

1. **A host test on the library's own source.** It is built from the file the board
   builds, so a change to that file is a change to what is tested; no second copy of the
   parser lives in the repository. `harness/README.md` says how the reviewer's was made
   (the functions lifted by line behind a small mock) and what bit it: a `size_t` of 64
   bits. It runs under `tools\verify.ps1` with the other host tests.
2. **What it holds:** for the answers this firmware asks the modem for (the list is the
   door's, `modem/walter_door.h`), **what reaches the command task does not depend on
   where the reads were cut.** Its cases:
   - the record of 31 December: rings of 1500, 215 and 5, the close, a read of 1500 and
     a read of 220;
   - **the board's rhythm**, reads ending at 120 k and 120 k + 1 bytes, for every read
     length from 1 to 1500;
   - **one forced cut at every position**, for the eight lengths above and their
     neighbours on both sides;
   - cuts by a seeded generator, the seed in the test's output;
   - both ways the modem may end a payload (`\r\n\r\nOK\r\n` and `\r\nOK\r\n`), since the
     record does not say which;
   - what stands beside a receive on the wire: `+SQNSRING` and `+SQNSH` before, between
     and after; a send's prompt; `ERROR` and `+CME ERROR`; an answer with no payload.
   Where 1.5.0 cannot meet the sentence in bold for a response this firmware never asks
   for, the test names it as not held and the report says so. It is not quietly left out.
3. **The patch**: the two changes above and nothing else of the library. If the test
   shows a third is needed, it is as small, and the report argues it from a failing case.
4. **How the patched library is carried**, chosen by the session and argued in the
   report. What it must give:
   - a clean clone, CI and the release workflow all build the patched source, with no
     step by hand and nothing fetched that could differ from one build to the next;
   - **a check that what is built is upstream's 1.5.0 and this patch and nothing else**,
     run by `tools\verify.ps1`: every other file as the registry's 1.5.0 has it (its
     hash is in `dependencies.lock` today), the one file differing by the patch, which
     is a file in the repository a person can read;
   - R26 and every other rail hold where the library now lives. None is weakened.
   - **The library's licence** (five clauses, DPTechnics) allows its source to be passed
     on changed, with its notice kept, for use with a Walter board. The notice stays with
     the source, and `README.md` says that this one directory is under that licence and
     not this repository's. Read the licence before choosing; if the way chosen needs
     something it does not allow, stop and say so.
5. **`docs/upstream.md`**: what is patched and why, in a paragraph, and how it is
   dropped: the day the pin moves to 1.6.0 or later the patch goes and the test stays.

## Acceptance criteria

- [ ] The test fails on the library as it is pinned today, and the report quotes that run with what it lost (run with the patch taken out, not argued).
- [ ] With the patch no case of the test loses or changes a line (the tests' names).
- [ ] A read of each of 100, 220, 340, 460, 580, 700, 820 and 940 bytes in the board's rhythm is a case with its name.
- [ ] What is built is upstream's 1.5.0 and the patch and nothing else (the check's name); the report shows the check failing with one byte changed elsewhere in the library.
- [ ] A clean clone builds with no step by hand; the report shows from the build's own output which source the modem component was built from, for the local build and for CI's, and says from the release workflow's own steps why its build takes the same.
- [ ] No rail is weakened or removed; R26 holds where the library lives.
- [ ] The image still fits (R22) and starts in QEMU.
- [ ] `tools\verify.ps1` green (rails, host tests, the QEMU boot). CI green.

## What only a board can show

That 120 is the board's number. The unit at the desk, after the update: a claim that
hands over a radio's apply is held; on the unit in service an hour's `status` and
`telemetry` are run by the unit itself; `calls` in a report shows no receive unanswered.
I read them.

## Out of scope

The library at 1.6.0 or later. The receive loop of p25-01, which stays as it is. Giving
a receive that was given up the bytes that came. The library's hang of pile 24. Any
other change to the library, however right. meshmaster.dk.
