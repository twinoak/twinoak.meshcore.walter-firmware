# 03 — The radio's base is a job

**Depends on:** 02
**Spec:** [CONTRACT](CONTRACT.md) §3, the whole of it; `spec/SYSTEM.md` (S-5 and **S-5a**, ~L101–116; the table's row for provisioning, ~L201; ~L271); `components/core/include/core/provision/provision.h` (the seven steps ~L11–47, `Status` ~L117, `Result` ~L162, `check` and `run` ~L233–239) and `components/core/provision/provision.cpp`; `components/core/include/core/nrf52/provision_grant.h` (`grantFromTypedCommand` ~L45: the one maker of a grant) and `provision_door.h` (~L123); `components/core/console/console.cpp` (`rak provision`: the one place a parsed verb becomes a grant, ~L2036 and ~L2250); `tools/check_rails.py` (R3 ~L272–341, the door; R3b ~L351 and its line in the table ~L1448, the door's one caller); `components/agent/firmware_jobs.cpp` (`isType` ~L105–108: a claimed type is cut to 16 characters; `type()` ~L299; `run` ~L447; `extendLease` ~L426; how `runApply` raises the wake's bound, ~L1040–1046); `components/agent/identity.cpp` (the types a heartbeat advertises, ~L334–343) and `agent_backend.cpp` (`sayRadio`, ~L206–247); `docs/provisioning.md` (*A factory radio*: a host test, `host_test/core/provision/test_provision_console.cpp`); `docs/console.md` (*The radio's base*); `docs/flashing.md`; `host_test/fixtures/contracts-ahead/README.md`.
**Size:** one session, a long one.
**Model:** claude-opus-5

## Goal

S-5a, decided on 20 October: a radio that has never had our base gets it *from a person's
command, and from nothing else*, and the command is typed on the unit's console. It is
the one thing this firmware does that erases a radio whole.

Thomas, 22 December, asked whether that could be done from meshmaster.dk, was told what
would guard it — the unit refuses unless the radio has nothing to lose, a radio with an
identity stays the cable's, and the person types the device id the unit read — and
answered: *"Then the rest from within meshmaster.dk.... your suggested guardrails are
fine"*.

So S-5a gains a second way for the person's command to arrive: one job,
`twinoak.fw.provision`, carried out only under the contract's five conditions, which are
this firmware's own and are asked of what the unit finds, never of what the server says.

## Deliverables

1. **S-5a amended** in `spec/SYSTEM.md`, with the date and Thomas's words: the command is
   typed on the console, or given on meshmaster.dk for this unit and carried by the one
   job. The five conditions are written there as the contract has them. The table's row
   (*one door, opened by one console command*) and every other sentence that says *one
   caller* move with it.
2. **A grant a job can make**, beside `grantFromTypedCommand`: it makes the device-id
   kind and no other. `locked` and `locked:<key16>` cannot be expressed through it, by its
   type and not by a check at run time. Rail R3b holds the door to exactly two callers,
   named, and the job's maker to one place.
3. **The job**, to the contract:
   - a check (no `radio`) and a provision (with one), the five conditions asked in the
     contract's order;
   - **no debug port opened** where `golden` or `answers` refuses, held by a test that
     counts the simulated chip's transfers;
   - `held`: the base's words read back and compared before anything is written, by the
     compare step 6 already has, and a chip that holds them is left as it is;
   - no battery reading refuses nothing, a low or falling one refuses, as the console's;
   - every `prov::Status` mapped to one `refusal` word or to `failed`, in one table in the
     code, each row with a test;
   - the lease extended and the wake's bound raised for the job's longest run, with the
     arithmetic in the report.
4. **The type is advertised** in every heartbeat, with and without a key, and claimed
   whole: its first 16 characters are no other type's (a `static_assert` or a test).
5. **The unit's own record.** A provision by job leaves a journal line: that a job asked,
   its id, the device id, how it ended. The console's stays as it is.
6. **After it** the slot awaits its first install exactly as after the console's command:
   the supervisor leaves the radio alone, `status` says so, and the first install of
   task 02 is what ends it.
7. **The three fixtures** in `host_test/fixtures/contracts-ahead/`, byte for byte the
   contract's: `FirmwareProvisionPayload.json`, `FirmwareProvisionPayloadCheck.json`,
   `FirmwareProvisionResult.json`, each read by a host test, each with its README row.
8. **The guide:** `docs/provisioning.md`, *A factory radio*, says the second way in a few
   lines before the console's session; `docs/console.md` and `docs/flashing.md` in step.

## Acceptance criteria

- [ ] S-5a says both ways and the five conditions, dated, with Thomas's words; no sentence in `spec/` or `docs/` still says the console is the only caller.
- [ ] The job's grant cannot be made for `locked` or `locked:<key16>` (it does not compile, or the test's name); rail R3b names two callers and fails on a third (shown failing once, in the report).
- [ ] A check on a factory radio answers `checked` with the device id, the variant, `port: open`, and an empty `refusal`, and writes nothing (the test's name, the chip's writes counted).
- [ ] Each of the five conditions refuses with its own word (five tests' names); for `golden` and `answers` the simulated chip saw no transfer.
- [ ] A provision with the right device id ends `provisioned` with `step` 7 and the chip holding the base (the test's name); run again on that chip it ends `held` and writes nothing (the test's name).
- [ ] A failure after the erase ends `failed` with `erased: true` and the step (the test's name).
- [ ] The three fixtures are the contract's bytes and are read by tests (their names).
- [ ] No bound of a wake is passed, by arithmetic in the report.
- [ ] `tools\verify.ps1` green (rails, host tests, the QEMU boot). CI green.

## What only a board can show

The unit on Thomas's desk (*TwinOak Skovlund*), its radio as RAK shipped it: the check's
device id on meshmaster.dk, the id typed there, `provisioned`, and the first install
after it. Then `rak provision check` at a cable, for the record. Thomas's; I read the
jobs.

## Out of scope

A closed port by job, also after a job that failed half-way: the cable's. A provision
with no person behind it. The radio's own firmware. meshmaster.dk (its phase 4.68, read
only). A release.
