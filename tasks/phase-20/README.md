# Phase 20 — a token is enough

Written on 22 December. meshmaster.dk's half is its phase 4.68, to the same
[contract](CONTRACT.md). The two piles can run side by side.

**What was asked.** Thomas, 22 December, setting up a new unit at a cable: *"wouldn't it
be possible to provision it from meshmaster.dk?"*, and then: *"I think the things we need
to do via cable for provisioning should be minimized....so setting the token should be
enough.... everything else should be default.... Then the rest from within
meshmaster.dk.... your suggested guardrails are fine"*.

**What was found.**

- **Five things are typed at the cable today** and one is needed: the token. The server
  is always the same, his SIMs need neither an APN nor a PIN, the name is a label.
- **A base reaches a Walter by `walterctl` only.** An offer names the candidate or the
  scanner image and refuses the base.
- **A first install by job exists and cannot run on a new radio**: no application, so no
  battery reading, so the band `no-reading`, which allows no flash. The console's first
  install accepts an unknown battery.
- **An empty slot says nothing of what it is**, and the server picks an image by what a
  slot says.
- **A grant to erase a radio has one maker**, the console's typed command, and a rail
  holds the door to that one caller (S-5a, 20 October).
- **A unit with no key already advertises and claims its own job types.**

**What this pile builds.** 01: `server.url` has a default, the first check-in needs only
the token, and the guide says what the desk showed. 02: the base by an offer, an empty
slot that says what it is, a first install with no reading. 03: `twinoak.fw.provision`,
and S-5a amended for it.

**Chosen by me, his to change before the run:**

- **S-5a is amended, not replaced.** The console's command stays as it is. The job is a
  second way for a person's command to arrive, and it can do less: an open port only.
- **The five conditions are the unit's own**, asked of what it finds. Nothing the server
  says opens the door.
- **A radio in service is not touched**, not even read: no debug port is opened where a
  golden image is held or the radio answers.
- **A chip that already holds the base is left alone** (`held`), so a job run twice
  erases once.
- **The unit's name stays the console's**, and nothing here shortens the hour between two
  wakes of a unit with no reading. Reset wakes it.

## Order and dependencies

| # | Task | Depends on | What it leaves behind |
|---|---|---|---|
| 01 | [a-token-is-enough](01-a-token-is-enough.md) | — | `server.url` with a default; a unit with a token and nothing else that checks in within ten minutes of its cable going; the guide with the SIM first and both spellings of the flash command |
| 02 | [a-base-by-an-offer](02-a-base-by-an-offer.md) | — | an offer and a `fetch` into the base; `baseSha256` and an empty slot's three words in the state; a first install by job with no battery reading; two fixtures |
| 03 | [the-radios-base-is-a-job](03-the-radios-base-is-a-job.md) | 02 | S-5a with its second way; a grant a job can make for an open port only; `twinoak.fw.provision` under the five conditions; three fixtures; the rail holding two callers |

```powershell
.\tasks\run-all.ps1 -Phase '20'
```

**And the library, the same night** (Thomas, 22 December: *"add the 0.7.19 to the pile
for tonight"*): the sync pile's task 03, after this pile and not beside it, since both
change `components/agent/`.

```powershell
.\tasks\run-all.ps1 -Phase sync -From 03
```

## Before the run (Thomas)

- **`main` has to be green again.** #102 (agent-core v0.7.8) was merged on 22 December
  before its check had run, and `main` has not compiled since (ci #271). Its revert is
  pull request #106: the run starts when that is merged.
- The notes pull request of v0.1.14 is merged (#101).

## Models

- **Opus**: 01, 02, 03.

## Afterwards (Thomas)

- **Release**, import into meshmaster.dk, and meshmaster.dk's own release of its 4.68.
- **The unit on the desk** takes the new Walter image by cable (the factory file; its
  settings stay). The rest is meshmaster.dk's page: its 4.68 README has the walk.
- **The unit in service** takes it as any release. Nothing here changes what it does: its
  URL is set, its slot has a golden image.

## Follow-ups

Review findings go into [FOLLOWUPS.md](FOLLOWUPS.md).
