# Phase 18 — follow-ups

Items for a later task of this phase are tagged with it. Only the reviewer ticks an item.

- [ ] **[later] A session's later ending is not posted.** Session 1 was `stuck` at 22:40Z and
  *restored* by the unit itself at its next timer wake; the server holds the first
  (`tasks/phase-17/FOLLOWUPS.md`). After 01 the cause is gone; a real `stuck` that the unit
  later mends would still read `stuck` on meshmaster.dk.
- [ ] **[later] A wake a person asked for did not take an open session up; the timer's did**
  (wakes 608 and 609 on 21 and 22 November). Seen once, not read in the code.
- [ ] **[later] The scanner is never given the time**: `rtc:0` in its `info` line and `ts:0` in
  every line of session 1.
- [ ] **[Thomas to decide] 32 kB of posted bodies a wake** (`kWakePostBytes`). Two reports are
  about twenty of them. With several claims a wake that is the bound a busy one meets first.
- [ ] **[later] Whole frames lit across every frequency in session 1**, most likely the unit's
  own LTE (`tasks/phase-17/FOLLOWUPS.md`). A session that wrote down when the modem sent would
  settle it.
- [ ] **[parked] The lost answer.** 02 and the library's task 70 make a lost claim harmless;
  the observations post still loses its answer at every wake. The bench's, when the next
  boards are here.
- [ ] **[03] Nine of sixteen lines of a `hist` never reached the server.**
  Session 1's fifth step: the scanner numbered its lines `seq` 245 to 260 and 261 for *done*;
  the session holds 245 to 251 and 261. The lines came 22 ms apart, about 170 bytes each, which
  115 200 baud carries; what did not keep up is on this side of the UART. The step's result
  says *done, 9 lines* and nothing says that any are missing. The scope steps send a line a
  second and are not known to have lost one (their `seq` was not checked). The scanner's own
  fault in that step is the repeater firmware's pile 3.15. Read in the code on 22 November and
  written as task 03: the port is not read while the step's progress call is out.
- [ ] **[later, meshmaster.dk's] A gap in `seq` is noticed by nobody.** The scanner numbers
  every line, so the server could say *lines 252 to 260 are missing* on the session's page.
  Offered, not written.
- [ ] **[later] A Walter tells no way back, so every reply to it is still flooded.** The library
  can teach a repeater the way home (its task p1.21-71) and the gain is real - a reply that
  takes the hops the request took, instead of being flooded at every repeater that can hear it.
  §6 of the link protocol has no request that sends a PATH packet, so `LinkMesh` takes the
  defaulted member and tells none, and §6.3's reply record cannot say how a reply arrived
  (`via_path` is a path return, not a flood), so the job's log reads *route unknown*. Taking it
  would be a request in §6 and a field in §6.3, which is the design repository's and then a task
  here. **Thirty** of the library's own cases are not run through the link shim for want of it
  (`host_test/CMakeLists.txt`, `LINK_SHIM_SKIPPED`), which is the cost measured: eleven at
  `agent-core` v0.7.7, nineteen more at v0.7.19, where the way home a flood proved, a claim's
  `path.home` and the way back a job with no login tells all ride the same defaulted member.
- [ ] **[later] A Walter hears its own packets relayed and cannot say so.** The library asks
  `IMesh::relayHeard()` whether this board's radio heard its first hop forward a packet it had
  just sent, and reports it as a job's `air` (its task p1.34-99: job 83257 of 17 December 2026,
  twelve packets in three attempts for one answer, ten of them relayed, and seven hours of a feed
  read by hand to find out). The RAK hears all of it. The link protocol has no word for a frame
  the RAK merely overheard: its observation feed is the mesh's own chat and rail R9 keeps that
  out of everything this end writes down, so the word would have to be a counted answer and not a
  line. Three of the library's cases are not run through the link shim for it.
