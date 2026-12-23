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
| `UnitReportPayload.json` | `twinoak.report`'s payload | meshmaster.dk's 216 | written here from `tasks/phase-13/01-what-the-unit-says.md`'s *The contract* |
| `UnitReportResult.json` | `twinoak.report`'s result | meshmaster.dk's 216 | the same |
| `FirmwareApplyProgress.json` | `twinoak.fw.apply`'s progress report — the journal as it is written | meshmaster.dk's 227 | written here from `tasks/phase-14/04-an-apply-keeps-its-lease.md`'s *The contract* |
| `FirmwareOfferPayloadScanner.json` | `twinoak.fw.offer`'s payload with `into` — the member that sends the release's scanner image into the scanner slot | meshmaster.dk's 235 | written here from `tasks/phase-16/02-an-offer-into-the-scanner-slot.md`'s *The contract* |
| `NoiseScopeSessionPayload.json` | `twinoak.noisescope.session`'s payload — the slot and one to six steps | meshmaster.dk's 236 | written here from `tasks/phase-16/04-a-session-is-a-job.md`'s *The contract* |
| `NoiseScopeSessionStep.json` | one step of that payload — a command and its seconds | meshmaster.dk's 236 | the same |
| `NoiseScopeLinesReply.json` | what a post of a scanner's lines is answered with — how many the server holds, and whether its room is used up | meshmaster.dk's 236 | the same |
| `NoiseScopeSessionResult.json` | the session's result — the outcome, the scanner's version, a row per step, the two counts, the journal, the refusal | meshmaster.dk's 236 | the same |
| `NoiseScopeStepResult.json` | one step's row of that result — how it ended, and what it handed to its posts | meshmaster.dk's 236 | the same |
| `NoiseScopeSessionResultRefused.json` | the session of 24 November as it should have reported — `refused` with `flash`, and a journal of five whole lines | meshmaster.dk's 260 | written here from `tasks/phase-18/06-a-refused-session-reports.md`'s *The contract*, which is task 260's own block |
| `FirmwareOfferPayloadBase.json` | `twinoak.fw.offer`'s payload with `into: base` — the word that sends a release's `provision` file into the slot's base | meshmaster.dk's 4.68 | written here from `tasks/phase-20/CONTRACT.md` §1, which is byte for byte the server's own copy of that contract |
| `FirmwareSlotStateEmpty.json` | `twinoak.fw.state`'s slot for a unit that holds a base and nothing else — the three words an empty slot says, and `baseSha256` | meshmaster.dk's 4.68 | written here from `tasks/phase-20/CONTRACT.md` §2, the same |
| `FirmwareProvisionPayload.json` | `twinoak.fw.provision`'s payload — the slot, the base it is about, and the device id a person typed on meshmaster.dk | meshmaster.dk's 4.68 | written here from `tasks/phase-20/CONTRACT.md` §3, the same |
| `FirmwareProvisionPayloadCheck.json` | the same payload without `radio` — a check: the unit reads the radio and writes nothing | meshmaster.dk's 4.68 | the same |
| `FirmwareProvisionResult.json` | `twinoak.fw.provision`'s result — every field of the shape, so a parser meets each | meshmaster.dk's 4.68 | the same |

`tasks/phase-13/FOLLOWUPS.md` carries the item that compares the first two byte for byte once task
216 is deployed, `tasks/phase-14/FOLLOWUPS.md` the same for the third once task 227 is, and
`tasks/phase-16/FOLLOWUPS.md` the same for the fourth once task 235 is and for the five of
`twinoak.noisescope.session` once task 236 is; each moves the files into the copied tree where
every other fixture is.

The five session files are **the task's own five lines**, read at run time:
`host_test/agent/test_a_session_is_a_job.cpp` collects every line of
`tasks/phase-16/04-a-session-is-a-job.md` that begins a JSON object and holds each file against
it, so a byte that drifts in either is a failing test. The sixth,
`NoiseScopeSessionResultRefused.json`, is held the same way against
`tasks/phase-18/06-a-refused-session-reports.md` by
`host_test/agent/test_a_refused_session_reports.cpp`, and that test also holds **what the firmware
writes** against it: the fixture is not a transcription of a shape, it is the result of the session
of 24 November.

The sixth is replaced by the server's own file - not merely compared with it - once
meshmaster.dk's task 260 is deployed, as the first line of this file asks of every file here.

The last five are **`tasks/phase-20/CONTRACT.md`'s own lines**, read at run time:
`host_test/agent/test_a_base_by_an_offer.cpp` collects every line of that file that begins a JSON
object and holds the first two against it, and holds *what the firmware writes* against
`FirmwareSlotStateEmpty.json` as well; `host_test/agent/test_the_radios_base_is_a_job.cpp` does
both for the three of `twinoak.fw.provision`. That contract file is byte for byte the same in
meshmaster.dk (`tasks/phase-4.68/CONTRACT.md`), so a byte that drifts in either end's copy is a
failing test here. `tasks/phase-20/FOLLOWUPS.md` carries the item that replaces all five with the
server's own files once its 4.68 is deployed.
