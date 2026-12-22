# 01 — A token is enough

**Depends on:** —
**Spec:** `components/core/settings/keys.cpp` (the rule that a key is unset until a person sets it, ~L13–16; `server.url` ~L40; `server.token` ~L45; `wake.interval`'s default ~L57; `unit.name` ~L76) and `settings.cpp` (`applyUrl` ~L64); `components/core/console/console.cpp` (`server.url` ~L4447); `components/core/include/core/update/uplink_check.h` (a self-update's third condition); `components/agent/agent_probe.cpp` (`agent url`, `agent probe`); `docs/provisioning.md` (*Before the cable*, *The session* and *The agent's first call*: a host test, `host_test/core/console/test_provisioning_doc.cpp`); `docs/flashing.md` (*The Walter*, ~L17–42); `README.md` (*Flashing a Walter*, ~L232–250); `docs/console.md` (the keys, ~L210–240; a USB host, ~L45 and ~L1088–1100); `docs/cycle.md` (~L379: a boot with a USB host never runs the wake cycle); `spec/SYSTEM.md` §8 and S-6.
**Size:** one session.
**Model:** claude-opus-5

## Goal

Thomas, 22 December, with a new Walter on his desk: *"I think the things we need to do via
cable for provisioning should be minimized....so setting the token should be enough....
everything else should be default"*.

What the guide has a person type today: a name, the APN, the PIN, the server's URL, the
token. The server is always the same one. His SIMs need neither an APN nor a PIN. The
name is a label. That leaves the token, and this task makes it so: a Walter flashed with
a release and given its token checks in.

Three things were found on that desk and belong in the guide:

- the SIM has to be activated with its operator before anything else (his are NexCon's,
  at nexcon.io, and such a card needs neither an APN nor a PIN);
- `esptool` 4 spells the flash command with underscores and refused the guide's line,
  which is `esptool` 5's;
- with the cable in, nothing was sent to the server, and nothing said that this is how a
  bench session is.

## Deliverables

1. **`server.url` has a default, `https://meshmaster.dk`**, as `wake.interval` has
   `auto`. `get` shows it as the default, `set server.url` replaces it, `erase confirm`
   returns to it. With no token the agent makes no call, as today. The rule in `keys.cpp`
   that a half-provisioned unit must not look provisioned is rewritten for what is now
   true: the token is what provisions a unit.
2. **A self-update's third condition**, read in `core/update/uplink_check.h`: the host is now always
   configured. Say in the code and in `docs/update.md` what a unit with no token does,
   and hold it with a test.
3. **The first check-in needs nothing typed but the token.** Read what a unit does today
   when its cable goes after a bench session, and when its next wake cycle runs. What is
   required: a unit that has a token and has never been answered by its server heartbeats
   within ten minutes of the cable going, with nothing else typed. If that is so today, a
   host test holds it. If not, the smallest change that makes it so, for such a unit
   only. `set server.token` answers one more line: what happens when the cable goes, and
   that `agent wake` does it now.
4. **The guide.**
   - `docs/provisioning.md`: the session's needed line is `set server.token`; the name,
     the APN, the PIN and the URL are what may be set. The host test moves with it.
     *Before the cable* starts with the SIM: activated with its operator first, and the
     NexCon case in one sentence.
   - `docs/flashing.md`, *The Walter*, and `README.md`: the flash command in both
     spellings, `esptool` 5's (`write-flash --flash-mode dio --flash-size 16MB`) and
     `esptool` 4's (`write_flash --flash_mode dio --flash_size 16MB`), and which is which.
   - `docs/console.md`: the key's row, and what the boot says of a USB host, in step.

## Acceptance criteria

- [ ] A unit with nothing set says `server.url` is `https://meshmaster.dk` by default, in `get`, `status` and `agent url`; set and erased it behaves as deliverable 1 says (the tests' names).
- [ ] A unit with the default URL and no token makes no call (the test's name), and a self-update's trial does what deliverable 2 wrote down (the test's name).
- [ ] A unit with a token and no heartbeat yet heartbeats within ten minutes of its cable going, by the host's clock (the test's name; what was read and what was changed, in the report).
- [ ] `docs/provisioning.md`'s session is the host test's and passes; the guide says the SIM first, and both spellings of the flash command.
- [ ] `tools\verify.ps1` green (rails, host tests, the QEMU boot). CI green.

## What only a board can show

A Walter flashed with the release's factory file, `set server.token` typed and the cable
pulled: meshmaster.dk shows it *last seen* within ten minutes. Thomas's, with the unit on
his desk.

## Out of scope

A token that arrives any other way than the console. The unit's name from the server. An
APN or a PIN chosen by the firmware. A release.
