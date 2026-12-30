# Phase 24 — follow-ups

Items for a later task of this phase are tagged with it. Only the reviewer ticks an item.

**The bench, before any unit goes up a mast.** `docs/bench.md` §35 is the walk, with the
lines each step must leave; §31 to §34 have the rest. Nothing of this pile has run on a
board, and the emulator has no RTC watchdog.

- [ ] **[bench] The boot line**: `the chip's watchdog: there`, with its two frequencies
  (§34), and the second task's stack (§32).
- [ ] **[bench] `stall modem`** (§35): back 105 s after the wake's first modem call, the
  journal naming `begin`, ended by the second task.
- [ ] **[bench] `stall main`** (§35): back at five minutes, ended by the second task. Six
  minutes means the chip's watchdog did it, which is a finding about 02.
- [ ] **[bench] `stall all`** (§35): back at six minutes, ended by the chip's watchdog,
  with `reboots` and `wake` still holding what was before it. Not back at seven: the unit
  does not go on a mast.
- [ ] **[bench] It sleeps again after each**: the radio's reading of the unit's load back
  at the sleeping figure within a minute.
- [ ] **[bench] The load after the modem is reset by its line with nobody speaking to it**
  (§31's second item). The one figure 01 could only read: if the modem stays up after the
  pulse, every wake that ends that way costs the pack until the next.
- [ ] **[bench] A server that swallows a connection** (§35, `server.url` at 192.0.2.1):
  which of the two it is. Refused at about twenty seconds, the next call made, no line
  pulsed; or unanswered at thirty, the line pulsed, no more calls. Either sleeps.
  *(Corrected: as written before the run this said the line is pulsed after a refusal at
  twenty seconds. A dial the modem answers is not a time-out.)*
- [ ] **[bench, his choice] The same on v0.1.17**: the hang itself, which is the
  reproduction the README's reading lacks.
- [ ] **[bench] A unit switched off and on** is heard on meshmaster.dk within two
  minutes (§33).
- [ ] **[bench] A day of hourly sleeps** with no watchdog boot in the journal (§34).

**For a next task.**

- [ ] **[next] `wake 2114 of the unit on the roof`** in `docs/bench.md` §31 and in
  `walter_uplink.h` (~L78): the wake of 27 December was **722** by the unit's journal, and
  nothing this pile was given says where the unit is. Both to say what the README says.
- [ ] **[next, his to decide] What ends the minutes after a power-on**: any 2xx does, the
  `config` call's too (03). If it is the heartbeat that should, it is one condition.
- [ ] **[next, his to decide] A supply that comes and goes** reads as a power-on each time
  and calls the server each time; nothing limits it beyond the attach (03's own words).

**Later, and his.**

- [ ] **[his] The library's maintainers** told of the second finish of a command and of
  `_finishModemCMD(NULL, …)`; the README's four steps are the text.
- [ ] **[later] The library at 1.6.1 or newer**, which narrows the window and moves a
  thousand lines.
- [ ] **[later] Why a dial finds nothing on a good signal**, twice in three days, and why
  the first connection of a wake takes ten seconds.
- [ ] **[later, with meshmaster.dk] A count in the heartbeat** of wakes ended from
  outside, by which of the three.
- [ ] **[later] The `observations` post** that ends *the connection closed before the
  body was complete* at most wakes. 01 makes it matter more: were it ever a time-out of
  the library's, the modem would be reset at that call and the calls after it left to the
  next wake.
- [ ] **[later] A main task blocked inside the real library**, holding what it holds: no
  stall makes that, and 27 December is still the only time it was seen.

## Found on the board, 30 December (the unit in service, v0.1.18, three hours)

Thomas put v0.1.18 on the unit in service at 11:50 UTC, and again at 12:49 after the first
apply's job read *failed*. Read from the unit's own report at 13:49 UTC (jobs 110169 and
110170 on meshmaster.dk) and from the radio's totals. None of the bench had been walked.

- **It runs.** Both trials: `confirmed: all three conditions`, each trial boot awake 44 s.
  The check-in of 13:49:16 came on its hour. `second task stack: 3072 bytes, static, 2396
  never used`. The boot's line for the chip's watchdog is not in a report and was not read.
- [ ] **[next, first] The `observations` post ends in a receive the library gives up on, at
  every wake, and task 01 then ends the asking.** `wake 29: the modem did not answer
  socketReceive, out for 30000 ms … the modem was reset by its line; not asked again that
  boot`, and the same for wakes 26 and 27. The call's own record: 6222 bytes sent, four
  receives answered *nothing buffered yet*, a fifth asked at +245 ms, the modem's rings for
  815 and 5 bytes at +259 and +279 ms, the other end closed at +299 ms, and that fifth
  receive never answered. (The claim beside it: asked at +247 ms, a ring for 1500 at +256,
  answered at +386.) v0.1.16 wrote the same event down as *the connection closed before the
  body was complete* and went on; it has cost thirty seconds a wake for weeks. **01's
  session said this could be so and I answered that the unit's failures were not time-outs.
  They were.**
- [ ] **[next] So every call after it is dropped, every wake**: `a result, wake 26 / 27 / 29:
  nothing answered … nothing more is asked of it before the next boot`. The result a
  Walter's own apply owes is posted after `observations`, so it never arrives: `owed the
  result of the Walter's own apply, job 110139, follows its trial`, and both applies read
  *failed* on the server.
- [ ] **[next] The modem is not asleep after the bare reset pulse.** The radio's own totals
  (LPP channels 12 and 14), an hour at a time: 15.4 and 16.8 mA on v0.1.16 (08:46 to 10:47
  UTC); on v0.1.18 24.2 mA over 11:51:06 to 12:38:02, which holds 35 s of a wake and
  nothing else, and 28.6 mA over the hour after it with a download in it. Against what
  those wakes and a sleeping unit account for that is **about 8 mA more for as long as the
  unit sleeps**, in both. This is §31's second bench item, answered by the unit: the pulse
  is not a take-down.
  **A clean hour confirms it:** 13:49:24 to 14:49:00 UTC, one ordinary wake and nothing else,
  25.12 mAh in 3 575 s: **25.3 mA**, against 15.4 and 16.8 on v0.1.16.
- **Written up the same day as pile 25**: the receive is its task 01, the result that is
  owed its 02, the take-down after the pulse its 03; the two lines under *Also seen* and
  the wrong wake number its 04.
- **What it means:** v0.1.18 closes the hang and has the two watchdogs, and on a unit
  whose `observations` post fails it runs half as much current again and reports no update's
  result. It is not for the other units as it stands.
- Also seen: a journal entry of `kind 0x0007, 48 byte(s) - nothing in this build reads it`
  beside the second switch; `a rollback's result is owed` said of a result that is a commit's.

## The run (29 December)

Started by Thomas at 14:48:50 CET, *run complete* at 21:46:29: 01 merged 16:27 (99 min),
02 18:00 (93), 03 19:09 (68), 04 20:37 (88), 05 21:46 (69). No stop, no nudge. Pull
requests #119 to #123 by the merge commits' own count (05 is #123, 04 #122, 03 #121).
`VERSION` 0.1.18; five lines and the library's wait in `release-notes/unreleased/`. Not
looked at: `main`'s own run after the last merge.

## Review of 01 (29 December, from the report; the code was not read)

Every box ticked, `tools\verify.ps1` green. One door for every call into the library and
rail R26 for it; the rule in `core/uplink/modem_calls.h`, used by the board's door and the
host's fake library alike; the pulse in `platform/pins.cpp`; a dial bounded at 20 s by a
static assertion.

- **Wider than the task, and right:** a receive the library gives up on ends the asking
  too. Its late answer can do what the dial's did.
- **A dial the modem answers at its 20 s is a refusal**, so the next call is made and no
  line is pulsed. The acceptance said so and my bench item did not; corrected above.
- **No reset-and-retry inside a wake** after an unanswered first command any more: the
  line has been pulsed and the next wake tries. Accepted.
- **The journal's entry is written at the sleep**, once a boot. `begin()` false is *not
  answered* and is never called twice. `tlsWriteCredential` is judged by the clock.
- **Three older tests of November's stall were moved to the rule.** Read as: what they
  hold about what the modem said is unchanged; which call is named as failed moved.
- **Read and not measured:** the modem after the pulse (radio off at minimum
  functionality; low-power mode by default; whether it sleeps depends on what RTS reads
  through the deep sleep), the least pulse the datasheet allows, and that the modem
  answers a swallowed dial at its own bound at all.
- **Wrong in what it wrote down:** *wake 2114 … on the roof* (the first *next* item).

## Review of 02 (29 December, from the report; the code was not read)

Every box ticked. A second task on the main task's core, above it and the library's
three, asks once a second; the rule is `WakeWatch` in `core/`; the table of calls is in
`core/uplink/call_in_hand.cpp` with a test that fails on a call with no row.

- **The first call of a wake, `begin`, may take 105 s** (three commands and fifteen).
- **One byte crosses the restart**, the call's number, so the journal prints the ceiling
  and not a measurement. Enough.
- **Shared without a lock**: a count around the words, the reader refused where it read
  across a write. A test with a real second thread found none torn. `std::atomic` of a
  word is a call into ESP-IDF in this build and not lock-free as the standard counts it;
  the assertion of it was taken out and the reliance written down. Accepted, and a thing
  to remember if those words ever move to external memory.
- **Two ends in a row**: the third boot does not start the modem, records no uplink, and
  01's sleep puts the modem down by its line. The failure counted is `modem-silent`.
- **Its own limit, said plainly:** a main task blocked with interrupts masked stops the
  second task too. That is what 04 is under it for.
- **It corrected 01**: `getNetworkRegState()` does queue a command.
- **The restart can land in a flash write of the main task's**: a power cut to the
  journal, which is built for one. Accepted.

## Review of 03 (29 December, from the report; the code was not read)

Every box ticked. A power-on lays the wait aside and sends in that wake; a minute between
wakes until a 2xx, three at most.

- **More than the task named, and needed:** the library's own backoff is laid aside at the
  end of each of those wakes, or the wake a minute later would have started the modem and
  sent nothing. The step and the run of failures are kept.
- **A wait the server named is kept** and spends one of the three. **No minutes in
  `saving`.** A set `wake.interval` does not hold them off; a typed `sleep` does.
- **A power-on with a cable in is a person's wake**: nothing laid aside, no minutes, and
  the wake after the cable goes is a watchdog's and keeps its wait. So a unit provisioned
  at the cable is as it was.
- **Any 2xx ends the minutes**, and **a supply that comes and goes calls each time**: the
  two *next* items above.
- Five older tests now say they are about a unit in service; no expectation changed.
- `docs/field.md` is corrected about the reset button, as asked.

## Review of 04 (29 December, from the report; the code was not read)

Every box ticked but *CI green*, written before its checks ran; it merged. The RTC
watchdog at each wake's bound and a minute, set where the bound is set, fed by nothing.

- **Two stages where the task asked for one**: a system reset, and the RTC domain a
  second later. The first keeps RTC memory; whether the second does was read and not
  seen. Accepted.
- **Every `ESP_RST_WDT` reads as it**, the bootloader's nine seconds and the panic
  handler's ten included, and is counted in `wakesMidway`. True of all three.
- **A restart that was asked for and hung is finished by it** and read by who asked.
  Better than what the task said.
- **The slow clock's measured figure is used only upwards**, so the watchdog can be late
  by as much as the oscillator is slow and never early. The assertion holds four times
  the nominal; the boot's line is the real check, and it is the first bench item.
- **Off before every sleep by a call**, on again if the chip refused the sleep. Nothing
  armed between `app_main` and the guard's `arm()`.
- **With a cable in and everything dead** nothing of this pile ends it; the report says
  what is left. A cable to a charger is no USB host.

## Review of 05 (29 December, from the report; the code was not read)

Every box ticked but *CI green*, as 04. `stall modem`, `main`, `all`, `off`; one wake; two
bits of the record of where a wake is; the lines §35 quotes are read out of the document
by the test that runs each stall.

- **`stall modem` waits for a wake that calls the modem** and stays armed through one
  that does not. Right: the other way it would have silently done nothing.
- **Nothing stalls under a USB host or `stay`**, so three steps the earlier tasks wrote
  for the bench could not be walked and were rewritten to say what holds each on the
  host. Read as: those cases (a call ended with a cable in; twice in a row; a raised
  bound) are tested on the host only.
- **A stalled wake says for ever that it was stalled on purpose**, and by which line.
- **What a stall is not:** a main task blocked in a delay is not one blocked inside the
  library. The last *later* item.

## The pile's end

Five of five on `main`. The hang of 27 December has its known way in closed (01), a
second asker over every modem call and every wake (02), the chip's own watchdog under
both (04) and a way to see each work (05); a unit switched on is heard at once (03).
**None of it has been on a board.** The bench list above is what stands between this and
a mast, and the load after the bare reset pulse is the figure to bring back first.
