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
