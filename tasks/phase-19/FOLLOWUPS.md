# Phase 19 — follow-ups

Items for a later task of this phase are tagged with it. Only the reviewer ticks an item.

- [ ] **[later] Session 5's second try** ended *no target: nothing answered on the line* at
  `0x00040000`, with no restart of the radio. Not a WAIT, and seen once.
- [ ] **[later] What the radio writes, and when.** Read for this pile: the clock's file at
  the first clock set after a boot and hourly. Not read: MeshCore's own saves after a
  console line, and whether the wake line (`sensor set walter.wake 1`) is one.
- [ ] **[later] The lost answer at every wake** is still parked for the bench.

## The review of 01, and the unit's word (25 November, evening)

Read: the report (the bound, its deviations, *Not verified here*); `core/swd/dp.h`'s section
and `Dp::transfer`, `waitItOut` and `connect` whole; the hunks of `flasher.cpp`,
`flasher.h`, `radio_update.h` (`kFlashWaited`, `FlashWait`) and `console.cpp`. Not read:
`mem_ap.cpp`'s lines, the tests, the simulated chip, the words. Nothing that holds a
release back. v0.1.14 (6b11a6a) carries it; the unit took it on 25 November at 18:48Z
(offer 45411 and apply 45413 in one wake, 0.1.12 to 0.1.14).

- [x] **[proven on the unit] The scanner flash's first try goes through.** Session 13, the
  first on 0.1.14: *flashing-scanner* 18:53:39Z, *a scanner is there* 18:58:53Z, nothing
  between. Session 14, the second: 19:21:20Z and 19:26:36Z, nothing between. Every session that reached a flash on 0.1.11 and 0.1.12 (2 to 12, eleven of
  eleven) had `scan: swd wait-timeout ... nothing written` about half a minute in.
- [ ] **[next, small] How long the port waited cannot be read from meshmaster.dk.** The
  line is in the unit's journal, at the console and in `rak update status` (deviation 5:
  not in what a session or an apply posts). A report's journal list is the last ten entries
  and a session writes more than ten after its scanner flash; `rak update status` speaks of
  the last flash, which after a session is the golden image's. So the three figures the
  report asks for (is the line there, the milliseconds, how many transfers) are not known
  for session 13. Ways: the last flash *that waited* kept beside the last flash and printed
  with it; or the journal's list asked for by kind. Not written.
- [ ] **[later] So the cause is still a reading.** What is shown: with the WAIT waited out
  the failure is gone. That it was the repeater writing its clock's file after the wake's
  clock set is not shown until a figure near the page erase's time is read.
- [ ] **[none] The bound as built:** 500 ms a transfer (the Product Specification's
  ERASEALL at the internal oscillator's tolerance, with a margin), 30 s a connection, the
  ten back-to-back tries kept in front; no bound of a pass, an apply or a session moved.

## Session 17 (26 November): a stuck session, and the first figure of a wait

Five sessions had been restored on 0.1.14 (13 to 16 and the proof of 15). Session 17 ran
its five steps and ended `stuck`. Read from the unit's report of 18:29Z (jobs 46924 and
46925) and the session's page.

- [ ] **[next] The radio went silent on the link inside the proof, and ran on.** The
  golden image went back, *booting* 18:13:28Z, *proving* 18:13:29Z, **`stuck: the radio
  went silent inside the proving period`** 18:15:24Z, 1 min 55 s in. The repeater itself was
  up: its advert was heard about 18:14Z, and at 18:20:50Z it answered `sensor set
  walter.wake 1` over the mesh through Risskov and raised the Walter's attention. So the
  repeater's side of the link stopped answering while its mesh side worked. Why is not
  known; once in thirteen sessions, the third session in two and a half hours.
- [x] **[seen working] The unit brought it back by itself.** At that attention the
  supervisor found the radio quiet (*lasted 71 s; rung 1, ask again later: did not come
  back; rung 2, a reset pulse: came back*), and the wake took the open session up: *check -
  switch back to the repeater*, *rolling-back*, *flashing-golden*, *booting* (started by a
  pulse on the reset line), *proving*, *done (the health check passed; 182972 ms of
  proving)*, ***session, restored; slot 0; taken up after a restart*** (seq 1659 to 1669).
  The unit checked in at 18:29Z, ten minutes after the request, and ran its reports and
  the repeater's readings. `rak watch`: the radio is healthy; resets 2 of 6 today.
- [x] **[measured] The wait has a figure, and it is a page erase.** Seq 1663, in that
  second flash: *the debug port waited a flash operation of the radio's out - scan: waited
  88 ms at 0x03d000, 3 times*. The Product Specification's page erase is 85 ms. So the
  reading behind 01 holds: the scan meets the repeater erasing a page of its own flash. The
  item above (*how long the port waited cannot be read*) stands for a flash whose line has
  left the journal's last ten; this one was among them.
- [ ] **[later: meshmaster.dk] `/noisescope/17` still says *Stuck … this is a climb*,** an
  hour after the unit's own journal said *session, restored*: nothing tells the server of
  an ending the unit reaches later (seen on 22 November too).
- [ ] **[later] A wake on request took the stuck session up** (on 22 November, on 0.1.10,
  only the timer's wake did). Good; nowhere written down which wakes do.
