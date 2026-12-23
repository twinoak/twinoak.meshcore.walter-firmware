# Contract fixtures this end has and meshmaster.dk has not — yet

Every other shape this firmware sends or reads is held to **meshmaster.dk's own bytes**: the
copied contract fixtures under `host_test/agent-core/tests/fixtures/contracts/`, read at run time
and never transcribed (`tasks/README.md`, `docs/upstream.md`). That tree is a copy, checked byte
for byte against its `MANIFEST.txt` before anything is built, so a shape that does not exist on
the server yet cannot be put there.

This directory is where such a shape waits. A file here is **not meshmaster.dk's**: it is this
firmware's reading of a contract agreed in words, written as the two blocks of the task that
agreed it, and it must be replaced by the server's own file — not merely compared with it — as
soon as that file exists.

| file | the contract | whose task | until then |
|---|---|---|---|
| `FirmwareOfferPayloadBase.json` | `twinoak.fw.offer`'s payload with `into: base` — the word that sends a release's `provision` file into the slot's base | meshmaster.dk's 4.68 | written here from `tasks/phase-20/CONTRACT.md` §1, which is byte for byte the server's own copy of that contract |
| `FirmwareSlotStateEmpty.json` | `twinoak.fw.state`'s slot for a unit that holds a base and nothing else — the three words an empty slot says, and `baseSha256` | meshmaster.dk's 4.68 | written here from `tasks/phase-20/CONTRACT.md` §2, the same |
| `FirmwareProvisionPayload.json` | `twinoak.fw.provision`'s payload — the slot, the base it is about, and the device id a person typed on meshmaster.dk | meshmaster.dk's 4.68 | written here from `tasks/phase-20/CONTRACT.md` §3, the same |
| `FirmwareProvisionPayloadCheck.json` | the same payload without `radio` — a check: the unit reads the radio and writes nothing | meshmaster.dk's 4.68 | the same |
| `FirmwareProvisionResult.json` | `twinoak.fw.provision`'s result — every field of the shape, so a parser meets each | meshmaster.dk's 4.68 | the same |

## The ten that went

The sync pile's task 03 brought the copied set to `74ccc272` (meshmaster.dk's fixtures at
`d1fe99b`), and that set carries the server's own files for every shape of tasks 216, 227, 235,
236 and 260. All ten were compared byte for byte before they went:

- nine were **byte for byte what was waiting here** - `UnitReportPayload`, `UnitReportResult`,
  `FirmwareOfferPayloadScanner`, and the six of `twinoak.noisescope.session`. The tests read them
  from the copied tree now, and the two that hold a file against a task's own lines
  (`test_a_session_is_a_job.cpp`, `test_a_refused_session_reports.cpp`) hold **the server's file**
  against those lines, which is the stronger check this file asked for.
- `FirmwareApplyProgress.json` was the one difference, and it was not a disagreement: this end's
  file was the whole progress report (`data` and `note`), the server's is the `data` alone, with
  the bytes inside identical. `host_test/agent/test_an_apply_keeps_its_lease.cpp` holds the
  envelope to `ProgressReport.json` and the `data` to `FirmwareApplyProgress.json`, so both halves
  are the server's own.

The five that are left are **`tasks/phase-20/CONTRACT.md`'s own lines**, read at run time:
`host_test/agent/test_a_base_by_an_offer.cpp` collects every line of that file that begins a JSON
object and holds the first two against it, and holds *what the firmware writes* against
`FirmwareSlotStateEmpty.json` as well; `host_test/agent/test_the_radios_base_is_a_job.cpp` does
both for the three of `twinoak.fw.provision`. That contract file is byte for byte the same in
meshmaster.dk (`tasks/phase-4.68/CONTRACT.md`), so a byte that drifts in either end's copy is a
failing test here. `tasks/phase-20/FOLLOWUPS.md` carries the item that replaces all five with the
server's own files once its 4.68 is deployed.
