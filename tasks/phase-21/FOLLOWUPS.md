# Phase 21 — follow-ups

Items for a later task of this phase are tagged with it. Only the reviewer ticks an item.

- [ ] **[later] One press and no typed device id**, the unit's four other conditions
  alone: with five-minute wakes the typed id is the one thing a person still comes back
  for.
- [ ] **[later] The radio's key set to a chosen one** from meshmaster.dk. Today it is
  `rak cli set prv.key …` at a cable, before or after the repeater has taken the first
  key.
- [ ] **[later] A radio installed at a cable never leaves the five minutes.** Task
  01's question is *a token and no golden image*, asked of the store; a radio flashed by
  cable or UF2 and never installed through the Walter leaves the slot empty for ever, so
  such a unit wakes every five minutes (about 100 mAh a day more, `docs/power.md`) until
  one install commits through the unit. The rule was chosen that way on purpose - no flag
  for a person to clear - and the off-button is the cap, but if a bench finds this case
  common, the honest fix is a console line that writes the golden record for a radio that
  is already installed.

## Review of 01 (23 December, from the report; the code was not read)

The pile ended at 16:26 CET (#111), every box ticked, no deviation. `VERSION` is 0.1.16.

- The rule is asked in `DutyCycle::decide()`, of the store. `status` says *next wake: 5
  min, band … (being built)*; the heartbeat's `nextCheckInS` is 300.
- **The wake claims again after `provisioned`.** What stopped it was the latch, not the
  room: a provision and a first install together may hold a wake 61 min 10 s at worst
  against a ceiling of 70; the bench of this morning took about 24.
- A day of five-minute wakes costs about 100 mAh more than a day of hourly ones, by the
  bench's own two readings.

- [ ] **[before a rollout] A unit whose store holds no golden image wakes every five
  minutes for good**, a radio installed at a cable or by UF2 among them (the report's
  last decision). The unit in service was installed and updated through its Walter; its
  Firmware tab on meshmaster.dk says whether it holds one. Looked at before 0.1.16 is
  applied to it.
- [ ] **[bench] The next unit built with nothing pressed on it**: whether the first
  install ran in the provision's own wake, and the wake's `awake`.
- [ ] **[by hand] The branch `task/p21-01-a-unit-being-built-wakes-every-five-minutes`**
  on origin, with phase 20's three and the revert's.
