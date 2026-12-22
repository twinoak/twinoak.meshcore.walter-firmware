# 02 — A base by an offer

**Depends on:** —
**Spec:** [CONTRACT](CONTRACT.md) §1, §2 and §4; `components/agent/firmware_jobs.cpp` (`runOffer` ~L517, `into` and *the base by `rak provision`, never by a download* ~L547–583, the file stored already ~L618–640; `runApply` ~L963 with `firstInstall` ~L970 and the battery's band ~L1018; `writeStateResult` ~L1508 with a slot's three words ~L1527–1549 and the held images ~L1560); `components/core/update/fetch.cpp` (`Fetch::run` ~L163); `components/core/include/core/image/receive.h` (`use()` ~L167: a base is `Use::kProvision`), `store.h` (`Which` ~L109) and `components/core/image/receive.cpp` (the band a slot picks by, ~L51–61); `components/core/power/interval_policy.cpp` (what a band allows, ~L77–95 and ~L263) and `docs/power.md` (*The bands*); `components/core/include/core/provision/provision.h` (step 1, ~L11–17: an unknown battery is accepted, as `--first-install` accepts it); `spec/FIRMWARE-MANIFEST.md` §4a; `docs/console.md` (`fetch` ~L160, *The board's base*); `tools/walterctl.py` (`push --as base`); `host_test/fixtures/contracts-ahead/README.md`; meshmaster.dk's `docs/dev/unit-protocol.md` §4–§5, read only.
**Size:** one session.
**Model:** claude-opus-5

## Goal

A radio's base reaches a Walter one way today: `walterctl push --as base` over a cable.
An offer goes into the candidate or the scanner image and refuses the base by name. A
first install by job exists (`firstInstall`) and is refused on every new radio, because a
radio with no application reports no battery and the band `no-reading` allows no flash.
And a slot that holds nothing says nothing of what it is, so the server cannot pick an
image for it.

Thomas wants a new unit's radio given its firmware from meshmaster.dk (22 December; the
contract's five parts). This task is everything of that which writes nothing to a radio
that the firmware could not write before: the base arrives by an offer, an empty slot
says what it is, and a first install is not stopped by a gauge that cannot exist yet.
Task 03 is the base written to the radio.

## Deliverables

1. **An offer into the base** (contract §1). `into: "base"` fetches the manifest's
   `provision` file for the slot's image through the same receiving target and the same
   §4a rules as the cable's push, and stores it as the slot's base. Stored already by its
   hash: nothing is fetched. Refused for the Walter's own product. The comment that a base
   never comes by a download is rewritten.
2. **`fetch` on the console takes `base`** as it takes `candidate` and `scanner`, so a
   person at a cable needs no second tool either.
3. **The state says the base and the empty slot** (contract §2): `baseSha256` per slot,
   and for a slot with no golden image whose radio answers no HELLO the three words the
   unit picks by.
4. **A first install with no reading** (contract §4). In `runApply`, `firstInstall` with
   no battery reading at all is not refused by the band; a reading that is low or falling
   refuses it as it refuses the console's. An update that is not a first install is
   refused with no reading, as today. `docs/power.md`'s row for `no-reading` says the one
   exception.
5. **The two fixtures** in `host_test/fixtures/contracts-ahead/`, byte for byte the
   contract's: `FirmwareOfferPayloadBase.json`, `FirmwareSlotStateEmpty.json`, each read
   by a host test, each with its row in that directory's README.
6. **The documents in step:** `docs/update.md`, `docs/console.md`.

## Acceptance criteria

- [ ] An offer with `into: "base"` stores the release's `provision` file as the slot's base, checked as a pushed one is; a file that breaks a §4a rule is refused with that rule's words (the tests' names).
- [ ] The same offer twice fetches once (the test's name); for the Walter's own product it is refused (the test's name).
- [ ] `fetch <url> base` stores a base (the test's name).
- [ ] The state of a unit with a base and nothing else is `FirmwareSlotStateEmpty.json`'s shape, read from the fixture (the test's name); a slot with a golden image says what it said before, and `baseSha256` when it holds one.
- [ ] A first install by job with no reading runs; with a low reading it is refused; an ordinary update with no reading is refused (the three tests' names).
- [ ] `tools\verify.ps1` green (rails, host tests, the QEMU boot). CI green.

## What only a board can show

The unit on Thomas's desk after the release: an offer into the base from meshmaster.dk,
and `image list` naming the base with the release's hash. Thomas's; I read the job.

## Out of scope

Writing a base to a radio (03). The bands' other rules. `walterctl`. A release.
