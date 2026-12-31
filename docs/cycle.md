# One wake

Task p3-05; `docs/ARCHITECTURE.md` §10 for where it sits, `docs/power.md` for the band and the
interval, `docs/supervisor.md` for the ladder, `docs/update.md` for the two update machines.
`spec/SYSTEM.md` S-7 and §8 are the two decisions this page rests on.

Everything built in phases 0 to 3 exists and is tested alone. This is **the order those things run
in**, what happens when one of them fails, and the two guarantees that make a unit on a mast
predictable: *nothing is skipped silently* and *nothing runs twice*.

**A unit on a mast runs one pass and sleeps.** A boot that finds no USB host runs the wake cycle;
a boot that finds one stays awake with the console, because this chip cannot wake from deep sleep
on a cable and a person who has plugged one in is here on purpose. `cycle now` and `cycle dry` at
the console are how that person sees what the mast does by itself (`docs/console.md`).

## The ten steps

| | Step | What it does | Needs | Up to |
|---:|---|---|---|---:|
| 1 | `why` | the wake's reason: the timer, the radio's line with §8's attention behind it, a spurious wake, a person, a power-up, a crash, a watchdog (`core/cycle/wake_reason.h`) | — | 11.3 s |
| 2 | `radio` | the supervisor's check, and its **ladder** when the radio really is silent (`core/supervisor/supervisor.h`) | — | 40 s, or 6 min for a climb |
| 3 | `resume` | what the journal says was in progress: the radio's update continues here; this firmware's own trial is noted and runs its conditions through the steps below | `radio` | 20 min |
| 4 | `state` | `STATUS`, `POWER_GET`, `ENV_GET`; the pending attention acknowledged and its reason kept | `radio` | 15 s |
| 5 | `band` | the interval policy with the fresh reading: what the rest of this wake may do (`core/power/interval_policy.h`) | — | 1 s |
| 6 | `uplink` | the modem, inside this wake's budget; the network's time (`core/uplink/policy.h`) | `band` | the budget |
| 7 | `clock` | the radio's clock from the network's time, when it is unset, restored, or out by more than a minute (`spec/LINK-PROTOCOL.md` §5.4) | `state`, `uplink` | 10 s |
| 8 | `backend` | one exchange over the seam, and the settings it asked for (`interfaces/backend.h`) | `uplink` | 67 min 25 s + 1 min |
| 9 | `update` | **at most one update step**, of one MCU (S-7); a fetch; the ladder when one was asked for | `band` | 20 min |
| 10 | `sleep` | task p3-04's one way out: the journal, `SLEEP_NOTICE`, the modem down, the pads held, deep sleep | — | 15 s |

### The dependency table is data

`core/cycle/wake_cycle.h`'s `kSteps` is the table above, as C++, and a host test walks it
(`host_test/core/cycle/test_wake_cycle.cpp`). So "the clock was not set because the uplink did not
come up" is a row and not a comment, and a step whose dependency failed is **skipped** — a
different word from *failed*, and a different letter.

Three rows carry the design and a change has to come through them:

- **step 10 needs nothing and has no least**: every wake ends in sleep. A wake that cannot sleep
  is a battery the repeater needed.
- **step 5 needs nothing**: "no reading at all" is its own band (`no-reading`), because a Walter
  whose radio has died is exactly the one that has to reach its uplink and say so.
