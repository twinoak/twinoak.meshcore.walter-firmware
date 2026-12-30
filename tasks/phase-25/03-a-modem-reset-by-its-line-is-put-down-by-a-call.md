# 03 — A modem reset by its line is put down by a call

**Depends on:** — (it touches nothing of 01 and 02).
**Spec:** `components/core/include/core/uplink/modem_calls.h` (the rule and the table of ways down, ~L28–58; `WayDown`) and `core/uplink/modem_calls.cpp`; `components/modem/walter_uplink.cpp` (`takeDown()` ~L560–575, the start of the library ~L185–205) and `include/modem/walter_door.h`; `components/core/cycle/sleep.cpp` (step 4, ~L293), `modem_unanswered.cpp`, `wake_cycle.cpp` (the ten steps and the bound), `wake_guard.cpp`, `wake_counters.cpp`, `wake_watch.cpp`; `components/core/include/core/cycle/wake_reason.h` (`Wake`, ~L57–66) and `wake_reason.cpp` (what a boot is read as, and what crosses a sleep and a restart); `components/platform/pins.cpp` (the pulse, ~L62–100) and `chip_watchdog.cpp`; `components/core/uplink/call_in_hand.cpp` (a call's ceiling); `docs/cycle.md`, `docs/bench.md` §31; `tasks/phase-24/` task 01 and `reports/01.md` (*Read and not measured*), and `FOLLOWUPS.md`, *Found on the board, 30 December*.
**Size:** one session.
**Model:** claude-fable-5-2

## Goal

Task p24-01 puts the modem down by its reset line where it cannot be asked, and asks
nothing of it afterwards. Its report said of that: read, not measured. The unit in
service has measured it. Over an hour with one ordinary wake in it the unit drew 25.3 mA
on v0.1.18, whose wakes all end with the pulse, against 15.4 and 16.8 mA on v0.1.16 the
same morning: about 8 mA more for as long as the unit sleeps. The pulse restarts the
modem and leaves it awake.

The one take-down known to leave the modem asleep is the one every ordinary wake ends
with: the library asked for minimum functionality, and answered. After a call that was
not answered the library cannot be asked again in that boot. In the next boot it can.

## Deliverables

1. **A wake in which the line was pulsed ends in a restart, and the boot after it only
   puts the modem down.** The wake writes its record and its journal and tells the radio
   as it does today; then, instead of the long sleep, the board restarts. The boot that
   follows starts the library (which pulses the line itself and waits for the modem's
   start), asks the take-down through the door, and sleeps **what was left** of the
   sleep the wake before had decided, so the beat holds. It calls no server, runs no
   other step of a wake, and is no wake: the wake's number, the list of wakes and the
   counters a wake moves stay where they were. One line in the journal says it.
2. **Never twice.** One such boot for one wake, held in what crosses a restart. If its
   own take-down is not answered, the line is what is left, as today: pulsed once, said
   in the journal, and the sleep follows. A loop of restarts is impossible by
   construction and a test holds it.
3. **It is bounded and watched like any boot**: a bound of its own, argued in the report
   from the ceilings of the two calls it makes, with the second task and the chip's
   watchdog under it.
4. **The other ways down by the line** (`WayDown::kByLine`: the library never started in
   a boot that is not a wake from sleep; the boot after two calls ended from outside):
   each is looked at, and wherever the modem can be asked it is asked. The table in
   `modem_calls.h` is rewritten with every row and why. The line alone stays only where
   asking was tried in that boot and failed, or must not be tried.
5. **A cable changes nothing of it**: under a USB host and under `stay` the wake does
   not sleep, so there is no restart to take; the report says what the modem is left as.
6. **`docs/cycle.md`** and **`docs/bench.md` §31**: the second bench item becomes this
   one, with the figure to bring back.

## Acceptance criteria

- [ ] After a call that was not answered, the wake ends in a restart, and the next boot's calls into the library are the start and the take-down and nothing else (the test's name, by the door's own log).
- [ ] That boot sleeps what was left of the sleep before it, to the second (the test's name).
- [ ] The wake's number and the list of wakes are what they were before that boot (the test's name).
- [ ] A take-down not answered in that boot: no second restart, the line pulsed once, the sleep (the test's name).
- [ ] Every row of the table of ways down has a test with its name.
- [ ] `stall modem` at the bench ends as §35 says, with the one boot more, and §35 is corrected where it reads otherwise (the test that reads its lines out of the document).
- [ ] No bound of an ordinary wake moves.
- [ ] `tools\verify.ps1` green (rails, host tests, the QEMU boot). CI green.

## What only a board can show

The radio's totals over an hour that follows such a boot: what an ordinary hour reads,
15 to 17 mA on the unit in service, and not 25. With task 01 in the same image the unit
in service may never take this path, so it is the desk's to show, with `stall modem`
and the cable out. I read the totals.

## Out of scope

Why a call is not answered (task 01). The library. Holding the modem in reset through a
sleep, or switching its supply. meshmaster.dk.
