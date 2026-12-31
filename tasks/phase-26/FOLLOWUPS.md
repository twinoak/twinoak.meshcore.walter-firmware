# Phase 26 — follow-ups

Review findings, by the reviewer. Only the reviewer ticks a box.

## What only a board can show

- [ ] **The unit at the desk** (01): a claim that hands over its radio's apply is held.
- [ ] **The unit in service** (01): an hour's `status` and `telemetry` run by the unit
  itself; `calls` in a report with no receive unanswered.
- [ ] **That 120 is the board's number** (01): read off two lengths, not off the driver.
- [ ] **Connections a wake** (02): `calls` over three wakes; the seconds awake against
  the wakes before.
- [ ] **An hour's load, against v0.1.19's**: 17.9 mA on 31 December with a check-in
  every 15 minutes and one failing claim an hour (pile 25's follow-ups). With 01 the
  failure and its boot are gone; with 02 each wake is shorter. Same interval, same unit.
- [ ] **`stall unanswered` at the desk** (03, and p25-03's own item).

## Carried, not in this pile

- [ ] **[later]** The library at 1.6.1, as a sync of its own; the patch of 01 goes with it.
- [ ] **[later]** Whether the heartbeat rather than any 2xx ends a power-on's minutes.
- [ ] **[later]** The agent library's next sync, after the exit nodes' firmware's next release.
- [ ] **[bench]** What a GM02SP does when the chip restarts some hundred milliseconds
  after the pulse and the library's start pulses it again.
