# 01 — A unit being built wakes every five minutes

**Depends on:** — (phase 20 and the sync pile's 03 are on `main`).
**Spec:** `components/core/include/core/power/interval_policy.h` (the bands and their intervals, ~L89–112; `Inputs` ~L145; `Decision` ~L165) and `components/core/power/interval_policy.cpp` (`minutesFor` ~L60, `decide` ~L212, `wake.interval`'s override ~L270); `docs/power.md` (*The bands*); `docs/cycle.md` (the claims a band allows, and the words a wake's last claim ends with); `components/core/settings/keys.cpp` (`wake.interval`, 5 to 10080, ~L57; `server.token`); `components/agent/firmware_jobs.cpp` (`theRadioAfterAJob` ~L519 and its call at the end of a provision ~L3148; how `runApply` raises the wake's bound); `components/agent/identity.cpp` (the heartbeat's `nextCheckInS`); `docs/provisioning.md`, `docs/flashing.md`, `docs/bench.md` §18; `tasks/phase-20/FOLLOWUPS.md` (*the hour between two wakes*).
**Size:** one session.
**Model:** claude-opus-5

## Goal

On 23 December two new units were given their radios' base and first image from
meshmaster.dk (its exit nodes 14 and 15), with no cable after the token. It worked, and it
took three presses of the reset button on each: a unit whose radio has no application has
no battery reading, the band is `no-reading`, and that band sleeps an hour. So each thing
pressed on the page waited up to an hour for the unit, or for a hand.

Thomas, that day: *"i'd also like to change such that we don't need the reboots... when
powered on and while not fully provisioned, it pulls from meshmaster every 5min instead
of every hour"*. Asked whether that should stop after a day on a unit left half-built:
*"No need for a cap....it has an off-button, so it will not sit on the shelf turned on"*.

What was measured on those two units, for the arithmetic: *Prepare* (four jobs) ran in one
wake of about three minutes; the provision took 3 min 57 s; the first install 18 min 48 s.
The wake ended after each provision, with the first install queued seconds later and not
claimed.

## Deliverables

1. **The rule.** A unit that has a token and whose slot holds no golden image sleeps five
   minutes between wakes, for as long as that is so, with no cap. It is asked where the
   interval is chosen, of the store, not of a flag: the wake after the first install has
   committed sleeps by the battery again. What it does not override: a `wake.interval` a
   person set, and a band of `saving` or `critical` from a real reading.
2. **The heartbeat says it**: `nextCheckInS` is what the unit will sleep, so that
   meshmaster.dk's *expected back* and its health are right.
3. **The unit says why**: `status`, `wake` and the journal's line name the reason for the
   five minutes in a few words.
4. **The wake after a provision.** Read why it ends (`theRadioAfterAJob(false)`, *the
   radio is away*). A radio that has just been given its base is waiting for exactly what
   the next claim would bring. Where the wake's bound can hold a provision and a first
   install both, by arithmetic in the report, the wake claims once more after a job that
   ended `provisioned` or `held`. Where it cannot, nothing changes and the report says
   the arithmetic: the five minutes cover it.
5. **What it costs**, in the report and in `docs/power.md`: the charge of a day of
   five-minute wakes on this board, from the figures the documents already hold, and the
   sentence that the switch is how a half-built unit is put away.
6. **The guide in step**: `docs/provisioning.md` and `docs/flashing.md` no longer tell a
   person to press reset between the steps; `docs/bench.md` §18's items say five minutes.

## Acceptance criteria

- [ ] A unit with a token and no golden image decides five minutes in `no-reading` and in `plenty` and `normal`; with a golden image it decides what it decided before (the tests' names, the policy's existing cases unedited).
- [ ] A set `wake.interval` wins, and `saving` and `critical` keep their own intervals (the tests' names).
- [ ] A unit with no token sleeps as before (the test's name).
- [ ] The heartbeat's `nextCheckInS` is 300 in that state (the test's name); `status` and the journal say why (one line of each in the report).
- [ ] The wake after `provisioned`: either it claims again and the bound's arithmetic is in the report with the rail that holds it, or it ends as today and the report says which figure forbids it (the test's name either way).
- [ ] No other bound of a wake is passed, by arithmetic in the report.
- [ ] `tools\verify.ps1` green (rails, host tests, the QEMU boot). CI green.

## What only a board can show

The next unit built: flashed, its token set, the cable pulled, and nothing pressed on it
again. *Prepare*, the device id typed, the base and the first install each begin within
five minutes of the press on the page. Thomas's; I read the jobs' times.

## Out of scope

A cap on the five minutes. A unit in service, whose slot holds a golden image. The
interval of any band. meshmaster.dk (its phase 4.70, read only). A release.
