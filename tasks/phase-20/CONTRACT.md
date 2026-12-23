# The contract — a new radio's base and first image, by job

Agreed in words on 22 December 2026. This file is byte for byte the same in meshmaster.dk
(`tasks/phase-4.68/CONTRACT.md`) and in the Walter firmware (`tasks/phase-20/CONTRACT.md`).
Neither end changes its copy alone.

A fixture is the one line printed under its name, ended as the other fixtures of its directory
are. meshmaster.dk's copy under `tests/fixtures/contracts/` is the original; the Walter's waits
in `host_test/fixtures/contracts-ahead/` until the server's own file can be copied.

## 1 · `twinoak.fw.offer`, into a slot's base

`FirmwareOfferPayloadBase.json`

```
{"releaseId":7,"product":"twinoak-repeater-firmware","version":"0.3.0+abc1234","slot":0,"base":"/agent/v1/firmware/7","expectedSha256":"662a969ee40557c75cdb9dec10d91477a848282914cdae9a740f08d1a4372b0a","size":4096,"into":"base"}
```

- **`into` gains a third word, `base`.** The unit picks the manifest's image for this slot as
  it picks a candidate's, and of that image the one file whose `use` is `provision`. It
  stores it as the slot's base under the rules of `FIRMWARE-MANIFEST.md` §4a, exactly as a
  base pushed over the cable is stored.
- `expectedSha256` and `size` are that file's. The file is served by the routes a
  candidate's file is (`unit-protocol.md` §4).
- **Storing a base writes nothing to a radio**, so it is not refused for what the slot
  holds or runs. For the Walter's own product it is refused, as `scanner` is.
- The result is `FirmwareOfferResult.json` as it is; `imageId` names the image whose base
  it is. A stored offer moves the slot's base in the server's copy of the inventory and
  nothing else.
- The server asks it only of a unit whose heartbeat advertises `twinoak.fw.provision`.

## 2 · `twinoak.fw.state`, an empty slot and its base

`FirmwareSlotStateEmpty.json`

```
{"slot":0,"role":"repeater","board":"rak4630-single","band":"868","baseSha256":"662a969ee40557c75cdb9dec10d91477a848282914cdae9a740f08d1a4372b0a"}
```

- **Each slot gains `baseSha256`**: the SHA-256 of the base the unit holds for the slot, 64
  hex digits, lower case. Left out when it holds none.
- **An empty slot says its three words.** A slot with no golden image whose radio answers
  no HELLO says `role`, `board` and `band` all the same: the words the unit itself picks a
  candidate's image by (`repeater`, the slot's board, the band of its build). The server
  then picks the image the unit will.
- Nothing else of `FirmwareStateResult.json` or `FirmwareSlotState.json` moves.

## 3 · `twinoak.fw.provision`

Credential class none; the unit's own uplink only; nothing on the air; one attempt. A unit
advertises the type in every heartbeat, with or without a key, and the server hands a unit
with no key the jobs of its own types queued for the repeater it is the uplink of.

**A repeater with no key is named by 64 zeros** (added 23 December 2026, after the first job
of the first unit). A claim names its repeater by its public key, and the agent's library
begins no job, the unit's own types included, for a key that is not 64 hex characters. So
while the repeater has no key, the claim's `repeater.publicKey` is 64 zeros: in a claim and
nowhere else. The unit does nothing with it, and a heartbeat that reported such a key would
report no key.

`FirmwareProvisionPayload.json`

```
{"slot":0,"baseSha256":"662a969ee40557c75cdb9dec10d91477a848282914cdae9a740f08d1a4372b0a","radio":"0BADF00DDEADBEEF"}
```

`FirmwareProvisionPayloadCheck.json`

```
{"slot":0,"baseSha256":"662a969ee40557c75cdb9dec10d91477a848282914cdae9a740f08d1a4372b0a"}
```

