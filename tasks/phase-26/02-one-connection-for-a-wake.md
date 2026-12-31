# 02 — One connection for a wake

**Depends on:** 01 (a kept connection has more reads on it, and each must be answered).
**Spec:** `components/core/net/http1.cpp` (`writeRequestHead` ~L100–122, the line `Connection: close`; `ResponseParser`, `done()` and `closed()`); `components/core/net/http_over_tls.cpp` (`request`, whose `finish` closes on every way out) and `core/net/http_over_tls.h`; `components/modem/walter_tls.cpp` (`open`, `close`, `receive`, the close the modem announces); `core/net/socket_rotation.h`, `core/net/announced_reads.h` (p25-01); `core/net/call_record.h`; `components/agent/modem_uplink.cpp` (`call`, `callJob`); `components/core/update/fetch.cpp` and `core/net/download.cpp` (a download's ranges); `spec/` for what each call to the server may be repeated; rail R25; `docs/cycle.md`.
**Size:** one session, a long one.
**Model:** claude-fable-5-2

## Goal

Every call to the server opens a connection of its own: the request says
`Connection: close`, and `finish` closes on every way out. An ordinary wake makes some five
calls (the configuration, the heartbeat, the settings, the claim, the observations) and
so as many TLS handshakes over LTE-M, some seconds each with the modem at its dearest; a
wake with a job makes more, and a download makes one for every 64 kB (433 kB in 79 s on
v0.1.19, seven of them). Each close is also a moment where the other end's
hang-up arrives beside a read, which is where two months of this firmware's lost
answers have been.

One connection for a wake's calls, opened at the first and closed before the sleep.

## Deliverables

1. **The request no longer asks for the close**, and the answer is read to the end its
   own framing gives (a length, or the last chunk), which the parser knows today. An
   answer with neither ends at the close, as today, and that connection is not kept.
2. **The connection is kept for the next call** to the same host, port and root, when
   the answer ended by its framing and did not itself say `Connection: close`. Another
   host, port or root closes the kept one first: one connection at a time, as today.
3. **A kept connection is not trusted.**
   - One the modem has said the other end closed is not used: a new one is opened, and
     that is no failure and no entry in the list of failed calls.
   - **A call on a kept connection that fails before a byte of its answer came is made
     once more on a new connection.** Once. For each kind of call the report argues from
     `spec/` why a second copy reaching the server is harmless, or names the kind for
     which it is not, and that kind is then not repeated.
   - After a byte of an answer, a failure is a failure as today.
   - A call on a new connection is never repeated here.
4. **Closed from this end**: before the sleep; before the restart of an apply; before a
   radio's update and a session (rail R25's steps), which keep the board away from the
   server for minutes; and when a call fails in any way.
5. **A download's ranges go over one connection**, by the same rules.
6. **What p25-01 counts stays right** on a connection with several answers on it:
   nothing announced for one answer is asked for in the next call's name, and a read
   left over when an answer ended is shown in the record, not swallowed.
7. **The record and the counters**: `calls` and the report say for each call whether it
   went over a connection opened for it or a kept one, and how many connections the wake
   opened. A call made again by the third point says so in one line.
8. **The bounds** of a wake and of each call are argued again in the report. None is
   raised without its reason there.
9. **`docs/cycle.md`**, and a bench item: the handshakes of an ordinary wake, counted in
   `calls`, before and after.

## Acceptance criteria

- [ ] No request carries `Connection: close` (the test's name).
- [ ] An ordinary wake's calls open one connection, however many they are (the test's name, on the modelled modem).
- [ ] An answer that says `Connection: close`, and one with no framing: the connection is not kept (two tests).
- [ ] A kept connection the modem said was closed: the next call opens a new one, with no failed call recorded (the test's name).
- [ ] A call on a kept connection that fails before a byte of its answer: made once more on a new connection, and not a third time (the test's name).
- [ ] A call that fails after a byte of its answer is not made again (the test's name).
- [ ] A download of seven ranges opens one connection, and with the connection lost in the middle goes on over a new one (two tests).
- [ ] The connection is closed before the sleep and before every step named in deliverable 4 (the tests' names). R25 holds.
- [ ] Every test of p25-01's loop still passes unchanged, and a new one holds deliverable 6.
- [ ] The report's table: each kind of call, whether it may be repeated, and where `spec/` says so.
- [ ] `tools\verify.ps1` green (rails, host tests, the QEMU boot). CI green.

## What only a board can show

Whether the server and the modem keep a connection open for the seconds between two
calls, and what the modem does with one the other end closed while nothing was asked.
From the unit at the desk: `calls` over three wakes, the connections opened in each,
and how long the wake was awake against the wakes before. I read them.

## Out of scope

Two connections at once. Pipelining. A connection kept across a sleep. HTTP/2. The
server. The library (01).