- **step 2 succeeds whatever it finds.** A scanner, a silent radio and a radio mid-update are
  *named states of the wake*, not failures of the step that found them out (§9's four silences).

## What a wake record looks like

One compact line per wake, in the console's log and — when the wake has news — in the journal:

```
wake 1204 timer: radio healthy, band normal, steps yy-yyyy-ys, 9 s awake, next 60 min
```

`steps` is one letter per step, in the order of the table:

| | Means |
|---|---|
| `y` | **done**: it ran and did what it was for |
| `-` | **nothing to do**: it ran and there was nothing (no update journalled, no ask, no build) |
| `s` | **skipped: a precondition** — a step it needs did not succeed, or the band said no |
| `t` | **no time: the wake's budget** — it was not begun, deliberately, and never half-run |
| `r` | **refused**: it was asked for and this firmware would not (the band, S-7, a secret key) |
| `x` | **failed**: it was attempted and did not work |
| `.` | **not reached**: the pass ended before it |

### The Walter's own attention

A wake that has something of its **own** to report - not the radio's §8 attention, which prints as
`, attention <reason>` - ends the line with `, agent <letters>`:

```
wake 1205 timer: radio healthy, band normal, steps yy-yyyy-ys, 11 s awake, next 60 min, agent u
```

| | Means |
|---|---|
| `u` | **the server refused this unit's token (http 401): set server.token.** The agent library halts on it and nothing more is sent until a person types a new one, so without this the only trace would be a log line the next deep sleep forgets |
| `h` | **the agent asked for a restart for its health and did not get one.** `mm::IPlatform::rebootForHealth`, which this firmware answers by journalling and not restarting: the supervisor and the wake cycle own restarts. In one-wake mode the library never asks, so this letter is a door that should stay shut |

The letters are task p4-04's (`core/cycle/agent_attention.h`). The byte they come from is one of
the two the duty cycle's retained record kept spare, so a raise **survives a sleep**: it is read
at step 10, which is why a 401 at step 8 is in this wake's own record, and the record that carried
it clears it - one raise is reported once, and a condition that is still there raises it again.
Neither letter is one a step's outcome uses, because one line carries both fields. `status` says
the same thing in a sentence, and a restart the agent asked for is a journal entry
of its own (`journal`: *agent, the agent asked for a restart for its health and did not get one*).

**Nothing of it touches the radio.** No frame is sent, no ladder is climbed and the radio is not
woken: it is a byte, a letter and a line.

### How long the board was away (task p10-01)

The same retained record carries one more thing: **the seconds the last sleep asked its timer
for**, written by `endingInSleep()` as the last thing before the chip goes down and read by the
boot on the other side. It is there because of what `interfaces/clock.h` says — `esp_timer`
restarts at zero after a deep sleep — and because the agent's library has to be told how long a
board was away, or a wait the server asked for counts for nothing across it.

`core::cycle::WakeReason::timeAwayMs()` is the answer, and the rule is **never more than really
passed**:

| This wake | What it was away |
|---|---|
| the timer | the seconds the sleep asked for, **less ten per cent** — the deep-sleep timer runs on the internal RC oscillator the ESP32-S3's `RTC_SLOW_CLK` defaults to, which ESP-IDF calibrates against the crystal at every boot and for which Espressif publishes no tolerance ("the frequency stability of this clock source is affected by temperature fluctuations", `docs/en/api-reference/system/system_time.rst`). `core/cycle/wake_reason.h` cites all of it beside the figure |
| anything else | **the radio's** (task p14-06, below). Until that task: **0**, because the sleep had been cut short and nothing here knew how much of it had passed |

A figure too small owes a sliver of a wait for one more wake; a figure too large calls a server
back before the wait it asked for. So the discount is deliberate and the 0 was deliberate.

**The record grew by four bytes for it**, and a retained record of another size in the same slot is
not the same record (`interfaces/retained.h`). So the first boot of 0.1.3 reads none: for that one
wake the wake log, the band's hysteresis, the spurious count and the faults in a row all start
again, exactly as after a power cut, and the interval is the `unknown` band's hour. `wake` says
*the record did not survive*, and the wake after it is normal.

### The radio's uptime measures the other wakes (task p14-06)

The 0 above cost a unit an evening. On 13 November 2026 Thomas pressed *Wake it up* on
meshmaster.dk (job 28399); the unit's radio answered `ok` at 18:09:02 UTC and raised §8's
attention, reason 4; the board woke on the line — and sent nothing, because the wake before it had
ended in a failed call and a failed call leaves the agent's library a wait. The wait was owed
whole, because the time away was 0 for every wake but the timer's. Nothing came from the unit
until its own timer woke it.

**The radio never sleeps and counts its own seconds.** So its `uptime_s` (§5.2's `PING`) is the
one clock that runs through a Walter's sleep whatever ends it:

- the board reads it **after the agent's state has been saved and before `SLEEP_NOTICE`**, and
  writes it down with the radio's `boot_id` in the duty-cycle retained record;
- at a boot that is not a timer wake and has a reading, `core/cycle/duty_cycle.h`'s `begin()`
  sends one `HELLO` and one `PING` — **before the agent's state is restored**, which is why it is
  there and not at step 4 — and the two `uptime_s` are the two ends of the sleep;
- the span is believed **less one second** for the whole seconds at either end and **less
  500 ppm** for the radio's own clock, rounded up. 500 ppm is the nRF52840's LFRC in Nordic's
  product specification (*Clock control*: "32.768 kHz +/-500 ppm RC oscillator"), and the
  crystal is what a design fits "when better than +/- 500 ppm accuracy is required" — so it
  bounds whichever source the RAK4631 has, and this end does not have to know which.

**It is still 0** when there is no reading (a power cut, a first boot, a wake that never reached
its sleep, a radio that did not answer the sleep), when the radio answers nothing at the boot,
when its `boot_id` is not the one written down — it restarted too, so its seconds are not the
same seconds — or when its `uptime_s` is below the one written down. And **the reading belongs to
the state it was taken after**: the agent's `saveState()` voids it, because a wait is counted from
the moment the state was taken and a reading from before that would measure too much.

A timer wake keeps the timer's figure and asks the radio nothing, which is nearly every wake this
unit has. `agent state` says which of the three measured this boot, and `wake`'s list says it for
each wake that sent nothing for a wait.

**The record grew by eight bytes for it** — the `boot_id`, the `uptime_s` and the byte that says
whether there is a reading — so it is **128 bytes, which is `kRetainedRecordMax` exactly**. The
first boot of the release that carries it reads no record, for the reason the paragraph above
gives; and the next thing that has to cross a sleep needs a slot of its own.

### A wake a person asked for owes no wait (task p14-06)

The other half of that evening. §8's attention reason 4 is *a person asked for the Walter*, and a
wake that carries it **does not put the saved wait back at all** — whether the event woke the
board or step 4 found the reason still pending in `STATUS` (§8: "a pending attention stays visible
in `STATUS` until the Walter has made a request"). Somebody is at a screen waiting to hear from
the unit; a failed call of the wake before is not an answer to them.

It is the line task p14-05 drew for a trial boot, drawn again. Nothing else of the library's state
moves: the backoff, the run of failures, the halt on a 401, the counters and the accepted interval
are handed back as they were saved — so a unit that cannot reach its server still backs off, it
simply answers the person who asked. **The bound on how often is the radio's** (§8: at most one
new attention per reason per hour); this board adds none, because a second limit here would only
make a person press the button twice.

### A unit that is switched on owes no wait (task p24-03)

The fourth of them, after a trial boot, a boot that owes a result (both task p14-05) and
a wake a person asked for. A boot whose wake is **`power-on`** lays the saved wait aside, whatever
left it, and sends its heartbeat in that wake. A person switched it on, which is a person asking;
and nothing could measure the wait against the time it was off, because the sleep's timer did not
run and the radio was reset with it. On 29 December 2026 the unit in service was reset by its
module's button twice, and each time it brought its modem up, sent nothing — `a wait still owed,
49 s`, then `104 s`, `(the time away: nothing measured it)` — and slept a quarter of an hour.

**The module's reset button reads as a power-on** and is one for this rule. These are **not**, and
keep their wait: a restart that was asked for (`reboot`, the Walter's own update), a crash, a
brown-out and a watchdog, this firmware's own bound included. A board that restarts in a loop has a
reason of its own, and must not call the server at every turn of it.

The wait is taken out of the store at that boot and not only out of the wake, so a power-on whose
modem finds no network does not leave it for the wake after. `agent state` says `104 s of a wait was
laid aside: this Walter was switched on`. What follows when the call then fails is under *The sleep,
and when it is shortened*, below.

### What a wake did, and who was reached (task p10-02)

The seam's `Exchanged` has three values and they answered two questions at once, so *nothing to
do* meant both "it talked and there was nothing waiting" and "it never opened its mouth". The
journal read the first of those into the second and said **the backend was reached** about wakes
that sent nothing, which is what the morning of 8 November 2026 was read wrong from. The three
answers this firmware's words now tell apart are:

| | |
|---|---|
| **answered** | a heartbeat went out and the backend answered it. The only thing the journal says *the backend was reached* about, and the only thing `interfaces::wasAnswered()` is true for |
| **sent nothing** | the exchange worked and nothing went over it, **with the reason beside it** |
| **failed** | the exchange did not work. *the exchange failed* is the step's own outcome and the whole of the news; nothing is claimed about who was reached |

The reason is `interfaces::Reached`, a field of the answer rather than a fourth `Exchanged`: one
value more could not carry *why*, and the why is the point — and `Exchanged`'s three values are
what the wake cycle's rails turn on (S-7's one update step, the budget, a sleep a wait lengthens:
all of them test for *failed* and nothing else).

| | Means |
|---|---|
| `the backend answered` | a heartbeat came back |
| `a wait still owed` | a backoff or a `Retry-After` the agent's loop is still inside. The seconds left go with it |
| `no uplink` | there was no uplink to send it over |
| `the uplink's backoff` | the modem was not brought up at all this wake, because the uplink's own backoff said not to (`core/uplink/policy.h`, `mayTry()`). **Written by the wake cycle, never by the seam** — step 8 needs step 6, so a wake the backoff skipped reaches no backend to answer for it (task p13-02) |
| `a modem call was not answered` | a call into the modem's library was given up on by the library itself, in the uplink step or in a call of the backend's. The modem was reset by its line there and then and nothing more was asked of it in that boot; the wake then ends in one restart, and the boot after it puts the modem down by a call and sleeps (*A call that was not answered*, below). **Written by the wake cycle, never by the seam**, like the one above |
| `not configured` | this unit has no server to send it to — **what the null backend of this repository answers, every wake** |
| `halted on a 401` | the server refused this unit's token and a person has to act (`server.token`) |
| `nothing to send` | nothing was sent for a reason this seam has no word for |
| `it did not say` | the implementation said nothing, and **nothing may be claimed**: it is the zero of the field, so a backend that is silent about it is never credited with having reached anybody |

A wake that sent nothing ends its record line with `, nothing sent: <reason>` — *answered* and
*it did not say* print no clause, the first because it is the ordinary wake and the second because
a step that never ran has nothing to explain.

**Who answers, and when** (task p13-02). Step 8 is the seam's own word and is the last word. But
step 8 *needs* step 6, so a wake whose modem never came up never reaches a backend at all, and
until this task such a wake left `it did not say` exactly where a person was looking for a reason —
which was the whole of what 13 November's wake request left behind. **Step 6 answers for those
wakes**: `the uplink's backoff` when the backoff skipped the modem, `no uplink` for every other way
step 6 did not succeed (the band does not allow it, `saving`'s every-fourth-wake counter, the
sequence failed). One reading, written in one place, read by the record line, the journal entry and
`wake`'s list.

**What `wake` says.** The last-ten list used to give each wake's length and nothing else, and on
7 November 2026 three wakes of 40 s and four of 6 s were read first as wakes that skipped the
modem and then as a failed connection — `lte` said both readings were wrong. So each wake in that
list now carries three letters:

| | Means |
|---|---|
| `M` | the uplink came up (step 6 succeeded) |
| `S` | the server answered (step 8, and only an answered heartbeat) |
| `J` | a job of the backend's own ran inside the exchange |
| `-` | that one did not happen, in a wake that ran to its end and wrote down what it did |
| `?` | **not recorded**: a wake ended by a reset, a crash or the bound before step 10, or one written by a firmware older than this |

The three bits live in each entry of the duty cycle's retained record, beside the reason and the
duration, and each is written the moment it becomes true rather than at the end — so a wake that
does not come back still leaves what it had managed. **The record's size did not change for
them**: the two bytes they came from are the top half of a `lasted_s` that no wake ever filled (a
wake is bounded at five minutes, and `stay` holds one open for twelve hours at the most), so an
entry written by the build before this reads back with the right length and no claim about what it
did.

**And why a wake sent nothing** (task p13-02). `---` said that nothing was sent and stopped there,
and the one wake a person cares most about — the radio's line, inside a wait — left no other trace
anywhere: only a *timer* wake inside a wait is news for the journal. So each entry of the list now
ends with `; nothing sent: <reason>` in the same words the table above gives, and with the seconds
when the reason is a wait:

```
   2. attention  --- attention 5 (obs), detail 12; awake 12 s; nothing sent: a wait still owed, 30 s (the time away: the radio)
   3. timer      --- ; awake 6 s; nothing sent: the uplink's backoff
```

Since task p14-06 a wait that outlived a sleep also says **what measured that sleep** — *the
timer*, *the radio* or *nothing measured it* — because that is the first question a wait which
survived a quarter of an hour raises. It is two bits of the `did` byte, which had four free, and
neither of them is written with the `kDidSaid` bit: a wake nobody wrote down still reads `???`
for the three letters.

That is three bytes an entry — the reason and a 16-bit count of seconds — and the record **did**
have to grow for them: 100 bytes became 120, inside the 128 a retained slot holds. A record of
another size in the same slot is not the same record (`interfaces/retained.h`), so the first boot
of the release that carries this reads none: the wake log, the band's hysteresis, the spurious
count and the faults in a row all start again for that one wake, exactly as after a power cut, as
they did at task p10-01's growth. That is the rule working and not failing — the old bytes meant
something else.

### What is journalled, and what is not

**Not every wake.** The journal is 1024 entries of 64 bytes in one 64 KB partition and it exists
so that an *update* is never guessed at (`core/update/journal.h`: "it wraps without ever losing the
entries of the update in progress"). A unit checking in every quarter of an hour writes 96 records
a day, which would wrap the whole log in ten days and push every update and every incident out of
it — and would erase a sector every sixteen hours for the life of the unit. Task p3-04 refused to
journal every *sleep* with the same arithmetic.

So a wake with nothing to say is in the console's log and in retained storage; the journal gets a
line when the wake has **news**: a step failed, was refused or ran out of time; the band changed;
the ladder was climbed; this firmware was on trial; the radio's clock was set; an exchange
happened; an update step or a fetch happened; the wake was a crash or a watchdog; **or the wake
came round on its timer and still owed a wait**. After a week on a mast `journal` is then a page
of *what happened*, which is what the task asks it to be.

**Why a wait owed is news and the other silences are not** (task p10-02). Since task p10-01 a
sleep takes its own length off a wait and the sleep is lengthened to cover one the seam carried
out, so a *timer* wake that still owes means a sleep did not cover its hold — the failure of the
night of 8 November 2026, and it must leave a trace. It costs at most one entry per failed server
call: a hold under ninety per cent of the interval is spent whole by one sleep, and a longer one
costs a second wake and is then spent too. The very worst a night of them could cost is one entry
a wake — 48 at the quarter-hour interval, so even a night of nothing but these would take three
weeks to wrap the log. The others are left out each for its own reason: *not configured* is every
wake of an unprovisioned unit for ever (the log wrapped in ten days), *no uplink* is already news
through step 6's failure, *halted on a 401* raises the Walter's own attention which the record
carries, and a wake on the radio's line inside a hold is expected (p10-01 claims no part of such a
sleep on purpose).

The entry carries the reason and the seconds still owed — five bytes, which **cost nothing**: a
journal slot is 64 bytes whatever the payload holds. A payload of the older, 32-byte shape is
still decoded, and answers *it did not say* for the two fields it never held: a unit's journal is
the log of the firmware that wrote it, and an update may not blind it.

The record is written **before** the sleep, because a sleep does not return. A sleep that was then
refused writes its own entry after it (`core/cycle/sleep.h`), and the two together are the story.

### What the server is told about what woke this unit (task p13-02)

On 13 November 2026 a wake request reached a unit's radio, the radio answered *ok*, and the unit
did not check in. From meshmaster.dk there was no way to tell apart **the line never moved**, **the
line moved and nothing valid was on it** and **the unit woke and sent nothing** — and those three
are a radio fault, a wiring fault and a firmware fault. Everything above is in RTC memory, which
holds ten wakes and which a power cut takes.

So four running totals go out with every heartbeat - and a fifth since task p15-06 - in its
`errors` object, beside the library's own six and the `radioIdentityLost` of task p10-03:

| | |
|---|---|
| `wakesTimer` | the check-in: the sleep timer came round |
| `wakesRadio` | the radio's line, with a valid `EV_ATTENTION` inside §8's window — a wake somebody asked for |
| `wakesSpurious` | the radio's line, and nothing valid inside it |
| `wakesSilent` | a wake that **sent nothing**, whatever woke it: the reason it settled on is one of the *nothing was sent* ones above. *the backend answered* is not one, and neither is *it did not say* — which since this task means the exchange failed, and a wake that tried is not a silent one |
| `wakesMidway` | a wake that **did not reach sleep**: the bound ended it, it crashed, or the chip's own watchdog took it (task p15-06, below) |

A wake that is none of the first three — a person's cable, a power-on, a reset, a crash, a
watchdog — moves none of the first three: they count the three a server cannot see, and the
heartbeat's own record carries the total of all wakes; `wakesMidway` is about the wake *before*
and is counted whatever woke this one. The first three are counted at step 1, the fourth at step
10, the fifth at step 1 of the boot after the wake it is about, and they are kept in **one value
of the settings store**, `agent_wakes`, as hex (`core/cycle/wake_counters.h`) — the shape
`agent_state` has used since task p4-05, and for the same reason: RTC memory has no slot to spare
and a power cut takes it, and *how many times has this unit woken on its radio's line* is exactly
the question a person asks after the power came back.

The value is **version 2** since task p15-06 and the four of version 1 are still read, so a unit
updated into that release keeps months of counting and starts the fifth at 0; the older shape is
rewritten in the new one at the first save.

**What it costs the flash**: one value of the store a wake, 42 characters, **and only when one of
them moved**. meshmaster.dk's bound on the whole `errors` object is 4 000 characters of JSON
(`AgentLimits.Json`); twelve counters are a little over three hundred.

### What a wake was doing when it was ended (task p15-06)

In the night of 17 November 2026 this unit took the hourly `status` job of its own repeater at
01:29 UTC and again at 02:05. Both times it sent its heartbeat, claimed the job, and was never
heard again in that wake: five minutes later the bound on a wake ended it by reset, the next boot
read that as a watchdog, and the unit slept half an hour instead of a quarter. The job expired
unanswered and nothing was measured for over two hours. **What those two wakes were doing for five
minutes, nobody could say**: the journal had *woke by watchdog*, the list of ten had *it never
reached sleep*, and the log, the claimed job and the letters of the wake were in RAM.

So **one line, in RTC memory, written as the wake goes** (`core/cycle/wake_progress.h`): where
this wake is. It is not a log and not a trace — it is one record, overwritten, so that the one
wake that matters is the one that left it.

| | |
|---|---|
| the step | of the ten, written by the wake cycle as each is begun — so a wake ended between two steps names the one it had reached |
| what is out | a call to the server, by the name `agent calls` prints for it (`heartbeat`, `claim`, `observations`, `a result`, `a lease`, `progress`, `config`, `a download range`) |
| a job in hand | that a claimed job is being run and of which type, and **not** cleared by a call: a result posted inside a job still reads as that job |
| its requests | how many requests of the radio or the mesh the job in hand has made (`agent::LinkMeshCounters::requests`), saturating at 255 |
| waiting | that the modem or the link is being waited on, when this layer knows it |
| the seconds | the second of the wake it began at, and the second the record was last written in — so *for how long* has an answer |

Where each comes from, and all of it **without a line of the copied library changing**: the step
is `core/cycle/wake_cycle.cpp`'s `begin(Step)`; the call is `ModemUplink::call()`, the one place
every call to the server passes; the job and its requests are `mm::JobRunner::openJob()` and the
link's own counter, read by `AgentBackend::noteProgress()` from the **pump** — the function the
library runs at every idle wait, which this board wraps; and the link's wait is `LinkMesh::await()`.

**The boot after says it**, at step 1, where the wake's reason is already settled:

```
journal
   3. seq 1: the wake before did not reach sleep (watchdog)
       it was in: step 8 (backend), a `status` job, 1 request(s), 297 s in it
wake
   2. timer     ???; it never reached sleep (a reset, a crash or the bound)
       it was in: step 8 (backend), a `status` job, 1 request(s), 297 s in it
```

The phrase is on a line of its own because a journal line's or a list entry's own prefix and the
phrase together do not fit a 100-column terminal, and every line this firmware prints does. The
report's `wakes` section is `wake`, so it carries the line too, which is how a unit on a mast is
read.

**A wake the bench stalled on purpose says so** (task p24-05): `it was in: step 5 (band), stalled
on purpose by `stall main``, with the line a person typed and no seconds - a stalled main task
wrote nothing down after the stall. The same record carries, in two bits of its flags byte, **a
stall armed for the next wake that runs with no USB host**: the one thing in it that is carried
from a wake into the next, taken off by the stall itself before it stalls
(`core/cycle/stall.h`; [`console.md`](console.md), *A fault on purpose: `stall`*). RTC memory had
twelve bytes left and a slot of its own costs twelve before it holds anything, and the record is
as lasting as a stall has to be: a reset and a sleep leave it, a power cut takes it.

**And a wake ended inside a modem call says which call**, on a line of its own under this one
(task p24-02): the record above is written by the main task and so stops at the last thing that
task did, and a call into the modem's library that never returned is what a second task saw.

**A wake that reached no step leaves nothing.** A boot with a USB host on the port never runs the
wake cycle — a person is here and the console is the wake — and a bench session whose cable comes
out is ended by the bound by design. Those have no step in the record, so they get no line, no
journal entry and nothing counted; what the boot log says about them is `restarts`' business.

**Which is why the cable is the last step of provisioning a unit** ([`provisioning.md`](provisioning.md),
*After it*). Nothing of a bench session goes to the server: the boot says so in a line of its own
since task p20-01, and `agent wake` is the only way to send anything while a person is here. A
minute after the cable goes the grace period ends (`core/cycle/wake_guard.h`, `kUsbGraceMs`), the
bound ends that wake with a reset, and **the boot after it is the unit's first check-in** — a unit
with a token and nothing else typed is heard from within ten minutes of the cable going.

**Where the 24 bytes came from.** RTC SLOW memory is 8 192 bytes and the pinned modem component's
own `.rtc.data` is 6 996 of them, so a ninth retained slot of the usual 128 would not fit in what
was left. `interfaces/retained.h` gives each slot its own room since this task: the first seven
are 128 and byte for byte where they were — so the records of a unit in service survive — the
wake cycle's telemetry slot gives back the twelve bytes its record never used, and this one is 24.
The cost is one wake of the telemetry ring's readings at the first boot of the release, which is
the price every change of a retained record's shape has paid.

### The fifth total: wakes that did not reach sleep (task p15-06)

`wakesMidway` goes out with the four above, in the same `errors` object and at every heartbeat.
It is counted by the **boot after** — a wake ended by a reset counts nothing — from the one thing
that can tell it from a power cut, the record of where that wake was. `cycle now` at the console
is a second pass of the same boot and counts it once.

A wake the **second task** ended (task p24-02, *A wake ended from outside its own task* below) is
counted here by the same rule and no other: it left the same record of where it was, and the
boot after reads it the same way.

## The budget, and the things that may hold a wake open

`kWakeBudgetMs` is **two and a half minutes** and is what a wake may spend in all. Each step has
its own bound and its own *least*: a step is begun only when what is left of the budget is at
least its least, and its deadline is the sooner of its bound and what is left. A step that cannot
be begun is recorded as `t` — *no time* — with a reason a person can read.

The arithmetic: the uplink's registration wait is two minutes of it
(`core/uplink/policy.h`, `kRegistrationDeadlineMs` — the first number the bench changes), the rest
of a wake is seconds, and the **bound on a wake** (`core/cycle/wake_guard.h`) is five minutes — so
there is twice the budget of margin before the rail that resets a wake, which is what one
worst-case modem call that comes back late costs.

A few things are allowed to hold a wake open past the budget, each up to its own bound, and every
one of them **raises the bound on the wake** rather than removing it:

| | Why | Up to |
|---|---|---:|
| a climb | the ladder waits 30, 60 and 120 s between rungs, and **the state of a climb does not survive a sleep** — only its counts and a stop do. So a climb runs to its end inside its wake or starts again at rung 1 in the next one, and the caps are what keep that from becoming a loop | 6 min |
| an update **resumed from the journal** (steps 3 and 9) | "a flash may take several wakes' worth of time and is allowed to hold the wake open up to its own bound" (the task). A flash, a 20 s boot window and a three-minute proving period do not fit in five minutes | 20 min |
| an **apply** claimed from the server | the same machine, run to its end inside step 8 — and that end may be a **rollback**, which is the flash and the proof twice. The unit's own journal says a flash is 14 min 51 s, so a whole run is `core::update::kWholeRunMs` (task p14-04; 46 min 10 s since task p18-04 gave each pass the second boot window of a unit whose reset line does not reach its radio and task p18-05 the one second try at a flash that wrote nothing). At the thirty minutes this used to be, the bound fell in the middle of the second flash: no result could be posted and the lease was left to lapse | 46 min 10 s |
| a **provision** claimed from the server (task p20-03) | S-5a's seven steps are one call this end cannot interrupt — a compare pass, the erase, the write, a second compare, the pin reset and the bootloader — so the wake is held open for `agent::kProvisionBoundMs`, whose arithmetic over `docs/bench.md` §4a's figures is under three minutes and which is a bound and not a budget. The radio on the bench took 3 min 57 s. **And since task p21-01 a wake whose provision ended `provisioned` claims again**, so the first install may raise the bound after it: fifteen minutes of provision at the worst and 46 min 10 s of apply from there is 61 min 10 s, inside the seventy below | 10 min |
| a **session** of the radio as a scanner **taken up out of the journal** (step 3) | a session is only ever *begun* by a person or a job, and is **ended by the next wake** whatever ended the last one — a restart, a crash, this bound, a power cut (`docs/update.md`, *A session*). So step 3 may have the golden image's whole way back in hand, and, where the session was still in its steps, the twenty-minute ceiling before it. It is the number that set `kRaisedBoundMax`, and since task p18-04 it carries the wait for the watchdog a scanner leaves running - and since task p18-05 the one second try at a flash that wrote nothing, in each of its two passes | 67 min 25 s |
| a trial | this firmware proving itself (S-6) has to finish before the wake may sleep: a deep sleep during a trial is a rollback of the image being tried. Its loop also asks the backend seam for **one more heartbeat and nothing else** while the third condition is open (task p14-05, `interfaces::Beat`): step 8's one exchange is not enough to condemn an image on, and the implementation's own wait is what paces it | 6 min |
| a backend exchange | step 8's `exchange()` is given the longest machine's deadline, because a `twinoak.fw.*` job (task p4-05, §13) runs one of the update machines above *inside* it, and a `config.read` of a neighbour is eleven minutes of airtime-budgeted transactions. It is a minute longer than the longest of them, for the heartbeat and the claim that come first — and it is not only the guard's business: the library is given what is left to this deadline as its wake's **budget**, and a result made after that budget has run out is kept rather than posted (task p14-04). Since task p16-04 the longest is a **session** and not an apply, so the number is the session's and a minute: a real session is two flashes of a quarter of an hour, and a result kept for the next wake on a job leased an hour from the claim is a job the server fails while the radio is perfectly well. **And since task p16-06 that deadline is a ceiling and not a promise.** It was the better part of an hour while the bound on the wake was five minutes, so an exchange in a wake of the cycle's own was promised thirty-nine minutes and reset at five - which is what the two wakes of 17 November 2026 were. The two are worked out in one place now (`core/cycle/wake_room.h`): the deadline is this number or the most a wake may ever be raised to, whichever is sooner; **every call takes what is left of the sooner of it and the bound**, so no call is begun that the wake has no room to finish and the wake is never reset in the middle of one; and **the claim raises the bound to cover the leases it took on** - the latest of them, and a call for each result and the observations, never past the ceiling. A wake that claims nothing still keeps its five minutes | 68 min 25 s |

None of these numbers moved for task p19-01, which gave the debug port leave to **wait a WAIT
out** rather than give up after ten tries back to back: one flash may spend at most
`core::swd::kWaitBudgetMs`, 30 s, on that, and 30 s fits inside the room `kFlashWroteNothingMs`
and `kFlashWindowMs` already have over the scan and over the 14 min 51 s the unit measured
(`docs/update.md`, *A WAIT is waited out*). Every transfer that waits at all is one that would
have ended the flash before that task, so a flash that goes through costs exactly what it cost.

The time those take is **outside** the budget, because both machines are already bounded and
capped by their own rules — and because a wake that spent six minutes on a ladder must still be
able to reach its uplink and say so.

A raised bound is still a bound. A wake that overruns even the raised one is ended by a reset, the
journal carries the unfinished work, and `resume()` takes it up again at the next boot. That is
the whole reason the reset is safe (`docs/update.md`).

**The bound is asked from two places since task p24-02.** The main task asks it in its own loop,
and a second task asks the same question once a second by the same rule, with the bound as the
main task last raised it or put it back. A wake whose main task never comes round again is ended
at the same second as one whose main task does; *A wake ended from outside its own task*, further
down, is what each of the two can and cannot see. **And under both, since task p24-04, the chip's
own watchdog is armed at every one of these bounds and a minute** — raised and put back with the
bound, never fed — for a wake neither task ends (*Three layers*, further down).

### The bound covers what the wake took on (task p16-06)

In the night of 17 November 2026 this unit took the hourly `status` job of its own repeater at
01:29:53 UTC and was next heard at 01:34:56, as a new boot; the same at 02:05:24 and 02:10:28. The
job was leased four minutes, was taken at both wakes and answered at neither, and each reset was
read as a watchdog and followed by half an hour of sleep: over two hours with nothing measured, and
a job meshmaster.dk failed for want of an answer.

What those wakes were in is not known — task p15-06 is how the next one says. What is known is the
arithmetic: an exchange was promised the longest machine's deadline and the wake it was in was
bounded at five minutes. A job leased four fits inside that only when everything else in the wake
takes under one — the radio's question, the modem's attach, the heartbeat, the claim, a result's
call, and an observations call that stalls for the modem's thirty-second command timeout at nearly
every wake.

**One figure, in one place** (`core/cycle/wake_room.h`):

| | |
|---|---|
| the exchange's deadline | its own number (`kBackendBoundMs`), or the most a wake may ever be raised to (`kRaisedBoundMax`) if that is sooner. A **ceiling**: the library's wake budget comes off it, so a result a long job made is posted rather than kept |
| every call | what is left of the **sooner** of that deadline and the bound as it stands. Too little is no call, by the rule a call already had for the deadline (`kLeastCallMs`), and the transport is given the same figure — so a call is bounded by the wake it is in |
| a claim | the bound raised to the end of the **latest lease** among the jobs it took, and the calls that come after them: a result for each job and the observations, each at the modem's command timeout. Never past the ceiling. A wake that claims nothing keeps its five minutes |
| a lease the ceiling cannot cover | **cut**, to where the room for those calls begins. The copied library then ends the job `timeout` by its own rule and the result is posted, which is what the server is owed |

Nothing else moved. An apply still asks for `core::update::kWholeRunMs`, a session for
`update::kSessionBoundMs`, a climb for the ladder's own, and the console's `agent wake` raises the
bound for the length of the command and puts it back; `WakeGuard::allow()` only ever raises, so a
claim made inside one of those leaves it where it was. And the rail is untouched: a wake that hangs
past its bound, raised or not, is still ended by a reset, and the sleep after a reset is what it
was.

**What a wake says about it.** The wake's record and `wake`'s own lines carry *the bound was raised
to N s for 2 jobs* and, where one happened, *1 call(s) were not begun: the bound had no room to
finish one*. A call with no room is a reason for a journal entry; a bound that was merely raised is
not, because an ordinary claim of a leased job raises it at every wake that has a job.

### A wake claims until the battery says sleep (task p18-02)

A wake used to make **one** claim and run the two jobs it was handed, so a NoiseScope sample of six
steps and a report took five wakes — which is what 21 November 2026 at Bellevue cost. The rule for
this board is that it takes jobs until none are left or the battery says sleep, and the battery is
what says how many times it may ask:

| band | claims a wake may make | transactions it promises |
|---|---|---|
| `plenty` | 8 | `2 × the dearest job` |
| `normal` | 4 | half of it |
| `saving` | 1 | one real job's worth |
| no reading | 4 | the medium one |
| `critical` | none — the modem is not brought up at all | none |

**Both numbers are placeholders** and the bench sets them (`docs/bench.md` §17,
`components/agent/include/walter_agent/identity.h`): a worse band never promises more, which a
`static_assert` holds. The claim count is **not** sent to the server — it is this end's own bound —
and what the server is told is what the wake has left in transactions (the claim's
`transactionsLeft`) and nothing about how many times it may ask.

**The bound covers every claim, not only the first.** `coverTheLeases` runs at each one and raises
the bound from where the wake stands then, so a wake of three claims is three leases covered and is
never ended by the reset the bound exists for. And **a claim is not made at all** where the wake
could no longer be raised far enough to hold a job's lease and the calls after it
(`kRaisedBoundMax`, `WakeRoom::couldHold`): the wake ends its jobs there, which is *no room* and
not a failure — nothing goes out, nothing backs off, and the work is still the server's.

**Why the last claim was the last**, which is the one thing no number says. Seven words
(`interfaces::Claims`), in the journal's own line, in `agent wake` and in the `jobs` section of a
`twinoak.report`:

| | |
|---|---|
| `nothing waiting` | the server said nothing more waits — the ordinary end of a wake that did its work |
| `the band's number` | the battery's claims for this band are spent |
| `no room` | the wake could not be raised to cover another claim, its seconds at the server are gone, or a job was left to its lease for want of budget: a wake that could not pay for what it had does not take on more |
| `no transactions` | what is left of the band's airtime cap cannot hold a job at the cheapest price there is |
| `a result kept` | a result of the last claim did not fit the bytes a wake may post and is kept for the next one |
| `the radio is away` | a job took the radio away — an apply, a session, a power cycle — and it is not back by the supervisor's word. **A provision that ended `provisioned` is the one exception** (task p21-01): a radio that has just been given its base is waiting for exactly what the next claim would bring, so that wake claims once more and the first install can run in it. A provision that failed or was refused after the erase still ends the claiming, and the radio of such a wake really is away |
| `a claim failed` | the claim did not come back, and the server had spoken |
| `it did not say` | no claim was made at all, and then the claim step's own outcome is the answer |

**And what this firmware holds is named in the claim.** meshmaster.dk hands a claim that states
`holding` every job it has leased to this exit node whose lease is still running, that has no
result, and whose id the claim did not name — it keeps no record of an answer that did not arrive.
Three kinds of work of this unit's are exactly that and are in no buffer of the library's: a job
the result gate left to its lease, a session the bound cut, and an apply whose result waits for the
next boot. Their ids go into `holding` behind the library's own, so no download is paid for twice
and no flash of a radio is begun twice; the lease then lapses and the server's own rules take the
job from there.

**What this does not do.** A job the radio never answers ends `unreachable` and not `timeout`: the
library gives a login two tries and the job is over in half a minute (`agent/LoginSequence.h`).
`timeout` is its word for a job the **lease** ended, which is the cut lease above and a job that
cannot be finished inside the lease it was given. Both are a result the server is told of, which is
what the night of 17 November never got.

### The order of a wake's calls (task p25-02)

One place for what a wake asks of the server, and in what order. The order inside the agent
library's wake is the library's own (`components/agent-core/src/AgentLoop.cpp`, `AgentLoop::wake`)
and is not changed here; what this firmware adds is what goes round it.

| # | Call | Whose | When |
|---|---|---|---|
| 1 | `GET /agent/v1/config` | the library's | once a boot, which on this board is once a wake |
| 2 | `POST /agent/v1/heartbeat` | the library's | every wake that sends anything. If it is not answered, nothing below is asked |
| 3 | **a result that is owed** — `POST /agent/v1/jobs/{id}/result`, from the journal | this firmware's | only in a wake that owes one: a Walter's own apply after its trial (confirmed or rolled back), or a session this board restarted in the middle of |
| 4 | `POST /agent/v1/heartbeat` again | the library's | only in a wake that made call 3: it is the first call of the wake proper |
| 5 | the results the library kept from an earlier wake | the library's | when it holds any |
| 6 | the settings' report | the library's | when one is due |
| 7 | `POST /agent/v1/jobs/claim`, then each job with its own calls (`progress`, `extend`, the firmware's files, a scanner's lines) and its result, and the claim again while the battery says so | the library's, and the jobs' | when the heartbeat said work waits |
| 8 | `POST /agent/v1/observations`, a batch at a time | the library's | when the radio heard adverts |
| 9 | **a result that became owed during the wake** — `POST /agent/v1/jobs/{id}/result` (task p26-04) | this firmware's | only in the wake of a trial that was still open at call 3's place - the radio had not said HELLO, or the heartbeat had failed - and is confirmed later in the same wake |

**Nothing else of this firmware's own is asked of the server after the library's wake has returned.**
The trial's extra heartbeat (`beat()`, [`update.md`](update.md)) is the library's wake again and is
asked for only while a trial's third condition is open.

**Why `observations` is the last.** It is the library's order, and it is the right one for this
board: it is the largest body a wake posts, it is the one call nothing else in the wake waits on,
and what it does not deliver stays in the ring and in the image a sleep keeps, to be posted again
under the same id. It is also the one call that has failed on the unit in service at nearly every
wake since November 2026 (`bench.md` §13) — and since task p24-01 a receive the library gives up
on ends all asking for that boot, so whatever stands behind `observations` is not asked at all.

**Why an owed result is call 3.** Until task p25-02 it was posted after the library's wake had
returned, which is behind `observations`. On 30 December 2026, on v0.1.18, that was never: `owed
the result of the Walter's own apply, job 110139, follows its trial` at every wake, and
meshmaster.dk ended two applies *failed* on a unit that was running the image. A result the server
is waiting for is the most important thing a wake has to say after its heartbeat, so it goes
there.

**How, with a library that is not edited.** A wake that owes a result runs the library's wake
**twice**: a first pass with a budget that fits a heartbeat and nothing else (one transaction,
which is below the price of a claim, and one byte of body, which stops every result and every
batch — the two figures `beat()` has), then the trial's steps if this boot is on trial, then the
post, then the wake proper with the seconds that are left. So **such a wake sends two heartbeats**,
and that is the whole cost: one call, about a kilobyte, in the one wake after an apply. A wake that
owes nothing makes no first pass and makes the calls it always made, in the order it made them.

- A first heartbeat that is **not answered** is the wake's heartbeat failing: no second pass, the
  library's backoff as after any failed heartbeat, and the result stays owed.
- A result whose **post fails** stays owed (a 5xx, no answer; the rule for a body the door refuses
  is under *The page for the implementer*, below), the wake proper still runs, and the next wake
  begins the same way: heartbeat, the result, and then the rest. It is not tried a second time in
  the same wake.
- A trial that does **not end** in the steps after the first heartbeat (it is still waiting for
  the radio's HELLO) has no result yet, and the wake proper runs. When the trial is then confirmed
  in the same wake - by the steps after the library's wake, or by step 9, which is also where a
  trial ends whose first heartbeat failed and whose next was answered - **its result is call 9
  of that wake** (task p26-04), over the wake's connection in the first case and one of its own in
  the second. The door is the one call 3 goes through (`FirmwareJobs::postOwedResult()`): a post
  that is taken settles the journal's entry, so no later wake posts it again; one that fails, or
  that a receive lost earlier in the wake has shut the door on, leaves it owed, is not tried twice
  in the wake, and is call 3 of the next. A trial that **rejects** itself posts nothing: it ends in
  a restart, and the old image owes the rollback's result.

### One connection for a wake's calls (task p26-02)

Every call in the table above used to open its own TLS connection: five handshakes in an ordinary
wake (config, heartbeat, claim, a result, the observations), each a second or more of the modem's
transmitter on LTE-M. Since task p26-02 **a wake opens one, at its first call, and closes it
before the sleep** (`core/net/http_over_tls.h`; [`ARCHITECTURE.md`](ARCHITECTURE.md), *One
connection for a wake's calls*, has the rule in full).

| | |
|---|---|
| **opened** | by the first call of the wake, and again by the first call after anything below closed it |
| **kept** | after a call that came back whole: framed, HTTP/1.1, no `Connection: close`, below 400, nothing left behind it. For the next call to the same host, port and root |
| **closed from this end** | before the modem is taken down (so before every sleep), at the end of an exchange, before every step of the radio's update and of a session - rail R25's steps, when the UART and the minutes belong to the radio - before the restart of an apply, before the radio's base is written, after a line typed at the console, and when a call fails in any way |
| **not used** | when the modem has said the other end closed it, or has announced bytes on it that answer nothing. A new one is opened; that is no failed call |
| **a call made again** | once, on a new connection, when a call on a kept connection fails before a byte of its answer. Never a third time, never after a byte, never a call that was on a new connection |

So a download's ranges go over one connection, and the calls between two steps of an apply over
one - but an apply or a session opens several in all, one for each stretch between two steps.

**The bounds, argued again. None is raised.**

- **A call's deadline covers both tries.** The second try is begun only while the deadline of the
  call it belongs to has not passed, and every wait in it is bounded by that same deadline. A call
  that is made again and fails ends no later than a call that failed once could.
- **What a call costs in the ordinary case goes down**, by the handshake it no longer makes. On
  the host's modelled link an ordinary wake of five calls is 5.5 s where it was 8.7 s
  (`host_test/agent/test_one_connection_for_a_wake.cpp`; a handshake is 800 ms there, and
  `bench.md` §38 is where a board's figure goes).
- **What it can cost more**: a call on a kept connection that has gone *without the modem saying
  so* waits the time a piece is given (15 s) for a first byte before it is made again, where a
  call on a new connection would have had its answer. That is inside the call's deadline, and it
  is the price of not trusting the connection further than the modem's word. A server that takes
  a request on a kept connection and never answers costs the same 15 s twice - once on each
  connection - and then fails as it did.
- **The bound on the wake** (`kWakeBoundMs`, and what a claim raises it to) is not touched: every
  call still takes what is left of the sooner of its own deadline and the bound, so no second try
  is begun that the wake has no room to finish.
- **The close before the sleep is one command** (`AT+SQNSH`) where there were five, and a
  connection closed from this end owes no close: the next wake's first connection waits for
  nothing. It is asked before the take-down because that is the last moment the modem can be
  asked; a modem that is already down, or that left a command unanswered, is not asked.

`agent calls` says, for the boot, how many calls went over how many connections, how many kept
connections were found closed, and how many calls were made again; a failed call says whether it
was *over a kept connection* or *made again*, and the record under the list says the same of the
call it is about ([`console.md`](console.md)).

## Nothing runs twice

Each step runs once per pass, in order, and `run()` is not re-entrant. **At most one update step
happens in a wake, of one MCU** (S-7): when both are asked for, the Walter's own goes first —
`docs/ARCHITECTURE.md` §7 has it lead a link-version change, and its own update ends in a restart
anyway — and the radio's is refused with `one update a wake, and the other one went`, recorded,
and told at the next exchange. The two machines already refuse each other through the journal;
this is the third lock on the same door, and the one that reports it.

**And a wake that ended a session runs no update step** (task p16-03). Step 3 takes up an open
session of the radio as a scanner — the scanner image is on, the golden image is not back — flashes
the golden image back and proves it, and that counts as this wake's one update step: step 9 then
refuses the other with `one update a wake, and the other one went`, exactly as it refuses the
second of the two MCUs. A session is never *begun* in a wake by this firmware; the two things that
begin one are a typed `rak session` and the `twinoak.noisescope.session` job. **A session the job
began counts the same way** (task p16-04): it is two passes of the radio's update machine, so the
exchange reports it back as the `Ask` the wake carried out — `update the radio` — and step 9
refuses anything else.

**Asks do not cross a sleep.** A refused ask is remembered and reported; the ask itself is not.
A backend that still wants something asks again at the next wake, which is one exchange later and
costs nothing, and a firmware that remembered an ask across a reset would be a firmware that could
be made to do something nobody asked for twice.

## The sleep, and when it is shortened

The interval is step 5's (`docs/power.md`). **A wake is due one interval after the wake before it
began, so the sleep is the interval less the wake, and a minute at the least** (task p22-01): a wake
that outlasted its interval sleeps that minute and the beat is taken up from there, and nothing is
caught up. Slept from the wake's end, an hour was 60.5 minutes on the unit in service and its
hourly reading stepped over a clock hour about every two days.

The interval the **server** accepted, where it is the longer, is counted the same way: a unit with a
full battery proposes a quarter of an hour and is answered an hour, and that hour is its interval.

Counted from the wake's **end**, and the whole of what they say: a sleep a person typed, the
shortened ones below, a wait the server asked for, a fault's doubled interval, and the five minutes
of a unit being built. `status`, `wake` and the journal's duty-cycle line give both figures where
they differ. The heartbeat's `nextCheckInS` is the sleep as it would be if the wake ended when the
heartbeat is made: it says when the next wake is due, and the sleep itself is shorter than it by
whatever the wake still does.

It is **shortened to five minutes when a download is
half done and the band is `plenty`**, so that a release arrives in a morning rather than in a day —
and **never in `saving` or `critical`**, where the wakes are what the pack can pay for.

It is also **a minute, three times at the most, on a unit that was switched on and that the server
has not answered yet** (task p24-03): after a power-on, while no call has come back 2xx — any call,
the config's included — the wake that failed is tried again a minute after it ends. Then, or once
the server has answered, the interval is the policy's. The count is in the retained record, which a
power-on empties, so it begins at a power-on and at nothing else. Four things about it:

- it is **the shortest of what applies**: shorter than the five minutes of a unit being built, and
  than a set `wake.interval`; a sleep a person typed is the seconds they typed;
- **nothing changes where the next wake could not call anyone**: in `critical`, which allows no
  modem; in `saving`, whose modem is every fourth wake's; and on a unit with no token;
- **the agent library's own backoff is laid aside** at the end of each of those wakes — its second
  step is a minute and its third is two, so the wake after would have come round inside it and sent
  nothing. **A wait the server named is not**: a `429`, or a `5xx` with a `Retry-After`, is slept and
  owed as ever, and spends one of the three;
- the unit says it: the wake's line ends `, switched on and not heard yet: 2 more`, and the journal
  has one entry at the first of them, `duty cycle, switched on, not heard by the server yet: a
  minute, 2 more`. A heartbeat that does go out says the ordinary `nextCheckInS`, because one that is
  answered ends this.

*Half done* is **either downloadable slot** — the candidate's or the scanner image's, which an
offer with `into: scanner` fills by the same ranges — answering **a transfer at X of Y with X
neither 0 nor Y**: the store's own progress markers, and only where no record has ever stood over
them (`ARCHITECTURE.md` §6). The golden image is never downloaded into and the base is `rak
provision`'s, so neither is asked about. Until task p15-01 a committed radio update left those markers readable in
the area the old golden image had been in, so a unit shortened **every** sleep from its first
update on: 15 minutes became 5 minutes 40 seconds, and three wakes a quarter-hour where there
should have been one. The journal's wake line says `the sleep was shortened` when it happens, and
a unit with no download under way must not be saying it, but for the minutes after a power-on.

A sleep is refused when the radio's update has a step in the air, when a transfer into the other
application slot is open, or when this firmware is on trial. The wake then ends in
`the sleep was refused`, the bound on the wake is what ends it, and the next boot resumes.

### A call that was not answered (task p24-01)

**A call into the modem's library that the library itself gave up on is the last call of that
boot.** The modem is reset by its line there and then, nothing more is asked of it, every step
that needs the uplink reads one that is down, and the wake goes on to its end. The next boot asks
again. On 27 December 2026 a dial the library gave up on was answered by the modem a moment later,
every call after it waited for ever — the take-down among them — and the unit sat awake with its
modem registered until a person pulled the plug (`components/modem/include/modem/walter_uplink.h`,
*the deadlines, honestly*).

A call the modem **answers with an error** is not this: a refused connection, a wrong PIN, a
network that says no are answers, and the next call is made as it always was.

#### The one boot more (task p25-03)

A modem reset by its line **is awake**. The unit in service measured it on 30 December 2026:
25.3 mA over an hour with one ordinary wake in it, against 15.4 and 16.8 mA the same morning on
the firmware before, whose wakes ended in a take-down the modem answered. The one take-down known
to leave the modem asleep is that one - the library asked for minimum functionality, and answered
- and after a call that was not answered the library cannot be asked again in that boot. **In the
next boot it can.** So:

- **The wake ends in a restart instead of its sleep.** Everything before that is as it was: its
  record, its journal, the radio told, the seconds of its sleep worked out and written down. Its
  last line reads *a restart first, to put the modem down by a call*, and `reboots` names who
  asked: *to put the modem down by a call, before the sleep*. A sleep a person types after such a
  call (`sleep`, `sleep 60`) takes the same restart, and says so.
- **The boot after it only puts the modem down.** It starts the library - which, in a boot that
  is not a wake from deep sleep, pulses the reset line itself and waits for the modem's start -
  asks the take-down, writes one line in the journal, and sleeps **what was left** of the sleep
  the wake had decided: those seconds less the seconds this boot took, so the wake after it is on
  the beat. It calls no server and nothing of the radio and runs no step of the ten.
- **It is no wake.** The wake's number, the list of ten wakes, the counters a heartbeat carries
  (`wakesTimer` … `wakesMidway`) and the record of where a wake was are what the wake before it
  left. `wake` in that boot reads the wake it belongs to.
- **Never twice.** One such boot for one wake, held in two bits of the retained wake record: the
  restart is taken only from a record that says *none owed*, and a boot gets back to that in one
  way - by being a wake from deep sleep. So there is a sleep between any two of them, and no order
  of failures makes a loop of restarts. If that boot's own start or take-down is not answered, the
  line is pulsed once, as in any boot, the journal's line says which call, and **the sleep
  follows** - with the modem awake through it, which is remembered (*A modem left awake is
  remembered*, below). If that boot does not
  reach its sleep at all - a crash, its bound, the second task, the chip's watchdog - the boot
  after is an ordinary wake that says so in the journal (*the boot before it was to put the modem
  down by a call and did not reach its sleep*) and takes no restart for its modem, whatever its
  modem does.
- **Bounded and watched like any boot**, by a bound of its own: the ceilings of the two calls it
  makes - `begin`, three commands, 105 s; `setOpState`, one, 45 s - and half a minute for the
  rest, **three minutes** (`kPutDownBoundMs`), with the second task asking it and the chip's
  watchdog a minute behind. No bound of an ordinary wake moved.
- **A cable changes nothing of it.** That boot runs whether or not a USB host is on the port: it
  is owed to a wake that already ended. Under a host and under `stay` a wake does not sleep, so
  there is no restart to take: after a call that was not answered there, the modem stays reset by
  its line, awake, until a person types `sleep` (the restart, that boot, the sleep) or the cable
  goes and the bound ends the wake (a restart, and a wake that starts the library itself).

The journal's line, in the boot that puts the modem down:

```
  wake 731: its modem had been reset by its line; one boot more to put it down by a call
       the library started and the take-down asked, in 5 s; then asleep for the 3550 s left of 3555
```

#### Every way down

The sleep's fourth step **always leaves the modem down, and by asking wherever it may ask**. The
table is `core/uplink/modem_calls.h`'s, and `host_test/core/cycle/test_modem_put_down.cpp` has a
test to a row:

| | The boot | How the modem goes down |
|---|---|---|
| 1 | the library was started and has answered everything | **asked**: every ordinary wake |
| 2 | never started, in a wake from deep sleep | nothing: the sleep before left it down - true because row 7 takes the one case where it did not |
| 3 | never started, in a boot that is **not** a wake from deep sleep - after a crash, a watchdog, the bound or a reset the modem is in whatever state the life before left it in | **started and asked, in that boot** (until p25-03: the line). No call of the boot went unanswered, so the library may be asked |
| 4 | a call of this boot was not answered - the take-down of rows 1 and 3 among them | the line already, at that call and once; then **the one boot more**, which is row 3 and nothing else |
| 5 | row 4 in the boot that only puts the modem down, or in the boot after one that did not reach its sleep | the line already, and the sleep: asking was tried and failed, and there is no second restart |
| 6 | never started, not a wake from deep sleep, and the wake says the modem **must not be asked**: two boots in a row were ended inside a modem call that never returned (below) | **the line**: a take-down is two calls into the library that hung twice |
| 7 | never started, in a wake from deep sleep, and **the sleep before left the modem awake by its line** (rows 5 and 6; task p26-03) | **started and asked, in that wake**, whatever kept the wake from the modem. Row 6 comes first: a boot that must not ask does not ask for this |

The line alone is left in rows 5 and 6.

#### A modem left awake is remembered (task p26-03)

Rows 5 and 6 go to sleep with the modem awake: about 8 mA for as long as the unit sleeps. Until
p26-03 nothing remembered that. The wake from that sleep was row 2 - *the sleep before left it
down* - which for that one wake was false, and a wake that the battery's band or the uplink's
backoff kept from the modem left it awake for another interval, and the next: on a unit that is
being kept from its modem because it has little left.

- **One bit of the retained wake record says it** (`WakeReason::modemLeftAwake()`), written by
  the sleep where a boot goes to sleep with the line alone. Not by row 4: that wake restarts, and
  the boot after it may yet put the modem down.
- **Taken back by a take-down the modem answered, and by nothing else**: not by a wake, not by a
  restart, not by a cable. A power-on starts the modem with the board and leaves no record.
- **A wake that would not have started the library starts it for the take-down** (row 7): the
  band said no modem, `saving` was between its fourth wakes, the backoff had wakes to go, a step
  before the uplink failed. The sleep's fourth step starts the library and asks, and that is all:
  no server is called, the step of the uplink still reads *skipped*, the backoff counts no try,
  and `wake` shows no `M`. In a wake from deep sleep the library's start resets nothing - an `AT`
  and its two reports (`WalterModem.cpp`, `begin()`) - so it is two short exchanges with a modem
  that has been awake since the pulse.
- **A wake that starts the library anyway** ends in the take-down every wake ends in, and that
  answer takes the word back.
- **Not answered either**: the rows that exist decide. The wake is row 4 and restarts once; the
  boot that only puts the modem down asks again; if that is not answered it is row 5, the sleep,
  and the word stays. One boot more for one wake, as before, and never a second.
- **Said once at each end.** The journal has one line where the unit goes to sleep with its
  modem awake and one where a take-down is answered, however many wakes lie between; and
  `reboots` - which a report carries as `restarts` - has a line for as long as the word is kept:

```
  wake 731: the modem is awake through this sleep: reset by its line and not put down by a call
       `setOpState` was not answered and there is no restart to take; remembered: the next sleep starts its library and asks, whatever kept the wake from the modem
  wake 733: the modem that was left awake by its reset line is down: the take-down was answered
       its library was started for that alone: nothing else of this boot used the modem; nothing is remembered of it now
```

```
the modem was left awake by its reset line when this unit last slept, about 8 mA until it is put down: the next sleep starts its library and asks
```

**What it costs, and what it saves.** A modem that answers: one start and one take-down in a
wake that would have made neither - four seconds in p25-03's own run, where the start reset the
modem, and less here, where it does not - at about 41 mA awake against 8 asleep. Call it five
seconds at 33 mA more: 0.05 mAh, once. Left awake, the modem takes about 8 mA for the interval:
2 mAh over the shortest (15 minutes), 192 mAh over the longest (24 hours, `critical`), and the
same again for every wake the band goes on keeping from the modem - which in `critical` is all
of them. A modem that does **not** answer costs each such wake the library's thirty seconds, the
restart and the boot that asks again: a minute or two awake, about 1 mAh, against the 192 it
is trying to save in `critical`, 48 in `saving` and 8 at an hour. At the 15-minute interval of a
full battery the trying is half of what it could save (1 mAh against 2), and a unit in `plenty`
has it to spend. The figures are the two readings `docs/power.md` has - about 41 mA awake, about
8 asleep - and the 8 to 9 mA a modem awake added on 30 December; none was measured for this.

The unit says it in four places: the journal (`the modem did not answer` and the call by its name,
the wake, and that the modem was reset by its line), `lte`, the line of `agent calls` for the call
it happened in, and the wake's record (`nothing sent: a modem call was not answered`). The rule is
`core/uplink/modem_calls.h`; every call goes through `modem/walter_door.h`, and rail R26 fails a
call written anywhere else.

### A wake ended from outside its own task (task p24-02)

Everything above this that ends a wake is asked **by the main task**: the bound on a wake is
`WakeGuard::tick()`, called from that task's own loop, and the rule for an unanswered modem call is
applied when the call comes back. On 27 December 2026 the main task was inside a call to the
modem's library that never came back. It never asked again, so nothing ended the wake, and the
unit sat awake with its modem up for the better part of a day.

So the question is asked **from two places**, and the second is a task of its own
(`core/cycle/wake_watch.h` is the rule, `platform/wake_watch_task.h` the task): once a second,
above the main task's priority and the modem library's three, on the main task's core.

| | the main task's `tick()` | the second task's `ask()` |
|---|---|---|
| runs | when the main task's loop comes round | once a second, whatever the main task is doing |
| the bound, raised and put back | its own | told by the main task at every change, whole or not at all (`core/told.h`) |
| disarmed, `stay` | its own | told the same way |
| a USB host, and the minute's grace after it goes | asks the port | **asks the port itself**: a blocked main task cannot say that a cable went in |
| a modem call that has not returned | cannot see it: it is the one inside it | told the call and the second it began; ends the wake at the call's ceiling |
| how it ends the wake | the notice to the radio, the journal, a flush, the restart | **the restart and nothing else**: one record in retained memory, then `esp_restart()` |

**They give the same verdict at the same second** for the bound — the host tests run every
sequence of the guard's own tests through both — and whichever asks first ends the wake. The main
task's way is the better one, because it can say goodbye; the second is the one that still works
when the main task cannot run.

**A modem call has a ceiling.** The library allows each command it sends 30 seconds and tries it
once, so a call that sends one command has come back by then, answered or not. Its ceiling is that
and fifteen seconds more: **45 s** for a call of one command, **105 s** for `begin`, which may send
three, and 15 s for the two calls that send none. The table is `core/uplink/call_in_hand.cpp`, one
row for every call the door makes, and a test fails on a call the door makes that has no row. The
30 seconds and the one try are the library's build settings, and `modem/walter_door.h` fails the
build if they are ever anything else. **A call past its ceiling ends the wake whatever is holding
the bound off** — a cable, `stay`, an unarmed wake: no state of the unit makes a call that will
never return worth waiting for.

**What the second task may not do** is as much the design as what it does. It writes **no flash**:
the main task may be in the middle of a journal entry, and two writers is a journal nobody can
read. It prints nothing and flushes nothing, because the console's lock may be the main task's. It
allocates nothing; its stack is 3 072 static bytes. What it leaves is one record in retained
memory — *restarted for a modem call*, and the call's number in the byte beside it — and that
store cannot be interleaved with one of the main task's, because the two tasks share a core and
the second is the higher.

**The boot after says it**, where the wake's reason is settled:

```
cycle: the wake before this one was ended in a modem call: `setOpState` did not return in 45 s
journal
   2. seq 7: the wake before wake 2115 was ended in a modem call: `setOpState` did not return in 45 s
       ended by the second task, by a restart; counted as a failure of the uplink
wake
   2. timer     ???; it never reached sleep (a reset, a crash or the bound)
       it was in: step 10 (sleep), 44 s in it
       ended from outside its own task: `setOpState` did not return in 45 s
reboots
  1. software (a modem call did not return): `setOpState` did not return in 45 s - this boot; the run before it lasted 61 s
```

The wake is read as a **watchdog**, as a wake the bound ended always was, so the next sleep is
lengthened and not shortened. It is counted in `wakesMidway` when it had reached a step, by the
rule that total already had. And it is **one failure of the uplink more** (`modem-silent`), so the
backoff that spaces out attempts at a modem that is not answering counts it — the wake that
suffered it could not.

**The seconds are the ceiling's, not a measurement.** One byte crosses the restart, and it is the
call. The call was ended at its ceiling to the second, so the two are the same number unless the
main task's own bound came first, and then the main task has said so itself.

**Twice in a row, and the modem is left alone for one boot.** If the boot before this one *and* the
one before that were both ended in a modem call, this boot does not start the modem at all: step 6
is skipped with *two wakes in a row ended in a modem call*, the wake does what it can without an
uplink, and its sleep puts the modem down by its reset line - the one boot that is told not to
ask (*Every way down*, row 6; the modem is awake through that sleep). The journal's second line then reads
*the second in a row, so the modem is not started in this boot*. The boot after that one starts it
again. A unit whose modem never returns from a call therefore costs two short wakes and one
without a modem, over and over, and never a flat battery.

**What it costs** is in the boot's `heap:` line and in `heap`: the second task's stack is static,
so it is in neither figure of the heap, and both lines say how much of it has never been used.

### Three layers: the chip's own watchdog under the bound (task p24-04)

Both askers above are this firmware's: a task each, on a scheduler that has to be running. Under
them, since task p24-04, is the one thing in the chip that needs none of that — the **RTC
watchdog**, counted by the slow clock and acted on by hardware (`core/cycle/chip_watchdog.h` says
what was read of it in ESP-IDF, `platform/chip_watchdog.cpp` is the register calls). It is armed
with each wake's bound **and a minute**, so that it only ever speaks after the other two had
their turn and said nothing.

| | who asks | what it can see | when it speaks | what the boot after reads |
|---|---|---|---|---|
| 1 | **the main task**, `WakeGuard::tick()`, as its loop turns | everything it knows at that moment: the bound, a cable, `stay` | at the bound — and it says goodbye first: the journal, a flush, then the restart | `software (the wake did not reach sleep inside its bound)`: a **watchdog** wake |
| 2 | **a second task**, `WakeWatch::ask()`, once a second | what the main task last told it, and the port, which it asks itself; the modem call in hand | at the bound, in the same second as 1; and at a modem call's ceiling, **whatever holds the bound off** | the same, or `software (a modem call did not return)` and the call: a **watchdog** wake, and a failure of the uplink |
| 3 | **the chip**, its RTC watchdog. Nothing asks: it was told once and counts | nothing. It knows a number of ticks | at the bound **and a minute**, if nobody has told it otherwise | `the chip's watchdog: nothing of this firmware answered`: a **watchdog** wake with those words, a journal entry of its own, `wakesMidway` one more |

**Each of the three can be made to speak on a board** (task p24-05): the console's `stall modem`
blocks a modem call for layer 2's ceiling, `stall main` blocks the main task for layer 2's asking
of the bound, and `stall all` blocks it and stands layer 2 down so that layer 3 is all there is.
One stall, for one wake with no USB host, armed by a person at a cable and by nothing else
([`console.md`](console.md), *A fault on purpose: `stall`*; [`bench.md`](bench.md) §35; rail R27).

**It is told, never fed.** The guard arms it where the bound is armed, with what is left of the
bound and the margin; it is told again when the bound itself changes — `allow()`, `raiseFor()`,
`putBack()`, a wake armed again — and at no other time. There is no timer, no idle hook and no
loop that keeps it quiet: a watchdog that something feeds is only as good as the thing that
feeds it, and the day this one is for is the day nothing runs.

**It is held off where the bound is, and only there**: a USB host and the minute's grace after
it, and `stay`. It is in force again at the tick that finds the cable gone or `stay` off, for
what is left of the bound and the margin. **With a cable in and everything dead, nothing is
left**: the main task cannot notice the cable going, the second task — which asks the port
itself, and ends a modem call past its ceiling cable or no cable — is the last thing there is,
and if it is dead too the unit stays as it is until a person presses the reset button. A cable is
a person, and a desk; a mast has neither.

**It never ends a sleep.** It is switched off as the last thing before the call that sleeps
(`core/cycle/sleep.cpp`) — after the radio's answers, the modem's way down and the pads, which is
where the wake of 27 December stopped and where it is therefore still in force — and the boot
that follows a wake from sleep arms it again. ESP-IDF's bootloader and start-up have the same
watchdog for the first seconds of every boot and leave it off before `app_main`.

**A restart that was asked for is not taken for it.** `esp_restart()` takes the watchdog over for
one second to guard itself. So a `reboot`, the Walter's own update and the bound's own restart
reach the next boot as a software reset — or, where the software reset did not happen and that
second ended it instead, as the chip's watchdog *with somebody's name in the record*, which is
read as that somebody's restart: `the chip's watchdog (asked for on the console)`. Only a boot
with nobody's name is the chip's own.

**It fits.** The longest bound there is and the margin are 71 minutes. The watchdog's range, as
ESP-IDF's call takes it, is 2^32 ticks of the slow clock: 8 h 46 min at the internal oscillator's
nominal 136 kHz. A static assertion holds the 71 minutes to it at four times that frequency, and
the boot says what the clock measured:

```
the chip's watchdog: there; 4260 s (the longest bound and a minute) fits it at <n> Hz (slow clock measured <m> Hz, nominal 136000)
```

The time-out is counted with the measured frequency where that is above nominal and with nominal
otherwise — an oscillator that runs fast would otherwise speak early, and one that runs slow
makes it late by as much, which costs a minute or two on a day nothing else worked. An emulator
has no such watchdog; the line then reads *not there* and the boot goes on. `reboots` prints the
same sentence under its list of boots, and so does the report's `restarts` section, for a unit
nobody has a cable to (task p25-04).

**The boot after says it**, where the wake's reason is settled:

```
cycle: the wake before this one was ended by the chip's watchdog: nothing of this firmware answered
journal
   3. seq 4: the wake before wake 4 was ended by the chip's watchdog
       nothing of this firmware answered: no task ended it at its bound; in step 8
   4. seq 3: the wake before did not reach sleep (watchdog)
       it was in: step 8 (backend), the call out: `heartbeat`, on the modem, 0 s in it
wake
this wake: the chip's watchdog: nothing of this firmware answered
reboots
  1. the chip's watchdog: nothing of this firmware answered - this boot
```

It is counted in `wakesMidway` **wherever that wake was**, a step or none: a wake the chip had to
end is a fault in every case, where a wake the bound ended with no step begun is a bench session
whose cable came out. The same reset is also what ends a boot that hung before `app_main` and a
panic handler that hung in its core dump — ESP-IDF arms this watchdog for both — and those read
the same way, with no step in the entry: nothing of this firmware answered then either.

---

# The page for the implementer of `Backend`

This is the seam to the agent work (`spec/SYSTEM.md` §8, `spec/proposals/01` and `03`; the Walter's
phase 4). **Nothing in `interfaces/backend.h` names MeshMaster, a URL path, JSON or a job**: the
agent lives entirely above the seam, so the wake cycle knows only a plain structure in and a closed
set of requests back.

Two implementations fill it. `agent::AgentBackend` (`components/agent/agent_backend.h`, task p4-05,
§13) is the real one — one call to `mm::AgentLoop::wake()`, the MeshMaster agent behind it, built
when `WALTER_AGENT` is on (the default). `core/cycle/null_backend.h` is the other: it does nothing
and answers at once, and is what a `WALTER_AGENT=0` build runs — the unit of phases 0–3, the wake
cycle over a seam that asks for nothing. Both are tested; `tools/verify.sh` runs the wake cycle's
own tests in each. This page is the contract both honour, so that the cycle never has to know which
one it is talking to.

## What you implement

One method:

```
Exchanged exchange(const BackendKnowledge& known, std::uint64_t deadline_ms, BackendAnswer* out)
```

- `known` is a plain structure this firmware has already filled. No pointers, no heap, nothing to
  free: copy out of it what you need.
- `deadline_ms` is on the same monotonic millisecond clock `core/` uses (`interfaces/clock.h`),
  and it is **the wake's budget, not a timeout you picked**. A backend that sits past it is a unit
  that does not wake again.
- the answer is `asked something`, `nothing to do`, or `the exchange failed`. *Failed* is safe:
  nothing is assumed, the readings stay where they are, and the refusals this unit is carrying are
  still carried.

## What you may rely on

- **You are called once a wake, at step 8, and only when the uplink came up.** If the band does not
  allow the modem, or the backoff says not this wake, you are not called at all — and nothing is
  queued for you.
- **The structure is complete as of this wake**: both firmwares with their descriptors, the
  unit's identity as the radio gave it (the repeater's key is the unit's key, S-1), the three slots
  of the image store, the radio's `STATUS`, the supervisor's last three incidents, the readings
  kept since anybody last took them with the count of what was dropped, this wake's record, and
  the uplink's signal.
- **A reading whose `time_known` is false was taken before this unit knew what day it was.** Its
  order in the array is the only ordering there is. Nothing is guessed at.
- **The readings are emptied only when you say you took them** (`took_readings`). An exchange that
  failed, or one whose answer does not say so, leaves every reading where it was.
- **Refusals reach you.** "I did not do what you asked, because" is the one thing you cannot work
  out for yourself, so it survives the sleep and is in `known.refusal[...]` at the next exchange
  that works.

## What you may ask for, and nothing else

| | What this firmware then does |
|---|---|
| `fetch a release` | `base_url` + `manifest.json`, the signature, the six checks, the image into the candidate (or scanner) slot in resumable ranges (`core/update/fetch.h`) |
| `update the radio` | the stored candidate flashed, health-checked, kept or rolled back (`core/update/radio_update.h`) |
| `update the walter` | the image in the other application slot made the next to boot, with one boot to prove itself (`core/update/self_update.h`) |
| `change a setting` | by the name a person would type, **non-secret keys only** (`core/settings/keys.h`) |
| `climb the ladder` | the supervisor's ladder, now (`core/supervisor/supervisor.h`) |
| `nothing` | — |

A request outside that set **cannot be expressed**, which is the point: you cannot make this
firmware do something it has no tested procedure for. You may ask for more than one; the wake
cycle decides the order and what fits.

## What it may refuse, and why

| | Means |
|---|---|
| `the battery's band does not allow it` | `core/power/interval_policy.h`: below the floor there is no update, no flash and no modem |
| `one update a wake, and the other one went` | S-7 |
| `an update of the other MCU is unconfirmed` | S-7, through the journal |
| `a secret is never set from here` | a SIM's PIN and a server's token are a person's, at the console, over a cable |
| `no such setting` | including every threshold that protects the hardware: they are build constants and not keys |
| `the value is not one that key takes` | the key's own row in `core/settings/keys.h` |
| `this build cannot do it` | no image store, no journal, no supervisor |
| `the wake's budget ran out` | it was not begun |
| `it was tried and failed` | the journal says what happened |
| `not an https base url, or too long` | `https://` only, 128 characters |

## What the seam does not carry, and where the agent puts it instead

The seam is deliberately narrow: a job, a login, a lease, a result envelope, a progress report,
`nextCheckInS` — none of them is in `interfaces/backend.h`. That was never a gap to be filled *at*
the seam; it is the line between what the wake cycle owns and what the agent owns. Task p4-05 built
the agent on the other side of that line (§13), so each of these now lives **above** the seam:

- **The mesh.** The job, the login, the CLI line over the air, the observation pull are
  `agent::LinkMesh` (task p4-02) over the phase-1 link client, which the library drives — not the
  wake cycle. A job for the unit's *own* repeater goes through the local door and sends nothing on
  the air. Rail R14 still holds that the wake cycle itself calls no mesh request.
- **Job identity.** The id, the lease, the result envelope and the extend are the library's and
  meshmaster.dk's, carried over `agent::ModemUplink` (task p4-03). When a firmware job runs one of
  this firmware's update machines, the exchange reports it back as the `Ask` the wake *carried out
  itself* (`BackendAnswer::did`/`carried`), so S-7 and the journal see it like any other update.
- **Which slot an offer fills.** `twinoak.fw.offer`'s payload carries `into` (task p16-02):
  left out or `candidate` it is the offer it always was, and `scanner` sends the same fetch into
  the **scanner slot**, where the manifest's image whose role is *scanner* is the one chosen for
  the board and the band. Everything else is unchanged — the manifest and its signature, the six
  checks, the ranges, the progress, the lease, and a download taken up again at the next wake.
  A word that is neither, and `scanner` for the Walter's own product, are answered
  `stored: false` with a reason and nothing is fetched. A slot that already holds the offered
  file, verified, is answered `stored` without a single range asked for: the hash in the payload
  and the store's own record settle it, and a few hundred kilobytes over a metered link are
  spared. `fetch [base-url] [candidate|scanner]` is the same thing at the console
  ([`console.md`](console.md)), for a unit somebody can reach with a cable.
- **A session of the radio as a scanner.** `twinoak.noisescope.session` (task p16-04) is the sixth
  type the extension answers, and it runs `core/update/scanner_session.h`'s machine *inside* the
  exchange as an apply runs its own: the program comes out of the payload, each step's lines are
  posted as the step hands them over (`POST /jobs/{id}/lines/{from}`, bodies of at most 8 192
  bytes cut at a line's end), the journal goes out as progress a line at a time, and the result
  says `restored`, `refused` or `stuck`. The seam sees it as the one ask it has words for —
  `update the radio`, because that is what two passes of the radio's update machine are — and
  S-7's one-update-step rule holds it to one a wake. A board that restarts in the middle owes the
  result: the wake that ends the session posts it from the journal, and what it says is what the
  journal's last stage was — `refused` with its word for a session that was refused, and `restored`
  only for one the golden image came back from (task p18-06;
  [`update.md`](update.md), *A session as a job*).
- **A result is owed until the server has had it, and not for ever** (task p18-06). An apply's and a
  session's result is journalled as **owed** before the thing that may cost this board its RAM, and
  every wake that reaches the server posts what is owed. The one answer that ends the owing without
  the result being taken is the door's verdict on the **body**: a 400, a 404 or a 409, which the
  same bytes would be answered with at every wake from now on. Then the entry is settled — the
  journal keeps the status, `agent jobs` counts it, and no later wake posts it again. A 401, a 403,
  a 429, a 5xx and no answer at all leave it owed, because each of them can be different at the
  next wake. On 24 November 2026 a session's result was refused for its shape and nothing on the
  unit said so; the journal says it now.
- **Partial progress and lease extension.** `agent::FirmwareJobs` (task p4-05) posts `progress`
  and asks `extend` as a `twinoak.fw.offer` downloads in resumable ranges; a wake that runs out of
  download budget stops mid-image, posts no result, and the next wake resumes — into the
  candidate slot or the scanner's, whichever the offer named. This is
  `spec/proposals/02`'s shape, now built — for a **radio** image. The Walter's own slot keeps no
  progress record and is erased when a write opens on it, so there the next wake starts the file
  again from zero, which is what that branch's messages now say (task p10-04;
  [`flashing.md`](flashing.md) has the arithmetic of whether it fits one wake).
- **`nextCheckInS` and the per-wake budget** (proposal 01's B and C). The library proposes them in
  the heartbeat; the wake cycle honours an accepted `nextCheckInS` **only when it is longer** than
  the band's own interval (`BackendAnswer::sleep_at_least_s`), because the battery's say wins. The
  per-band transaction cap is `agent::identity.h`, a bench placeholder.
- **The console line.** `CLI` over the link is a person's command, and `agent config.apply`/`cli`
  jobs for the own repeater reach it through the local door — never as a wake-cycle ask.
- **The time of day.** A heartbeat's reply may carry the server's time; `AgentBackend` offers it to
  the `NetworkClock`, which keeps it only when the cellular network has not already given one. A
  unit that has not attached still says it does not know what day it is (`known.time_known`).
