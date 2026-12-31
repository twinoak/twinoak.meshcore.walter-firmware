# 04 — Small things, and records a board can make

**Depends on:** 01, 02 (it rewrites tests and documents they touch).
**Spec:** `tasks/phase-25/FOLLOWUPS.md` (*Review of 01*, *Review of 02*, *Found on the board*); `tasks/phase-25/reports/01.md`, deviation 5, and `reports/02.md`, its second deviation; `components/agent/firmware_jobs.cpp` (`postOwedResult`) and `agent_backend.cpp` (`run`, `beat`); `host_test/` (the fake's `not_yet_receives`, `receive_hangs_ms` and what uses them); `docs/bench.md` §13 and §36; `components/agent/modem_uplink.cpp` (the list `agent calls` prints).
**Size:** one session.
**Model:** claude-opus-5-6

## Goal

Four things the reviews of pile 25 left, none of which holds a unit back.

## Deliverables

1. **A result that becomes owed during a wake is posted in that wake.** Since p25-02 an
   owed result goes first, straight after a heartbeat-only pass. A trial still waiting
   for the radio's HELLO when its heartbeat is answered has nothing owed yet at that
   moment, and its result goes as the third call of the next wake: later than before
   p25-02. Once the trial has ended inside a wake, the result is posted in it, by the
   same door (`postOwedResult`), and exactly once: the test holds that no result is
   posted twice, in one wake or across two.
2. **The older host tests script records no board can make.** The fake's
   `not_yet_receives`, `receive_hangs_ms` and their friends do not go through p25-01's
   loop, so the records those tests compare are of v0.1.18's shape. They are moved onto
   the modelled modem; each holds what it held before, with the record a board on this
   firmware writes. A test that cannot be moved is named in the report with why. None is
   deleted to make the count come out.
3. **`docs/bench.md` §13**: its examples are records of today's shape, read out of the
   document by a test as §35's are.
4. **`agent calls` lists a call that came back `2xx` among those that did not** when its
   answer was read to a failure (wake 54, entry 3: a claim, `http 200`). The entry says
   which failure it was (the answer's body was not read to its end, and why), so that
   no line reads as a success filed under failures.
5. **The cause, where the documents guess.** `docs/bench.md` §36 and any other document
   under `docs/` that explains the unanswered receive by a close arriving beside a read,
   or by a count that moves: one paragraph with the cause as task 01 found it, the eight
   lengths, and which release mended it. `tasks/` of earlier piles are history and are
   not edited.

## Acceptance criteria

- [ ] A trial that ends after the heartbeat was answered: its result is on the server in that wake (the test's name), and the next wake posts none for it (the test's name).
- [ ] The unit in service's shape still holds: a trial that only waited for the heartbeat posts in that wake, with the calls in the order p25-02 gave them (the test's name, unchanged).
- [ ] No test uses `not_yet_receives` or `receive_hangs_ms` outside the modelled modem, or the report names each that does and why.
- [ ] The count of host tests is not lower than before the task; the report gives both.
- [ ] §13's examples are read by a test and are what the firmware prints.
- [ ] An entry of `agent calls` with a `2xx` status says what failed (the test's name).
- [ ] No document under `docs/` gives a cause for the unanswered receive other than task 01's (a search in the report).
- [ ] `tools\verify.ps1` green (rails, host tests, the QEMU boot). CI green.

## What only a board can show

Nothing new. The next trial on a unit whose radio is slow to say HELLO; I read the
job's page.

## Out of scope

The parser (01), the connection (02), the modem's ways down (03). `spec/`, which is the
design repository's. The server's wording of a failed call.