| member | |
|---|---|
| `slot` | the radio's position; 0 today |
| `baseSha256` | the base this is about: the one the server offered into the slot |
| `radio` | **left out: a check.** The unit reads the radio and writes nothing. **Present:** the radio's device id as a person typed it on meshmaster.dk, 16 hex digits, read without regard to case. The unit gives the radio the base when, and only when, the five conditions hold |

**The five conditions.** The unit asks them itself, in this order, of what it finds. What
the server knows is a courtesy and decides nothing. The first column is the word `refusal`
says when the condition does not hold.

| `refusal` | the condition |
|---|---|
| `golden` | the unit's store holds no golden image for the slot: this unit has never installed this radio |
| `answers` | nothing answers a HELLO on the slot's link in this wake |
| `closed` | the access port is open at attach, so the chip is read before it is named. A closed port is the cable's: a job never carries `locked` or `locked:<key16>` |
| `held` | the chip does not hold this base already. One that does is left as it is: it needs an image, not a base |
| `radio` | `radio` is this chip's device id |

**The debug port is not opened at all** where `golden` or `answers` refuses: a radio in
service is never touched by this job, and that holds for a check too.

`FirmwareProvisionResult.json`

```
{"outcome":"provisioned","slot":0,"deviceId":"0BADF00DDEADBEEF","variant":"AAF0","port":"open","answers":false,"golden":false,"baseSha256":"662a969ee40557c75cdb9dec10d91477a848282914cdae9a740f08d1a4372b0a","holdsBase":false,"refusal":"","reason":"every field of the shape, so a parser meets each","step":7,"erased":true,"ms":41250}
```

| `outcome` | |
|---|---|
| `checked` | a check: nothing was written. `refusal` is what a provision would be refused with now, and empty when it would run |
| `provisioned` | the seven steps of the Walter's S-5a ended: the radio holds the base and awaits its first image |
| `held` | the chip held this base already; nothing was written |
| `refused` | nothing was written; `refusal` and `reason` say why |
| `failed` | a step did not end: `step` is the last that did, `erased` whether the chip was erased. What is left is the cable's |

| member | |
|---|---|
| `deviceId` | 16 hex digits, upper case; empty when the chip was not read |
| `variant` | the chip's variant as it reads, four characters; empty when not read |
| `port` | `open`, `closed` or `unread` |
| `answers` | whether a HELLO was answered in this wake |
| `golden` | whether the store holds a golden image for the slot |
| `baseSha256` | the base the unit holds for the slot; empty when none |
| `holdsBase` | whether the chip holds that base already; false when the chip was not read |
| `refusal` | empty, one of the five words above, or: `no-base` (the store holds none), `other-base` (it holds another file than the payload names), `base-refused` (the stored base fails its rules again), `battery` (a reading that is low or falling; no reading at all refuses nothing), `busy` (an update, the supervisor or another slot holds the radio), `not-nrf52840`, `variant` (not in the unit's table), `swd` (the debug port did not answer) |
| `reason` | the unit's own sentence, at most 120 characters |
| `step` | 0 to 7: the last of S-5a's steps that ended |
| `erased` | whether the chip's erase was written in this job |
| `ms` | how long the job's work took |

The envelope's outcome is `ok` for `checked`, `provisioned` and `held`, and `failed` for the
other two. The unit extends the job's lease while it works, as an apply does, and posts no
progress.

## 4 · `twinoak.fw.apply`, a first install with no reading

A first install (`FirmwareApplyPayload.json`'s `firstInstall`) is not refused for a battery
nobody can read: a radio with no application has no gauge. A reading that is low or falling
refuses it as before. Nothing of the payload or of the result moves.

## 5 · The key afterwards

The first heartbeat after a first install commits carries `companionPublicKey`, as every
heartbeat of a unit with an identity does. meshmaster.dk gives that key to the repeater the
unit is the uplink of when that repeater has none (its decision D-62).
