# 03 — A modem left awake is remembered

**Depends on:** — (it touches nothing of 01 and 02).
**Spec:** `components/core/include/core/uplink/modem_calls.h` (the table of ways down, ~L44–92; rows 2, 5 and 6); `core/cycle/modem_put_down.h`; `core/cycle/sleep.h` and `sleep.cpp` (step 4); `core/cycle/wake_cycle.h` (where the band and the backoff keep a wake from the modem); the retained record that crosses a sleep; `tasks/phase-25/reports/03.md`, *Not built, and why*; `docs/cycle.md`; `docs/bench.md` §35.
**Size:** half a session.
**Model:** claude-fable-5-2

## Goal

The reset line stops the modem talking and leaves it awake, about 8 mA for as long as
the unit sleeps (pile 25). Since p25-03 the line alone is left in two rows of the table:
the boot that only puts the modem down and was itself not answered (row 5), and the
boot that must not ask (row 6). Both go to sleep with the modem awake.

Nothing remembers it. The next wake's row is 2: *never started, and the sleep before
left the modem down*, and for this one wake that is false. A wake the battery's band or
the backoff keeps from the modem then leaves it awake for another interval, and the
next, on a unit that is being kept from the modem because it has little left.

## Deliverables

1. **One retained word: the modem was left awake by the line.** Set where rows 5 and 6
   go to sleep. Cleared by a take-down the modem answered, and by nothing else: not by a
   wake, not by a restart, not by a cable.
2. **A wake that finds it set and would not start the library starts it and asks the
   take-down**, whatever the band and the backoff say (`kStartAndAsk`), and calls no
   server for it. The table gains the row, with why; row 2's sentence becomes true
   again.
3. **A wake that starts the library anyway** takes the modem down by asking as every
   wake does, and that answer clears the word.
4. **If that take-down is not answered either**, the rows that exist decide (4, then
   5), and the word stays set. No loop: one boot more for one wake, as p25-03 built it,
   and the test of forty wakes of a modem that never answers still reads forty restarts
   and forty sleeps.
5. **Row 6 is not undone.** A boot that must not ask does not ask because of this word;
   the wake from its sleep does.
6. **Said once**: one line in the journal where the word is set, one where it is
   cleared, and `reboots`/the report show it while it is set.
7. **The energy is argued in the report**: what a start and a take-down cost a wake
   (four seconds in p25-03's own run) against 8 mA for an interval, at the longest
   interval and in the lowest band that still wakes.
8. **`docs/cycle.md`**, and `docs/bench.md` §35: what `stall unanswered` shows of it.

## Acceptance criteria

- [ ] Row 5 and row 6 each set the word (two tests).
- [ ] A wake kept from the modem by the band, with the word set: the library is started, the take-down asked, no server called, the word cleared (the test's name).
- [ ] The same with the word not set: the library is not started (the test's name; today's behaviour, held).
- [ ] A wake kept from the modem by the backoff: as the band's (the test's name).
- [ ] An ordinary wake with the word set clears it at its take-down (the test's name).
- [ ] The take-down not answered: the word stays set and there is no second restart (the test's name).
- [ ] A boot that must not ask asks nothing with the word set (the test's name).
- [ ] The word survives a restart and a sleep, and a power-on clears it (the test's name; a power-on starts the modem with the board).
- [ ] No bound of an ordinary wake moves.
- [ ] `tools\verify.ps1` green (rails, host tests, the QEMU boot). CI green.

## What only a board can show

What p25-03 left for the desk: the radio's totals over an hour after `stall unanswered`
with the cable out, and now also after one whose put-down boot was not answered. No
recipe makes the second today; if the session finds one that fits rail R27, it is a
fifth kind of the bench's fault and the report says so. If not, it is said and left.

## Out of scope

Holding the modem in reset through a sleep, or switching its supply. Why a call is not
answered (01). Retrying a take-down in the boot it failed in. meshmaster.dk.
