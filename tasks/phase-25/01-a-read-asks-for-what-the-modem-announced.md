# 01 — A read asks for what the modem announced

**Depends on:** —
**Spec:** `components/modem/walter_tls.cpp` (`receive()` ~L212–292, `socketEvent()` ~L18–33, `noteRing()` ~L44) and `include/modem/walter_tls.h` (`kReceivePollMs` ~L124, `kSocketReceiveMax` ~L127); `components/core/include/core/net/socket_rotation.h` (the ring and close flags) and `call_record.h` (the record of a call); `components/agent/agent_backend.cpp` (the record's printer, ~L1036 on); the library, read only: `managed_components/dptechnics__walter-modem/src/proto/WalterSocket.cpp` (`socketReceive` ~L254) and `src/WalterModem.cpp` (`_expectingPayload` ~L1194, `_parseRxData` ~L1355–1380, `_eventProcessingTask` ~L1595, `+SQNSRING` ~L3217, `+SQNSRECV` ~L3242); `host_test/sim/modem_library.h`; `components/core/update/fetch.cpp` (a download reads through the same socket); `docs/bench.md` §13; `tasks/phase-15/` (tasks 02, 03, 05, 07: what was tried in November); this pile's README, *A reading of why that receive is not answered*.
**Size:** one session.
**Model:** claude-fable-5-2

## Goal

The `observations` post has ended in a receive that is not answered at nearly every wake
since November, and since v0.1.18 that ends the wake's asking. Every record of it is the
same: 815 bytes and 5 more reach the modem some 20 ms apart, one read for 1500 is out in
that window, and nothing comes back for thirty seconds.

`receive()` asks for up to 1500 bytes whatever the modem said it holds, and asks every
50 ms before anything has arrived. The library trusts the count in the modem's answer and
takes that many bytes as payload before it looks for the `OK`. The README has the reading:
a count that moves while the answer is made loses the `OK`. It is a reading. Sizing every
read by what the modem has announced is right either way, and the record this task adds
says at the next failure whether the reading held.

## Deliverables

1. **A read asks for the bytes announced and not yet read**, never more: the sum of the
   rings' lengths on this connection (`+SQNSRING: <id>,<n>`, which the ring mode this
   firmware asks for always carries) less what has been read, capped at the caller's room
   and at 1500. The count is kept with the connection, moves on the library's event task
   and is read on the caller's: the same care as the flags beside it.
2. **No read is asked before a ring.** The poll's blind asks go, and with them the
   `+CME ERROR: 4` every call collects today.
3. **With nothing announced**, two asks remain, for a ring the library dropped (its
   event queue is sent to without waiting): one **at once after the other end's close**,
   repeated until the modem says it holds nothing; and one when nothing has been
   announced and nothing closed for a second, a second apart at most. The figure is
   argued in the report.
4. **A read that returns other than what was asked** moves the count by what came and
   never below nothing.
5. **A failed receive's record says more**: how many bytes were asked for, how many were
   announced and unread at that moment, and what the library's response held when it
   gave up (its type, and the count if it had one). Printed by `agent calls` and in the
   report's `calls` section in the manner of the lines already there.
6. **A download is not slower**: `fetch.cpp`'s reads go through the same loop. The
   report gives the figure of the host's download test before and after.
7. **`docs/bench.md` §13** says what changed and what the unit in service is to show.

## Acceptance criteria

- [ ] On a connection where 815 and 5 bytes are announced 20 ms apart and the close follows, the reads asked are for 815 and for 5, and none is asked before the first ring (the test's name).
- [ ] With the host's modem made to leave unanswered any read that asks for more than it had announced when the read arrived, an `observations` post is answered and the door stays open (the test's name; the same test fails on `main` before this task).
- [ ] An answer of 1500, 368 and 5 bytes is read whole (the test's name).
- [ ] A ring that is never handed over, with the close: the answer is still read whole (the test's name).
- [ ] Nothing announced and no close: at most one ask a second, and the call ends at its own deadline with the door open and the line not pulsed (the test's name).
- [ ] A failed receive's record prints the three new figures (the test's name).
- [ ] The download tests pass unedited.
- [ ] `tools\verify.ps1` green (rails, host tests, the QEMU boot). CI green.

## What only a board can show

The unit in service, one wake after the update: `calls` in a report with the
`observations` post answered and its reads' sizes. I read it there.

## Out of scope

The library. `Connection: close`. What happens after a receive that is not answered
(tasks 02 and 03). meshmaster.dk.
