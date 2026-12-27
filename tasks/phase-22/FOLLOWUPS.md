# Phase 22 — follow-ups

Items for a later task of this phase are tagged with it. Only the reviewer ticks an item.

- [ ] **[bench] A week of check-ins at one minute of the hour**, read on meshmaster.dk.

## Review of 01 (24 December, from the report; the code was not read)

Landed as pull request #113, merge commit 631a6d1, after a stop on purpose (runbook §5).
The session built it, ran `tools\verify.ps1` green (eight steps, 840 s), opened the pull
request, saw its check green (ci #291, 34 min) and did not merge: two of the task's own
instructions did not hold beside its goal. **Both were the task's faults, which is to
say mine.** Thomas, 24 December, to *yes to both, merge it as it is*: *"Yes, merge
away"*. Merged from his browser with the ordinary button. The report's first lines still
say *Not merged*; they were true when written.

- **`nextCheckInS` equals the seconds slept** (the fourth box) could not be met beside the
  first: the heartbeat goes out before the wake is over. Built and kept: it says when the
  next wake is due, which is what meshmaster.dk's `docs/dev/unit-protocol.md` asks for
  (*seconds until you will be back*). The box stays unticked and is answered here.
- **"A lengthened sleep is not touched"** would have left a unit in `plenty` off the beat:
  it proposes fifteen minutes and the server answers its own hour, which reaches the unit
  as a lengthened sleep. That is the unit the task was written for. The second commit
  (`d4d7d4a`) puts the server's interval on the beat too. Kept.
- **What each other sleep does** is in the report's table and is as the task asked: by
  hand, shortened, a wait, a fault's doubling and a unit being built are counted from the
  wake's end as before.
- **Decisions taken without asking**, all sound: a wake begins where the chip's clock
  does; the timer's figure is taken again after the modem is down; to the nearest second;
  `cycle now` after a long session at the cable sleeps a minute; the journal's entry grew
  from 32 to 36 bytes in its slot of 64.
- **Six test files were edited** where they held a sleep or `nextCheckInS` to the whole
  interval. The rule changed, so that is expected; the three the task named as *unedited*
  are unedited.

- [x] Twenty-four wakes sixty minutes apart; a wake longer than its interval; by hand,
  shortened and doubled as they were; no bound moved; `tools\verify.ps1` and CI green.
- [ ] **[bench] The same week of check-ins as above.** The report's own caution: a boot's
  time before the clock starts and the timer's error still add to every interval, about
  half a second an hour, so the minute of the hour creeps by a minute and a half a week.
- [ ] **[next, meshmaster.dk] The five minutes of a unit being built are answered an
  hour.** Found by this session in both repositories' code, not seen on a unit: a proposal
  of 300 s is answered 3 600 under the server's default setting, and the unit then sleeps
  the hour. Phase 21's tests did not show it, their server accepting what is proposed.
  The server has to take a unit's shorter proposal while it is being built.
- [ ] **[later] `main`'s own run after the merge** (ci #292) was still in progress when
  this was written.
- [ ] **[later]** The branch `task/p22-01-a-wake-keeps-its-beat` is on origin still.
