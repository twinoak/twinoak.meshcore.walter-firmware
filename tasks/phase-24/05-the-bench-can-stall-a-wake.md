# 05 — The bench can stall a wake on purpose

**Depends on:** 01, 02, 04.
**Spec:** this pile's `README.md`; task 01's door, task 02's second asker, task 04's watchdog; `components/core/console/commands.cpp` (the duty cycle's commands ~L237–251) and `console.cpp`; `components/core/cycle/wake_cycle.cpp` (where a step begins) and `main/main.cpp` (a wake with and without a host, ~L806–818); `components/interfaces/include/interfaces/retained.h` (what room there is: `docs/cycle.md` ~L390, *Where the 24 bytes came from*); `docs/console.md` (the table at ~L181); `docs/bench.md` (*How to read a step* ~L22, §12 *The modem*, §15 *Sleep*, §25 *What a wake was doing when it was ended*, *What to bring back*); `docs/field.md`.
**Size:** one session.
**Model:** claude-fable-5-2

## Goal

The bound on a wake was in this firmware from phase 3 and nobody ever saw it end a
blocked wake on a board, because nothing could block one on purpose. On 27 December a
real one did, and the bound was not placed to see it. Three things now stand between a
stuck wake and a flat battery (tasks 01, 02 and 04), and a unit goes up a mast only
after each has been **seen** to work on a board, with what it leaves in the journal
known beforehand.

## Deliverables

1. **`stall modem`, `stall main`, `stall all`, `stall off`, and `stall` alone** (which
   says what is armed), at the console and nowhere else. It arms **one** stall, for
   **the next wake that runs with no USB host on the port**. The stall is kept in
   retained memory, is **taken off before it stalls** so that the boot after is clean,
   and a power cut clears it.
   - `modem`: the next call through task 01's door does not return.
   - `main`: the main task blocks at the start of step 5, outside any modem call.
   - `all`: as `main`, and task 02's asking task is stopped too, so that only the chip's
     watchdog is left.
2. **Nothing but a person at a cable reaches it**: no job type, no answer of the
   server's, no setting, no line over the radio's link. Held by a test or a rail, and
   said in `docs/console.md`.
3. **`docs/bench.md`, a section of its own**, in the form the others have, with a
   checkbox a step:
   - each of the three stalls: what to type, then `sleep 60` and the cable out; how long
     until the unit is back (the call's ceiling; the bound; the bound and the watchdog's
     margin); and **the lines the journal, `wake` and `reboots` must show afterwards**,
     word for word, read by cable or by a report from meshmaster.dk;
   - that the unit sleeps again after each: the radio's own reading of the unit's load,
     with the figure a sleeping unit gives;
   - **a server that swallows a connection**: `server.url` set to an address that
     answers nothing (the documentation range 192.0.2.0/24 is routed nowhere; the step
     says what to use instead where an operator refuses it at once), one wake, and what
     task 01 must leave: the dial refused after twenty seconds, the modem reset by its
     line, the wake asleep. `server.url` put back is the step's last line;
   - the same step on a unit that still runs v0.1.17, marked as the bench's own choice:
     it is the reproduction the README's reading still lacks, and it ends with the reset
     button.
4. **`docs/console.md`** has the command, and `docs/field.md` says in one line that it
   exists and is not for a unit in service.

## Acceptance criteria

- [ ] Each stall, armed, stalls the next wake that has no host, once: the wake is ended by the layer it is for, with the words the bench section prints, and the wake after it is an ordinary one (the tests' names, one a stall).
- [ ] An armed stall does nothing while a USB host is on the port, and nothing to `cycle now` (the test's name).
- [ ] `stall off` takes it off; an emptied retained record has none (the tests' names).
- [ ] No job, no server answer and no link message arms one (the test's or the rail's name).
- [ ] The lines the bench section quotes are produced by the tests, not typed twice (the report says how they are held together).
- [ ] `tools\verify.ps1` green (rails, host tests, the QEMU boot). CI green.

## What only a board can show

All of it: the three stalls and the swallowed connection on a unit at the desk, each
read back with a report. I read them.

## Out of scope

A stall in CI. Anything on meshmaster.dk. A unit in service.
