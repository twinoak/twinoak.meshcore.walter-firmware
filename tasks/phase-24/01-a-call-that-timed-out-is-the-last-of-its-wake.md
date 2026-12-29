# 01 — A call that timed out is the last of its wake

**Depends on:** — (the library at 0.7.21 is on `main`).
**Spec:** this pile's `README.md`, *What was found*; `components/modem/walter_uplink.cpp` (every `WalterModem::` call; `present()` ~L164, `resetModem()` ~L177, `takeDown()` ~L462) and `walter_tls.cpp` (`open()` ~L100–154, the dial ~L146); `components/modem/include/modem/walter_tls.h` (`kSocketConnectTimeoutS` ~L95–100) and `walter_uplink.h` (*the deadlines, honestly* ~L57–68 and the assertion under it); `components/core/cycle/sleep.cpp` (step 4, ~L257); `components/core/uplink/policy.h` (`kWakeBudgetMs` ~L172, `kModemCallCeilingMs` ~L183) and `policy.cpp` (`takeDown()` ~L461); `host_test/sim/fake_modem.h`; `tools/check_rails.py`; the library at its pin, read only: `managed_components/dptechnics__walter-modem/src/WalterModem.cpp` (`_cmdProcessingTask` ~L1524–1590, `_finishModemCMD` ~L1683–1703, `_processModemCMD` ~L1706–1770, the end of `_processModemRSP` ~L3511–3522, `begin()`'s two ways in ~L4257–4266, `reset()` ~L4352–4372) and `WalterDefines.h` (`_runCmd` ~L259, `_returnAfterReply` ~L273); `docs/cycle.md` (step 10), `docs/field.md`.
**Size:** one session.
**Model:** claude-fable-5-2

## Goal

On 27 December the unit in service dialled the server, got no answer for thirty seconds,
wrote its wake's record, told the radio it was going to sleep and asked the modem to go
down. That last call never returned and the unit stayed awake for forty-six hours. The
README has the reading: a dial that finds nothing runs into two timers of the same thirty
seconds, the library gives up first, the modem's late answer finishes a command nobody is
waiting for any more, and from then on every call into the library waits for ever.

This task takes the known way into that state away, without touching the library: after
a command the library timed out, **nothing more is asked of it in that boot**, and the
modem is put down by the one thing that needs no answer, its reset line. Task 02 is for
the ways in nobody has found yet.

## Deliverables

1. **One door.** Every call into the library from `components/modem` goes through one
   function that knows the call's name, hands the library a response structure, and reads
   how the call ended: answered, refused, or **not answered** (the library's own
   time-out; and a `begin()` that came back false, which has no response to read). A rail
   in `tools/check_rails.py` holds it: no `WalterModem::` call outside the door.
2. **Not answered once, not asked again.** From the first call that was not answered
   until the next boot, no call into the library is made. Everything above reads an
   uplink that is down, with a reason of its own in words (`state()`, the TLS socket's
   `open()`, the policy's result). The rule is logic in `core/` with no ESP-IDF include,
   tested on the host; the fake modem learns to leave one chosen call unanswered.
3. **The modem is reset by its line at that moment**, so that nothing it still had to say
   arrives late. A seam in `interfaces/`, the pin in `components/platform/` where every
   pin is, the pulse the library's own `reset()` gives (read there: the pad's hold off,
   low, 10 ms, high, the hold back on). **Read first and say in the report:** what state
   the modem is in after that pulse with nobody speaking to it (the library sets its own
   belief to minimum functionality after one), from the library and the module's
   datasheet.
4. **The sleep always leaves the modem down.** Step 4 of the sleep: by the modem's answer
   to the take-down where the library may still be asked; by the reset line where that
   call was not answered; by nothing more where deliverable 3's pulse has already done it
   (the line is not pulsed twice in a wake); and by the reset line at a boot
   that is **not** a wake from deep sleep and did not start the library, because the
   modem is not reset with the chip and what it was left doing is not known. A wake from
   deep sleep that did not start the library does nothing, as today.
5. **The modem answers a dial before the library gives up on it.** `kSocketConnectTimeoutS`
   is 20, held by a static assertion at least 10 s under the library's command time-out,
   and the comment above it corrected: thirty was meant to let the modem end a dial and
   did the opposite. Every other figure this firmware hands the modem that is the
   library's time-out or more is found and said in the report.
6. **The unit says it**: an entry of its own in the journal (which call, in which wake,
   that the modem was reset by its line), `lte`, the line `agent calls` prints for the
   call it happened in, and the wake's record where *nothing sent* needs a reason.
   `docs/cycle.md` and `docs/field.md` get the rule in a few sentences each, and
   `walter_uplink.h`'s *the deadlines, honestly* says what happened on 27 December.

## Acceptance criteria

- [ ] With the fake modem leaving the dial unanswered: the open fails, no further call reaches the fake in that boot, the reset line is pulsed once, and the wake reaches sleep (the test's name).
- [ ] With the fake modem leaving the take-down itself unanswered: the reset line is pulsed and the wake reaches sleep (the test's name).
- [ ] A boot that is not a wake from deep sleep and whose uplink step did not run pulses the reset line before it sleeps; a wake from deep sleep in the same case does not (the tests' names).
- [ ] A call the modem answered with an error is not a time-out: the next call is made (the test's name).
- [ ] The month of wakes (`test_wake_month`) is what it was where every call is answered.
- [ ] The rail fails on a `WalterModem::` call written outside the door (shown once in the report, then taken out again).
- [ ] The static assertion of deliverable 5 is there, and the report says what the wake's budget arithmetic (`kWakeBudgetMs`, `kModemCallCeilingMs`) is with it: unchanged, or what moved and why.
- [ ] `tools\verify.ps1` green (rails, host tests, the QEMU boot). CI green.

## What only a board can show

A server address that swallows a connection (task 05 writes the procedure): the dial is
refused after twenty seconds, the wake sleeps, and the radio's own reading of the unit's
load is back at what a sleeping unit draws.

## Out of scope

A watchdog of any kind (tasks 02 and 04). A newer or a changed copy of the library. Why a
dial found nothing on a good signal. A release.