- [ ] **[later] A route survey this unit advertises cannot be scoped.** `route.flood` is the
  fourteenth job type and this unit advertises it (`LinkMesh::supports` answers for the whole
  list), and a survey that names **no** region is run here exactly as the library means it: one
  flooded login in the RAK's own default scope and nothing else on the air. A survey that **names
  a region** - which is what a survey comparing exit nodes does, choosing the smallest scope that
  covers them - is reported `unsupported` with nothing sent, because `IMesh::scopeTheNextFloodAs`
  is the library's defaulted member here. It is not a shortcut: §6.5's `FLOOD_SCOPE` has three
  modes - *ask*, *the default scope*, *no transport code* - and **none that names another region**,
  and the section says in so many words that the RAK derives no key and computes no code of its
  own. So a Walter can send a flood in its repeater's scope or in none, and in no third. Taking a
  name would be a fourth mode in §6.5 and a region key the RAK can derive, which is the design
  repository's and then a task here. Nothing of the library's own suite is skipped for it - not
  one of its cases names a scope - so the cost is not measured by a test but by what a survey of
  meshmaster.dk gets back from this unit.
- [ ] **[later] A `none` job cannot report the repeater's clock.** A CLI reply carries the
  repeater's clock in its leading four bytes and the library reads `MeshReply::tag` for it since
  `agent-core` v0.7.18 (upstream's task p1.36-102), so that a job which made no login still says
  `repeaterClockS`. The link protocol says *0 - a CLI reply carries no tag* for `SEND_CLI` (§6.2)
  and §6.3's `tag` for a text reply is the awaited tag, so what a Walter has is the RAK's
  correlation tag. Taking it is a field in §6.3, which is the design repository's and then a task
  here; one of the library's cases is not run through the link shim for it.
- [ ] **[later] A claim the wake's own room refuses is asked twice.** Since the bump a claim
  whose answer *was lost* is made once more (the library's `mm::answerWasLost`, which reads
  `reachable` false with `httpStatus` 0 as lost), and a call this firmware never began - no room
  left in the bound, the 120-a-minute ceiling, no token - leaves exactly that record. So such a
  claim is asked a second time, refused at the same gate, and `budget`/`no_room` count two where
  one call was wanted. Nothing goes on the wire and the wake ends the same way, so it is a
  counter that reads high and not a fault; the fix is either a `Call` the library cannot read as
  lost, or a word from upstream for *never sent*. Read in the code of the bump (the sync pile's
  task 02) and not provoked in a test: every claim of the wake bench's cases begins.

## A reset pulse that restarted nothing (22 November)

Read in the unit's report of 22 November 01:35Z and in meshmaster.dk's status results of its
repeater. Found while reviewing 01.

- [ ] **[04] Task 01 starts every flashed image by a line nothing shows to work.** The
  supervisor at Bellevue: *the radio went quiet, cured by rung 2, a reset pulse; lasted 71 s;
  rung 2, a reset pulse: done, the radio came back*; *today: resets 2/6*; *the radio restarted
  0 times in the last 600 s (1 in all)*. The radio: `uptimeS` in every hourly status from
  20 November 18Z to 21 November 18:11Z points at one boot, 15 November 21:49Z; at 23:23:41Z
  *uptime 2570 s, booted: 3 (watchdog)*, the watchdog's reset of 22:40:51Z to the second; the
  next boot is the re-flash's, 00:30Z, *4 (software)*. So the pulse the supervisor counted
  restarted nothing and the radio came back by itself. When that evening it went out is not in
  the report: not proof. With 01 alone such a unit's radio stays halted after every flash.
- [ ] **[Thomas] What the line is on that unit.** Two candidates, neither checked:
  `UICR.PSELRESET` not set on the module, so that P0.18 is an ordinary pin; or the wire on
  the adapter. Task 04's first flash says the first; a meter on nRESET during a pulse says the
  second.
- [ ] **[Thomas to decide] Writing `UICR.PSELRESET` where it is not set.** This firmware writes
  nothing in UICR, by rule. A module without it has no pin reset whatever the wire does.
- [ ] **[later] The scanner should say its watchdog's seconds** in its `info` line. Task 04
  holds the number as a constant copied from the repeater firmware's `WDT_TIMEOUT_S`.

## The review of 01 and 03 (22 November)

01 merged 22 November (#90), 03 (#91). Read: both reports' deviations, decisions and what was
not verified; `Flasher::finish()` as 01 left it. Not read line by line: the rest. Six of six
and seven of seven criteria.

- [ ] **[04] 01 does what it was asked and the asking was short of a fact.** Every flash ends
  in a pulse and nothing else; its report names the untested line as its largest assumption.
  The section above is that assumption met.
- [ ] **[none] 01 ends debug interface mode before the pulse** and keeps the spacing rule;
  `Nrf52::systemReset()` is left without a caller, which 04 gives back.
- [ ] **[later] On a build code Fxx module whose firmware does not open its port, 01's pulse
  closes the access port** where the soft reset left it open (its report, deviation 1.3). Said
  at the next flash as *protected*.
- [ ] **[none] 03 counts the moments the port lost bytes, not the bytes:** the driver cannot
  say how many. The ring is `kRxRingBytes`, from the loop's idle plus `kReaderWorkMs`, 50 ms,
  which its report calls a guess. `kLeaseAfterStepMs` is three minutes. Rail R25 holds *no call
  in a step*.
- [ ] **[later] 03's journal entry of a step that lost bytes carries the count and not the
  command** (a slot is 48 bytes); the command is in the entry that opened the step.

## The sync's reading of the server (22 November)

- [ ] **[02] The sync's report says meshmaster.dk hands back *only a lease whose answer it never
  managed to deliver*, and it does not.** `tasks/sync/reports/02.md`, *`holding` in every
  claim*. As built (`src/MeshMaster.Core/Transport/HandedBack.cs`, `Lost`), a claim that
  carries `holding` is handed every job leased to this exit node whose lease is running, that
  has no result and that it did not name. The server keeps no record of an answer that did not
  arrive. With one claim a wake the report's conclusion mostly stands, because the leases of
  the work this firmware keeps outside the library's buffer have run out by the next wake.
  Task 02 makes a wake claim more than once, so it is given the answer: deliverable 11.
- [ ] **[none] The sync itself** (#92, main 2749afd, 104 minutes): the copy at v0.7.7, the two
  signatures, `jobsWaiting` read from a result's reply, the third fixture directory, the
  tool's numbering mended. Five criteria ticked and three bench items open. Read by its report
  only.

## The review of 02 and 04 (23 November)

02 merged 23 November (#93), 04 (#94, main 7e0fe7b). Read: both reports' deviations, decisions
and what was not verified; `Flasher::finish()` and `Flasher::startAgain()` whole. Not read line
by line: the update machine's half of 04, the supervisor, 02's code, the tests. Ten of ten
criteria in each; 02 leaves five bench items. Nothing that holds a release back.

- [ ] **[none] 04 is the task.** A module whose UICR says *no pin reset* is started through
  the debug port and never pulsed; elsewhere the pulse, and after an empty window one look:
  only a core that is still halted is started through the port, anything else is left alone.
- [ ] **[Thomas] One thing in 04 is still a simulation**, and its report says so: that a core
  the pulse did not reach is still halted when the port is opened again twenty seconds later.
  If a unit's wire is dead and its chip does not stay halted, a flash there ends as it would
  with 01 alone: `stuck`, and the supervisor's power cycle. The first flash on the unit says
  which unit Bellevue is; its journal carries UICR's two words, what started the image and what
  the look found.
- [ ] **[later] If that look ever finds a core that is not halted on a unit whose line is
  dead**, the exit to build is the soft reset through the port always, then the pulse.
- [ ] **[none] 04 raised `kRaisedBoundMax` from 60 to 65 minutes** and the session's bound to
  60 min 35 s: the second window and the watchdog's 75 s are counted, not borrowed. A session
  on a unit whose line does not work has three dark stretches where a working one has two.
- [ ] **[none] The line's record grew the pins' retained record by five bytes**, so the first
  boot of the release reads *untried* and a full second of spacing.
- [ ] **[none] 02 names what this firmware holds** (`FirmwareJobs::holdsOutsideTheBuffer`, into
  `ModemUplink::claimJobs`), with tests for a session and an apply whose owed result went
  unanswered: nothing is handed back and nothing begins twice. *No room* is decided where the
  library's bit is written, so a claim the wake cannot hold is not asked and not counted as a
  failure.
- [ ] **[later] Two of the library's seven words for why a wake stopped claiming are held by
  no test here** (*no time* is one), its report's deviation 5.

## The second session, and the first flashes by the new exit (23 November)

Read on meshmaster.dk: jobs 41846 (the radio's apply) and 41878 (session 2), and the unit's
report of 11:47Z (asked for with Thomas's yes). The unit runs 0.1.11+a2e703e and radio
0.1.7+eaa19a7.

- [ ] **[none] The reset line works on this unit.** The journal: *booting the golden image -
  started by a pulse on the reset line; nRESET is on P0.18*. The radio: *uptime 188 s, booted:
  2 (reset pin)*. The apply of 0.1.7 answered two seconds after its reset. So the section
  above (*A reset pulse that restarted nothing*) was not this: on 21 November the chip was
  most likely still in debug interface mode, left there by the exit of that day's flash. Task
  04's way out was not needed here and cost nothing.
- [x] **[05] Session 2 ran no step: its scanner flash failed twelve seconds
  in.** Journal: *flashing-scanner* 11:37:41Z, *flashing-candidate*, **`rolling-back: the
  flasher did not finish`**, *room* 11:37:55Z, *flashing-golden* 11:37:57Z, *booting* 11:44:23Z
  (the pulse), *proving* 11:44:24Z, **`restored`** 11:47:25Z. Nine minutes off the mesh, 0
  lines, every step `notRun`. `rak update`: *the candidate failed its health check (the
  flasher did not finish) and is on the bad list*: the scanner image of 0.1.6.
- [x] **[05] Which step of the flasher failed is stored and printed nowhere.**
  `fail(Reason::kFlashFailed, …, r.step)` puts it in the journal entry's `detail`
  (`radio_update.cpp` ~L642); the journal's print shows a detail for two other reasons only
  (`console.cpp` ~L2905-2914).
- [x] **[05] The failed flash changed nothing on the chip, by the times.** Flashes on this
  unit, in seconds: the scanner image of session 1, 127 kB, 288; the candidate of 23 November,
  424 kB with nearly every page changed, 903; so a kilobyte scanned, programmed and read back
  is about 2.2 s. Session 1's restore (424 kB compared and read back, 127 kB programmed) was
  554 s, which makes the compare and the read-back 0.93 s a kilobyte together and the
  programming 1.27. Session 2's restore was 386 s, and 424 kB compared and read back with
  **nothing** programmed is 392. So the scanner flash of 11:37:43Z failed before it halted the
  core: while connecting, in the checks before the scan, or in the scan's first seven pages
  (twelve seconds is about 26 kB of reading). It left no pulse (`finish(…, false)`), the
  repeater ran on, and the golden image's flash two seconds later met the same chip and went
  through.
- [x] **[05, then the unit] What is not known is whether it will happen every time.** Either it is how a
  chip that a pin reset started answers the first debug session after it (since 01 every flash
  is that), or it was a moment: the application writing its own flash while the scan read, a
  bus that stalled. One failure in one try cannot say. What is wrong either way: the machine
  answered a flash that had written nothing by flashing the whole golden image back (nine
  minutes off the mesh), and put an image on the bad list that was never on the chip.
- [ ] **[none] A wake took what was waiting.** The session, the two reports asked for during
  it, and the hour's status and telemetry all went in the one wake of 11:36Z. An offer and its
  apply went in one wake at 11:03Z (the apply's flash began a minute after the offer was
  stored).

## The review of 05 (23 November)

05 merged 23 November 17:58 CET (#96, main 3269023). Read: its report but for the quoted words;
`RadioUpdate::flashWroteNothing`, `waitBeforeTheSecondTry`, the head of `stepFlashing` and
`fail()`. Not read line by line: the flasher's counters, the console, `firmware_jobs`, the
session's half, the tests. Eight of eight criteria. Nothing that holds a release back. The
three items above marked `[05]` are done by it: a flash that wrote nothing is said, made once
more, and twice ends `refused` with no flash back and nothing on the bad list.

- [x] **[none] My premise in the task was wrong, and the report says so with the Product
  Specification's sentence.** A flash has never left the chip in debug interface mode:
  `finish()` has withdrawn the power-up at the end of every flash, so every flash before 01
  also met a chip in normal mode with its application running. What 01 changed for the path
  before the halt is that a pin reset resets the debug components where a soft reset did not.
  So *the first debug session after a pin reset* is not the difference I took it for, and the
  apply of 11:04Z that worked met the same kind of chip. That makes a moment likelier than
  every time. Not proven.
- [ ] **[the unit] The session's suspects, in its order**, each with the words the journal
  would now carry: the scan's reads stalled by the application writing its own flash (`scan`,
  `swd wait-timeout`); the 300 ms wait for the flash controller before the first read
  (`connect`, `nvmc-timeout`); the SoftDevice's word (`softdevice`, `swd wait-timeout`); the
  power-up's hundred polls. No bound was changed. The next session on the unit says which, or
  says nothing because its first try went through.
- [ ] **[later] `refused` can be said over a radio that is dark.** A first try that halted the
  core and wrote nothing starts the image again; if that start reaches nothing the second try
  is made after `kBootWindowMs` all the same, and if it too writes nothing the run ends
  `refused`, *nothing was touched*, with the core still halted. Nothing was written, which is
  true; the radio is not as the run found it. The supervisor's ladder is what brings it back.
  The ending should say it, or be another one.
- [ ] **[later, not checked] A session's bound is 67 min 25 s now and `kRaisedBoundMax` 70 min**
  (60 min 35 s and 65 before). Arithmetic, not measurements, as the report says. Whether the
  lease meshmaster.dk gives a session is extended far enough by the job's own posts for a
  session of two passes with a second try in each has not been read.
- [x] **[none] A first install whose flash wrote nothing twice ends `refused`**, where it ended
  `stuck` (*no image to return to*). Two tests of pile 5 edited for it. Right: nothing was
  touched.
- [x] **[none] A `refused` for this reason does not stop the wake claiming**; a refusal at the
  machine's own check behaves as it did.
- [ ] **[later] Only the second try's line reaches the server.** 04's look and its three
  findings are still in the unit's journal alone, so a job's page cannot say which of the two
  started an image.
- [ ] **[bench] Three items in `docs/bench.md` §2**: a flash made to fail before its halt (the
  SWD jumper out for the first seconds), the same with the jumper left out, and the jumper out
  after the first write.
- [ ] **[Thomas] The notes pull request of v0.1.11** (branch `release-notes/v0.1.11-run-18`) was
  not merged when 05 landed: `VERSION` is 0.1.11 and the tag exists, so the next release
  refuses until it is.

## An apply that was handed over twice and never run (23 November)

Read on meshmaster.dk, jobs 42288 and 42292, and the unit's page. The unit ran 0.1.11+a2e703e.

- [x] **[next, the unit's record first] The apply of *Offer and apply* in one press was never
  run.** Offer 42288 (Walter 0.1.12+e018a62): taken 18:20Z, *stored as the candidate* 18:24Z,
  865 kB in 14 requests. Apply 42292: made by that result and taken 18:24Z, lease 45 min, and
  on its page *handed over again at 18:24 UTC: the exit node said it did not hold it*. Then no
  result and no heartbeat; it ended at 19:10Z, *took this job and never reported a result*.
  The unit checked in by its timer at 19:24Z on 0.1.11 and ran status, telemetry and
  neighbours. So within one minute the server leased the apply to a claim, then met a claim
  whose `holding` did not name it and handed it over again, and the unit ran nothing. Two
  readings, not told apart from the server: the answers to both claims were lost (the lost
  answer, twice in a row; 70 allows two claims and no third); or the second answer arrived
  and the firmware left the job (the result gate after a download of 14 requests, or the
  *handed over twice is run once* rule meeting the same id). The unit's journal of that wake
  says which. This morning the radio's offer and apply in one wake worked (41815, 41846).
- [ ] **[meshmaster.dk, later] An apply has one attempt and a lease of 45 minutes**, so an
  apply the unit never held is dead before the unit's next hourly wake, and a person presses
  again. The candidate stays on the unit.

## The third session: 05 on the unit (23 November)

Read on meshmaster.dk, `/noisescope/3`, job 42393, and the session's 295 lines. The unit ran
0.1.12+e018a62 (apply and scanner fetch each in a wake of their own, both succeeded), the
scanner image 0.1.7+eaa19a7. Times UTC.

- [x] **[none] 05 did on the unit what it was built for.** *flashing-scanner* 19:54:12;
  **`flashing-scanner: scan: swd wait-timeout at 0x036000, nothing written`** 19:54:44; *a
  scanner is there* 19:59:44; six steps 19:59:47 to 20:04:49; *room: 65536 psram*;
  *flashing-golden* 20:04:51; *booting* 20:14:14; *proving* 20:14:15; **restored** 20:17:16.
  Off the mesh 23 min. The second try cost about forty seconds.
- [x] **[done by phase 19, proven on the unit 25 November; ticked 31 December] It is not a moment: the first try of a scanner's flash has now failed
  in two sessions of two, and the step is the scan.** A read of the scan was answered WAIT
  past the ten retries, 64 kB into the image and 32 s into the flash, with the repeater
  running. That is the report's first suspect: a flash read stalls while the application
  writes or erases its own flash. The apply's flash of 11:04Z and every flash over a scanner
  went through. A candidate in the repeater firmware, not proven: it writes its clock to a
  file once an hour and when a clock is set over the link more than an hour after the last
  write (`src/roles/repeater/clock/ClockKeeper.h`, `kSaveIntervalSeconds` 3600), and the
  Walter sets the clock at every hourly wake. Every such failure is before the halt, so it
  always writes nothing and the second try is the net. A cure is a task of its own: the scan
  waits out a busy flash controller (a bound from the Product Specification), or the core is
  halted before the scan.
- [x] **[none] 03 on the unit:** 259 of the scanner's 260 numbered lines are held (session 1
  lost nine of sixteen in one step); the `hist` step has all sixteen.
- [ ] **[later] One line is missing, `seq` 181**, between step 3's last frame (`seq` 180) and
  `hist`'s first line (`seq` 182). Most likely a frame the scanner sent after the step's clock
  ran out; the step's journal entry carries no count of lost bytes. Not looked into.
- [ ] **[later] The first line of the session is `{"t":"ack","cmd":"\ufffd","ok":false,"msg":
  "unknown command, try: help"}`**: one stray byte reached the scanner before the first
  command, and the page prints it under *Beside the program*. The scanner's clock is still
  never set (`ts` 0).
- [x] **[the unit's report] Why the apply of 18:24Z was never run** (the section above): a
  *Fetch now* was pressed at 20:26Z (reports 42448, 42449) for the journal of that wake.

## The unit's own record of the apply that was never run (23 November)

Read in the unit's report of 21:18Z (meshmaster.dk jobs 42448 and 42449).

- [x] **[none] Both claims' answers were lost; the firmware never held the apply.** `agent
  calls`: *claim, wake 652, at 1795458248* (18:24:08Z) and *claim, wake 652, at 1795458279*
  (18:24:39Z), each *nothing answered, the connection closed before the body was complete*.
  That is the first of the two readings above: the claim after the offer's result, and 70's
  one more claim, and no third. The modem's record of such a call has the shape pile 15 found
  (*the other end closed* at +402 ms, a receive that fails after 30 000 ms). The other six of
  the last eight calls that failed are the observations post, one a wake.
- [ ] **[parked with the lost answer, and it has a price now] An answer lost twice costs an
  apply.** With one claim a wake a lost claim cost an hour. With an apply made by the offer's
  result, two lost answers in a row end the job: the server's lease is 45 minutes, the unit's
  next wake is 60 away, and the job has one attempt. meshmaster.dk's side of it is in the
  section above (*an apply has one attempt and a lease of 45 minutes*).
- [x] **[none] The reset line's record, as 04 built it:** *UICR.PSELRESET says nRESET is on
  P0.18; a pulse was seen to restart the radio*. Radio: *uptime 3838 s, booted: 2 (reset pin)*,
  which is the golden image's start of 20:14Z.
- [ ] **[later] The journal's list in a report is the last ten entries**, so a wake three
  wakes back is not in it; `agent calls` was what answered this.

## Sessions 4 and 5 (24 November)

Read on meshmaster.dk: `/noisescope/4` (restored, `scope 868.618 870.618 0 4.8 1000`: 417
points, 60 frames, 43 227 bytes, no gap in `seq`), `/noisescope/5` (job 43526), and both
sides' code. The unit ran 0.1.12+e018a62. Times UTC.

- [x] **[06] A session that ends `refused` after two flashes that wrote nothing never
  reports.** Session 5: *flashing-scanner* 13:13:34; `scan: swd wait-timeout at 0x036000,
  nothing written` 13:14:07; **`refused: the flash did not begin, twice`** 13:15:01. The
  journal reached the server as progress. The result did not: 05 leaves the session's
  `Refusal` at none (its report, deviation 7), `firmware_jobs.cpp` ~L1928 writes `refusal`
  only when there is one, and meshmaster.dk refuses a `refused` result without it (*A refused
  session names which precondition stopped it*, `NoiseScopeSessionContract.cs` ~L65). The job
  ended an hour later as *took this job and never reported a result*. 05's tests ran against
  a scripted server, and my review read the deviation and did not hold it against the
  contract. Not known yet: what the unit does with a result the server will never take (a
  report was asked for at 14:21Z, jobs 43606 and 43607). The contract needs a word for it, or
  the firmware one of the words there are.
- [x] **[done by phase 19, proven on the unit 25 November; ticked 31 December] The first try is not chance: three sessions of three on 0.1.12 failed at the
  same address, 0x036000, 32 or 33 s after the flash began** (sessions 3, 4 and 5). The
  second try went through in 3 and 4 and failed in 5, which began three minutes after
  session 4 had restored the repeater. So nothing random, and not the repeater's hourly clock
  file (my guess of 23 November): the same point of the scan each time means something that
  happens at that moment or at that page. Not found. The note that reaches the server is cut
  at seventy characters, so the second failure's step and address are in the unit's report
  alone.
- [x] **[none] A scope at the narrowest filter and 417 points went through the Walter whole.**
  3.1 sweeps a second (two segments), 696 bytes a line.

## After session 5, the unit completed no job (24 November)

Read on meshmaster.dk at 15:35Z and in the library. Written here after pile 18's driver had
finished.

- [x] **[06] One result the server would not take held every result behind it.** From 13:15Z
  the unit checked in every hour and took jobs, and nothing came back: Bellevue's status and
  telemetry of 13:24Z *taken once, and no answer came*; the 14:25Z slot expired untaken; two
  reports taken at 15:15Z and unanswered. The library keeps a result that was *not taken* and
  posts the kept ones oldest first, stopping at the first that fails (`JobRunner::flushResults`,
  the exit-node repo's `lib/agent-core/src/JobRunner.cpp` ~L2242); `postJobResult` says yes or
  no, so the door's 400 on session 5's result read as a call that never arrived, at every
  wake. 06 found the same and answers it at the uplink: a 400, a 404 or a 409 is answered
  *taken* to the library and settled in the journal (its report, *Deliverable 6*).
- [ ] **[Thomas] Until the unit runs 06, what frees it is meshmaster.dk's pile 4.48 deployed:**
  the door then takes that result, late, and the kept ones follow at the next wake. Not seen:
  the browser was signed out of meshmaster.dk at 17:34Z.
- [ ] **[the exit-node repo] The library itself still stops at such a result.** A Heltec's
  uplink was not read.

## The review of 06 (24 November)

06 merged 24 November 18:12 CET (#98, main b7adf3d). Read: its report whole. Not read: the
code. Seven of seven criteria. Nothing that holds a release back.

- [x] **[none] `flash` and `journal` are sent, a session's refused ending is exhaustive in one
  test, each failed try has its line and the ending its own sentence**, and the result of
  24 November is the fixture's members and values (the clock and the address are the
  bench's own).
- [x] **[none] My task was wrong about `noMemory`:** the server's list has had it since its
  task 236 (I read the first lines of the list and not its end). Nothing followed for the
  code.
- [ ] **[later] Six refusals of an apply still carry no word** (the slot holds nothing, the
  image does not verify, not this board's, a payload it cannot read): the contract has none
  for them and the server now prints *the unit gave no reason*. The test holds them by name.
- [ ] **[later] One journal note can still be cut:** a panic line off a coredump, a person's
  text of up to 95 characters; it ends in `...` and the result carries it whole.
- [x] **[none] A session posted from the journal says `refused` with its word;** a 401, a 403,
  a 429, a 5xx and no answer stay owed as they were; `JobEntryState` gained `kNotTaken`.
- [ ] **[Thomas] `VERSION` is still 0.1.12 with two notes waiting** (p18-05, p18-06): the notes
  pull request of v0.1.12 is not merged, and a release refuses until it is.
- [x] **[done by phase 19, proven on the unit 25 November; ticked 31 December] Still in no task: the first try of a scanner's flash stops at
  `0x036000` after 32 s, every time.**

## The unit freed itself, and session 5's second try (24 November, read 19:51Z)

- [x] **[none] The kept results filled up and the oldest were dropped.** `resultsDropped` went
  from 0 to 4 at the wake of 16:16Z, the two reports of 14:21Z came back in it, and Bellevue's
  status and telemetry have succeeded every hour since. The session's refused result was one
  of the four. Three hours of readings are missing (13:24Z to 15:25Z).
- [x] **[done by phase 19, proven on the unit 25 November; ticked 31 December] Session 5's two failures, from the unit's journal:** the first try
  *while reading the pages the image covers: the debug port failed (the target kept answering
  WAIT) at 0x00036000*; **the second, *no target: nothing answered on the line* at
  0x00040000.** The radio did not restart between them (its uptime at 15:15Z goes back to
  session 4's start of 13:07:36Z). So the second is not the first again: the port stopped
  answering at all, ten pages further on.
- [x] **[done by phase 19, proven on the unit 25 November; ticked 31 December] The thirty-two seconds are the scan's own speed.** By the flash times
  of 23 November the scan reads a page in about 1.9 s, so page sixteen, `0x036000`, is
  thirty seconds in. *The same moment* and *the same address* are one observation, and
  which of the two it is cannot be told from three sessions.
- [x] **[done by phase 19, proven on the unit 25 November; ticked 31 December] Session 6 (24 November, 20:47Z; restored, six steps run): the first
  try failed at `0x00034000`, thirty seconds in** (*scan: swd wait-timeout*, nothing
  written); the second went through. The four before it failed at `0x00036000`, 32 to 33
  seconds in. So it is not a place in the image: it is a moment, about half a minute after
  the scan begins, give or take a page. Something on the radio happens then.
- [x] **[done by phase 19, proven on the unit 25 November; ticked 31 December] Three more sessions on 25 November (7, 8, 9; all restored): the
  first try failed in each, at `0x00036000` after 32 s, at `0x00029000` after 9 s, and at
  `0x00035000` after 31 s.** With session 6 that is four places and two very different
  moments: neither a place in the image nor a fixed time into the scan. The second try
  went through every time, about five minutes later. Something on the radio's own schedule
  makes it answer WAIT; what it is doing then is still unread.
