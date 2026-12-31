# The bench

**One walk, from an empty desk.** Everything four piles of tasks could not check, in the order the
rig is brought up (`spec/SYSTEM.md` §7, and the hardware repository's
`hardware/pcb/BENCH-BREADBOARD.md` §7): the Walter alone, then the UART, the reset line, SWD, the
first flash, **and only then the kill line** — then images, updates, the supervisor, the modem,
HTTPS, provisioning, sleep, and a day of it. A Walter has run a development build of this firmware
and checked in with meshmaster.dk once (23 October 2026, `0.0.0-dev`); the first unit ran `v0.1.0`
at a desk on 6 November — half an hour that found five faults — `v0.1.1` on 7 November, which
gave its radio a golden image and found five more, and `v0.1.2` on 8 November, which ran a night on
its battery and was heard on about every sixth wake. That unit has since taken `v0.1.4` **over
LTE** and kept it (10 November, §18) — but from meshmaster.dk's pages, with nobody at it and nobody
watching, which is a result and not a reading. **No unit has walked this file.** It is what
turns that sentence over, and **`v0.1.4` is the release it is walked with**
([`flashing.md`](flashing.md), [`release.md`](release.md)) — every item added by phases 8 to 11
needs that release or later, and says so. (`v0.1.3` was withdrawn in everything but name: it
cannot start at all - [`flashing.md`](flashing.md), *A Walter stuck on 0.1.3*.)

Walk it in order. A step whose *Needs* are not met is a step that will waste an evening, and a
number written down in step 2 is one step 16 does not have to guess at.

## How to read a step

Every item is a box with four things in it: **what to connect**, **what to type**, **what should
be seen**, and — the one that matters when it goes wrong — **what it means if it is not**. Tick
the box when it is walked, with the date, and write the measured numbers into the item. The
constants those numbers replace are gathered in one table at the end:
[*What to bring back*](#what-to-bring-back).

Two marks:

- ⚠ **can damage something, or lose the radio's identity.** Read the item through before typing
  anything. These are the kill line, opening a protected module, a chip erase by a person, and
  anything that writes the nRF52's flash.
- ★ **the ones that matter most.** Three for the rig itself, and — since phase 4 made this unit an
  exit node — three for the agent. If there is one evening for the rig, these are it:
  1. **§5, the first flash** — `rak flash-test`, then a real image, then the power pulled
     half-way through. The unit exists so that this cannot brick a radio, and a simulator can only
     show that the documents were followed, not that the chip agrees with them.
  2. **§9, the deliberate bad image** — a signed, valid candidate that is broken on purpose: it
     must fail its health check, the golden image must come back, and the broken one must never be
     tried again. That is the whole promise of the project, on silicon.
  3. **§15, a scope on nRESET across sleep and wake** — there must be no edge at all. A Walter
     that glitches the reset line every time it wakes is a Walter that reboots the repeater every
     fifteen minutes, and nothing in a host test can see it.

  And if there is one evening for the agent, these three (`spec/SYSTEM.md` §8; a simulated month
  says all three work, and what it cannot say is whether meshmaster.dk agrees):
  4. **§18, the first heartbeat recognised** — one `agent wake` with the cable in, and the exit
     node's page showing *this* unit, by its repeater's key, asleep afterwards. Everything else in
     §§17–18 is downstream of the server and the unit agreeing about who this is.
  5. **§18, the offer that resumes after a pulled cable** — a download stopped in the middle by a
     wake's budget or by the modem going away, taken up from the stored bytes by the next wake.
     A unit on a mast on a metered SIM will meet this on its first real release; nothing but the
     rig can show that a resumed range and a whole one produce the same image.
  6. **§18, the apply that rolls back on a bad candidate** — the server asked for it, the health
     check refused it, the golden image came back and the page says `rolledBack`. This is §9's
     promise with a server in the loop, and the one place where "the server decides" would be a
     serious finding.

## The walk

| | | Needs before it |
|---|---|---|
| [1](#1-the-walter-alone-on-usb) | The Walter alone on USB | a Walter, a USB-C cable, `esptool` |
| [2](#2-the-pins-and-the-reset-line) | The pins and the reset line | §1, a meter, then a scope, then the RAK wired |
| [3](#3-the-link) | The link (the UART) | §2, the RAK with the repeater firmware |
| [4](#4-swd) | SWD | §2, the SWD lines wired, a scope |
| [4a](#4a-the-radios-base) ⚠ | The radio's base | §4, a factory RAK4630 (RUI3), a release with a `provision` file, the RAK's USB-C |
| [5](#5-flashing) ★⚠ | Flashing | §4, a repeater image, time |
| [6](#6-the-kill-line) ⚠ | The kill line | §§2–5, the kill emulator |
| [7](#7-the-slot) | The slot | §§1–6 |
| [8](#8-images) | Images | §1, a test-key build, a signed release |
| [9](#9-updating-the-radio) ★⚠ | Updating the radio | §5, §8, two releases (one broken on purpose) |
| [10](#10-updating-the-walter) | Updating the Walter | §1, §3, test-key builds as releases |
| [11](#11-the-supervisor) ⚠ | The supervisor | §3, §5, §8, a jumper to the RAK's nRESET |
| [12](#12-the-modem) | The modem | a SIM, an antenna |
| [13](#13-https) | HTTPS | §12 |
| [14](#14-provisioning-and-the-console) | Provisioning and the console | §1 (and §§12–13 for two items) |
| [15](#15-sleep) ★ | Sleep | §1, §3, a scope, an integrating meter |
| [16](#16-a-day) | A day | §15, §12, §14 |
| [17](#17-the-agent) | The agent | §3, a second repeater on the bench; §12 and a token for the uplink's items |
| [18](#18-a-day-as-an-exit-node) ★ | A day as an exit node | §§16–17, a token, a release on the server |
| [19](#19-a-night-that-is-not-silent) ★ | A night that is not silent | §18, the unit on the battery with the cable out |
| [25](#25-what-a-wake-was-doing-when-it-was-ended) | What a wake was doing when it was ended | §18, the cable pulled in the middle of a wake |
| [35](#35-the-bench-stalls-a-wake-on-purpose) ★ | The bench stalls a wake on purpose | §18, the unit at the desk with the cable out; **before any mast** |
| [36](#36-a-wake-that-loses-nothing-to-one-call-at-the-desk) ★ | A wake that loses nothing to one call | §18, §35, the unit at the desk; a clean hour |
| [38](#38-one-connection-for-a-wake) ★ | One connection for a wake | §18, the unit at the desk on the release before this one and then on this one |
| [—](#what-to-bring-back) | **What to bring back** | the numbers, in one table |

The numbers above are this walk's, in walking order; the task files' own section numbers are not
(the kill line moved to §6, where the hardware's bring-up puts it, and everything after it shifted
by one). Each task's report says the same items under *Not verified here*;
`tasks/phase-3/reports/06.md` maps every one of them to a step here.

## 1. The Walter alone on USB

Needs: a Walter, a USB-C cable, `esptool` on the laptop (`pip install esptool`), the images from
`out/images/` of a local `tools/verify.ps1` or the CI artifact.

- [ ] **Flash the factory image** (task p0-01). The module's USB-C is the ESP32-S3's own USB; hold
  the module's BOOT button while plugging in if the port does not appear. Then, from the
  repository root (README.md *Building it* has the same command):

  ```
  esptool --chip esp32s3 --baud 921600 write-flash --flash-mode dio --flash-size 16MB 0x0 out/images/twinoak-walter-factory.bin
  ```

  `esptool` **4** spells it `write_flash --flash_mode dio --flash_size 16MB` and refuses the line
  above; `esptool version` says which is installed ([`flashing.md`](flashing.md), *The Walter*).

  Open the port at any baud (USB Serial/JTAG ignores it). After a reset the console prints
  `twinoak-walter 0.0.0-dev` on its own line, then the `heap:` line (the item below), then
  `running from ota_0 at 0x010000 (3072 KB), ota state undefined (...)`, then
  `image descriptor at <address>: role manager, board walter, band
  lte-m, version 0.0.0-dev, link 1.3` (task p0-02), then `boot 1: power-on reset`, `the boot
  record starts here (a power cut, or the first boot)`, `type 'help' for the commands` and a `> `
  prompt (task p0-03; until it, the last line was `console on USB; nothing to do yet - idling`).
  `--flash-mode dio` is esptool's way in; the image's header says QIO and the bootloader
  switches to it (`sdkconfig.defaults`).

- [ ] ★ **The image starts at all, and the model said it would** (task p11-01). This is the first
  item of the walk since v0.1.3, because v0.1.3 is the image that never got this far: it was
  signed, verified and correctly flashed, and every boot of it ended in `assert failed:
  esp_startup_start_app app_startup.c:86 (res == pdTRUE)` - ESP-IDF could not create the main
  task. Before flashing a build, ask the model:

  ```bash
  python tools/heap_at_start.py --build-dir /build/fw     # in the container; ends "verdict: FITS"
  ```

  Then flash it and look for **the banner**. A banner means the main task exists and `app_main`
  ran - and since task p11-04 every release has already shown that much in the pinned image's
  QEMU, so a board that does *not* print it is a disagreement between the part and the emulator
  and not a surprise about the build; no banner, with the ROM's `rst:0xc (RTC_SW_CPU_RST)` lines repeating, means the image could
  not start and the model was wrong - which is a finding about `tools/heap_at_start.py` and
  `docs/ARCHITECTURE.md` §14, not about the board. Write down the first boot's lines either way.
  (An image flashed by cable has no rollback: a unit flashed with one that cannot start restarts
  until another image is flashed over it.)

- [ ] ★ **The `heap:` line, against what the model said** (task p11-02). The second line of the
  boot is the board's own account of the heap, and it is how the model is checked against a real
  start rather than against QEMU:

  ```
  heap: 39864 bytes free, largest free block 18432 (internal, 8-bit), the main task's 16384-byte stack already taken ('heap')
  ```

  **Those two figures are the expectation**, and they were measured rather than predicted: this
  firmware, this build, booted in the QEMU the pinned image ships, read at the instruction after
  that `printf` (task p11-02's report has the gdb script). The model's own *what the main task
  leaves behind* line says 47 136 and 21 504, which is the same arrangement 7 kB earlier - at the
  moment the main task is created, where its recording stops - and FreeRTOS's idle and timer
  tasks, the task watchdog and `app_main`'s first lines (the USB console among them) are the
  difference. The free figure **moves with every release**: it was 33 872 up to v0.1.9, task
  p17-01 freed 11 608 bytes of `.bss` and p17-02 spent 5 904 of them on the PSRAM, so **the next
  release's line should be about 5.7 kB higher than v0.1.9's and not lower** - which is the item
  below. So:

  | the board says | what it means |
  |---|---|
  | within a few hundred bytes of **39 864 / 18 432** | the model is right on silicon as well; write both numbers down |
  | a kilobyte or more either way | QEMU and the part do not agree about something. Not a reason to stop, but a finding: say what it read, and `ARCHITECTURE.md` §14 and `tools/heap_at_start.py` are what have to account for it |
  | a largest free block **under 16 384** | stop. The image started, so a block was found - but on this part the arrangement is tighter than the model's, and the next release's margin is not what it says. The ROM revision decides `dram0_rtos_reserved_start`, which moves the DIRAM heap's top; keep ESP-IDF's own `heap_init` region table (it prints at `debug`) and hold it against §14's four regions |

  Then `heap` on the prompt. The same two figures, the least free since this boot (at a fresh boot
  it is the free), and the main task's stack - **16384 bytes, N never used**, where QEMU's N at
  this point is 14 776. If `N` ever comes back near 0, the 16 KB stack is not generous and
  whatever made it look spare is what to doubt.

- [ ] ★ **No kilobyte lost against the release before, with the PSRAM switched on** (task p17-02).
  The release that carries the PSRAM is the first since v0.1.9, and switching `CONFIG_SPIRAM` on
  costs **5 904 bytes of static DRAM** - which only fits because task p17-01 freed 11 608. So the
  one thing a board can say about the whole of pile 17 is this line, read on the same board,
  before and after: flash the release before it, write the `heap:` line down, flash the new one,
  and read it again. **It must be higher, by about 5.7 kB**, and the largest free block must be
  the same 18 432. A line that is *lower* than the release before it means the arrangement on
  silicon is not the model's and the next release's margin is not what §14 says - which is a
  finding about `tools/heap_at_start.py`, and the figure to put beside it is *the tightest is
  N bytes* from the build's log (6 348 for this one, against 12 252 with the PSRAM off).

- [ ] **The PSRAM, proved by a Walter with no radio at all** (task p17-02; `docs/console.md`,
  `heap room`). The module is an N16R2 and has 2 MB of quad PSRAM, and **no test anywhere in this
  repository can bring one up**: QEMU has none, so this item is the first proof that the chip
  answers. The room of a NoiseScope session is the only thing in this firmware that ever uses it,
  and `heap room` takes that room by the same function a session does. Three commands, in order:

  ```
  > heap
  > heap room
  > heap
  ```

  What should be seen:

  | | |
  |---|---|
  | the first `heap` | a `psram:` line reading **`not brought up in this boot`**. Nothing of the boot asked for it, which is the point: an ordinary wake must not |
  | `heap room` | `room: 65536 psram of 2097152; internal <free>, block <block>; least <least>`, then `65536 bytes, external, written and read back; given back now`. **2097152** is the figure to hold: it is the chip answering with its own size |
  | the second `heap` | `psram: 2097152 bytes, 2097152 free (a session's room is all that is ever in it)` - the whole of it back. The four internal figures above it must be where the first `heap` left them, bar the usual drift |

  What it means if it is not:

  | | |
  |---|---|
  | `psram: none found - it was asked for in this boot and did not come up` | the chip did not answer in quad mode at 40 MHz. The board boots and runs and its sessions get 8 192 bytes - which is the fall-back working - but this module is not the N16R2 the datasheet says, or its PSRAM is dead. Write down what `heap room` printed: it falls back to task p16-03's own line, `8192 of 27472, …`, with no word about a PSRAM in it |
  | the room line says `psram` but the second `heap` is short of 2 MB | something is holding external memory that should not be. Rail R24 says only the room ever asks; a leak here is a bug in `giveStepRoom` |
  | `heap room` prints the small room's line on a board whose first `heap` said *not brought up* | the pattern failed: the chip came up and did **not** hold what was written to it (a dead address line is the commonest). The fall-back is correct behaviour; the module is not |
  | the **first** `heap` already says `2097152 bytes, … free` | something in the boot brought the PSRAM up. That is deliverable 2 of task p16-05 broken, and `sdkconfig.defaults` (`CONFIG_SPIRAM_BOOT_INIT`) and rail R24 are where to look |

- [ ] **A wake with no session is as long as it was, and says nothing about the PSRAM** (task
  p17-02). `stay off` with no session open and no job to run, then let three wakes go by (or
  `sleep now`). Each wake must take **the same time it took before this release** - write the
  figure from §15 or §16 down and compare - and no line of the boot, the wake or `journal` may
  mention a PSRAM. Then `heap`: still `not brought up in this boot`. A wake that is measurably
  longer means the memory is being mapped where nothing asked for it, and the battery pays for it
  every fifteen minutes.

- [ ] **A reset runs the same image** (task p0-01; S-6). Press reset, or unplug and replug, three
  times. Every time the same banner and `running from ota_0`, and the ota state is `valid` from
  the first boot on: the factory image's OTA data is blank, and the bootloader's first boot writes
  `ota_0` an entry of its own in the state *valid* (`bootloader_utility.c`, `set_actual_ota_seq`:
  "Set actual ota_seq=1 in otadata[0]" in the bootloader's log) - never *new*, the only state it
  turns into a trial. (Task p0-01 predicted `undefined`; task p2-04 read the code and corrected
  this line. `undefined` would only show on a slot whose entry was erased after the first boot.)
  If the second boot ever says `aborted` or falls to the bootloader's `No bootable app
  partitions`, the premise in `tasks/phase-0/reports/01.md` (rollback) is wrong and the
  self-update (task p2-04, §10) must be re-read against what the board does.

- [ ] **Nothing else on the pins** (task p0-01, until task 03). With a meter: GPIO1 (nRESET), 2
  (SWDCLK), 4 (SWDIO), 5 (KILL), 7 (TX) read as inputs (high-impedance, pulled by nothing of ours)
  after boot. Task 03 owns their rules; this only confirms that task 01's image drives none of them.

- [ ] **A released factory image says on the console what its manifest says about it** (task
  p0-02). **This is no longer a gate on a release, and it is still the only thing that reads these
  lines off silicon.** Since task p11-04 the dry run boots that very file in the pinned image's
  QEMU before anything is signed, and refuses it unless it reaches `app_main`, prints the banner
  with the version being released in it and prints the `heap:` line (`tools/release/boot_gate.py`,
  [`release.md`](release.md) *The boot gate*) - so a release no longer waits for a person at a
  desk, and what a person at a desk adds is the part an emulator cannot: the real ROM, the real
  flash, the real USB and the figures of the two items above. Take the `release-*` artifact of a
  *Run workflow* dry run (or `out/release/` of a local `tools/verify.ps1`), flash the
  `-factory.bin` with the `esptool` line in its `NOTES.md`, and hold what the console prints
  against the files beside it:

  ```
  python spec/tools/manifestref.py descriptor twinoak-walter-<tag>-factory.bin
  sha256sum -c SHA256SUMS
  ```

  The console's third line is `image descriptor at <address>: role manager, board walter, band
  lte-m, version <the manifest's version>, link 1.3` — the same role, board, band and version the
  descriptor and `manifest.json` give. Everything here is checked on every build except that a
  board flashed with the released file boots and prints it: that is what only a Walter on a desk
  shows.

- [ ] **A release's OTA image is not for esptool** (task p0-02; checked properly in phase 2, task
  04). `twinoak-walter-<tag>.bin` is written into the *other* application slot by a running Walter,
  not flashed at `0x0`. Nothing on the bench needs it yet; it is listed so that nobody flashes it
  to `0x0` and concludes the release is broken.

- [ ] **The console answers** (task p0-03). After the banner the port prints `boot 1: power-on
  reset`, `the boot record starts here (a power cut, or the first boot)`, `type 'help' for the
  commands` and a `> ` prompt. `help` lists seven commands; `status` says `radio power: on` and
  `next reset: allowed now` after the first second; `reboots` shows one entry. Press reset: `boot
  2: reset pin reset` and `reboots` shows two, the newer first, the older with how long the first
  run lasted. `reboot` on the console: the next boot says `boot 3: software reset, asked for on
  the console`. Unplug and replug: `boot 1` again and `the boot record starts here` — RTC memory
  does not survive a power cut.

- [ ] **`trust` names the release key** (task p2-01; the key was made 2026-10-20). On a normal
  build the console prints `ed25519 self-test (RFC 8032 test 1, and one bit changed): passed,
  <n> ms` — **write `<n>` down**: it is the first measurement of TweetNaCl's Ed25519 on the
  ESP32-S3, and a `FAILED` here means the vendored arithmetic is wrong on the board's compiler —
  then `trust: 1 key this build accepts a release signed with: 73efdd383a957596`, and the boot
  lines carry no `WARNING`. `trust: none: no update will be accepted (keys/release-keys.txt names
  no key; ...)` was the state before the key existed and would be again if that line were lost: a
  unit that accepts nothing, which is safe and useless. If a board on the bench is ever flashed
  with a test-key build (`tools/verify.ps1 -TestKey`), its banner says `+TESTKEY`, the fourth
  boot line is a `WARNING` and `trust` lists `c17969deb0026955`: never leave such a build on a
  unit that goes out.

- [ ] **The published release, flashed from the files a person downloads** (task p7-01). Not
  `out/images/` and not a workflow artifact: the five files of
  [*Releases* → *Latest*](https://github.com/twinoak/twinoak.meshcore.walter-firmware/releases/latest),
  downloaded as anybody would. Before flashing anything, check them where they landed —

  ```
  sha256sum -c SHA256SUMS
  python spec/tools/manifestref.py verify dad705e5374be34b9c42528a3b1215cc30deb1d575d2ed19e7645defcae2f1fe manifest.json
  ```

  (that hex is the public half in `keys/release-keys.txt`, key id `73efdd383a957596`; the same
  thing with the file rather than the hex is `python tools/release/verify_release.py <the
  directory>`). Then flash `twinoak-walter-v0.1.4-factory.bin` with the `esptool` line in the
  release's own body and read three lines: the banner's version is **`0.1.4+<sha7>`** with that
  commit's seven characters, `self status` says `ota_0` and **`valid`**, and `trust` says
  **`1 key … 73efdd383a957596`**. That is the whole point of the release: a board flashed by cable
  with it can take every later one over LTE.

- [ ] **[`flashing.md`](flashing.md) walked by a person, with nothing else open** (task p7-01).
  The guide is one page and claims to take a module out of its box to a unit checking in. Follow
  it top to bottom — the Walter, the RAK by cable, provisioning, `agent wake`, the page — and
  **correct it where it is wrong** rather than working around it: it is the only document here
  written for somebody who has not read the rest, and a session cannot tell whether it is enough.

- [ ] **A release taken over an older one by cable, on a unit that is already a unit** (task
  p8-06; the first unit, which is at `v0.1.2`). This is the item that says a factory flash is
  **safe on a unit in service**, which every sentence about updating by cable rests on. Before:
  `get` (how many of the keys are set), `image list` (what the store holds, with the candidate's
  hash), `rak update status` (the 6 November story and its last state), `image bad`. Then the
  `esptool` line of [*Releases* → *Latest*](https://github.com/twinoak/twinoak.meshcore.walter-firmware/releases/latest)'s
  `-factory.bin` ([`flashing.md`](flashing.md), *A unit at 0.1.0*), and afterwards:
  the banner says **`0.1.4+<sha7>`**, `self status` says `ota_0` and `valid`, and **all four
  readings above are unchanged** — the same keys set (a secret still answers `set`, never its
  value), the same images in the store with the same hashes, the same journal with the same last
  state, the same bad list. One key lost, one image gone or one journal entry missing is a finding
  against the partition table and against `tools/check_partitions.py`, which is the check that
  allows the file to be published at all. Nothing about this can be seen on a host: the promise is
  about where the flash tool stops writing.

## 2. The pins and the reset line

Needs: the Walter on USB, a meter, then a scope, then the RAK4631 on the RAK19001 with the UART,
nRESET and SWD wired through 470 Ω and 2.2 nF (`BENCH-BREADBOARD.md` §3 and §4). **The kill
line is §6**, after the first flash, because that is where the hardware's bring-up puts it. The
firmware's side is `components/core/board/radio_pins.cpp`; the rules are `ARCHITECTURE.md` §2,
and what the host tests proved is in `tasks/phase-0/reports/03.md`.

- [ ] **The safe state at boot** (task p0-03). With the meter, after boot: GPIO1 (nRESET), 2
  (SWDCLK), 4 (SWDIO), 5 (KILL), 6 (spare), 8 (RX) are high-impedance; GPIO7 (TX) reads high
  through the chip's weak pull-up (tens of kΩ to 3.3 V: a meter on it shows 3.3 V, a 10 kΩ to
  ground pulls it well below 1 V). `pins` on the console agrees: six `input`, TX `input pull-up`,
  all `released`. In the first 200 ms after boot `status` would say `unknown (the rail is
  settling)`; by the time a terminal is open it says `on`.

- [ ] **The power-up glitch is the ESP32-S3's, not ours** (task p0-03). With the scope on nRESET
  and the RAK wired: power-cycle the Walter. nRESET dips low for tens of microseconds at the
  Walter's power-up (the S3's glitch on GPIO1–14, `BENCH-BREADBOARD.md` §6 caveat 3; through the
  bench core's 10 k/100 nF it may only reach about 1 V) and the radio may restart once. After that
  nRESET, SWDCLK and SWDIO sit undriven for as long as nothing is typed. Expected; not this
  firmware's doing, and the first `rak reset` waits a full second after boot because of it.

- [ ] **`rak reset`** (task p0-03). Scope on nRESET: one low pulse of 100 ms (up to about 10 ms
  longer: a FreeRTOS tick), from the nRF52's pull-up level down to near 0 V and back to the
  pull-up level — **never above it**: the pin is open-drain and there is no code path that drives
  it high. The radio restarts once (its console prints its boot banner). Type `rak reset` twice
  quickly, or `rak reset` then `rak reset` within a second: the console prints `waiting <n> ms:
  two resets are a second apart`, the second pulse comes a second after the first ended, and the
  radio does **not** land in its UF2 bootloader (no USB drive appears on the RAK's port, Serial1
  keeps answering).

- [ ] **What the chip says about its reset pin, and what a pulse really does** (task p18-04). With
  SWD wired: `rak swd id` prints `UICR.PSELRESET: 0x…, 0x…` and either *the pin reset is enabled*
  with the pin it is on — a provisioned RAK4630 reads `0x00000012, 0x00000012`, nRESET on P0.18 —
  or *NO pin reset: nRESET is on no pin*, which is a module no pulse can start and which this
  firmware then flashes through the debug port instead. **Write down which this board is.** Then
  `rak reset` with the RAK's own console open: if the pin reset is enabled and the line is wired,
  the RAK prints its boot banner and `rak status` afterwards says `booted: 2 (reset pin)`. A
  module whose UICR says *enabled* and whose radio does **not** restart is the unit at Bellevue as
  21 November read it: the wire, or the adapter, and the meter on nRESET of the item above is what
  settles it. Either way `rak watch` then says what this unit has seen of its line — *a pulse was
  seen to restart the radio*, *to restart nothing*, or neither yet.

## 3. The link

Needs: the Walter on USB with §2 walked, the RAK4631 on the RAK19001 with the repeater firmware on
it, and the UART wired through both bulkhead filters — D-sub 8 and 9, 470 Ω and about 2.2 nF per
line (`BENCH-BREADBOARD.md` §3): Walter GPIO7 → RAK `Serial1` RX (P0.15), Walter GPIO8 ← RAK TX
(P0.16), the adapter's J4/J5 jumpers on 1–2. Both consoles open: the Walter's on its USB-C, the
RAK's on its own. The firmware's side is `components/core/link/client/`, the protocol is
[`spec/LINK-PROTOCOL.md`](../spec/LINK-PROTOCOL.md), what the host tests proved is in
`tasks/phase-1/reports/02.md`, and the commands are in [`console.md`](console.md).

This is the first time either firmware's codec meets the other's: until now both have only passed
the same fixtures.

- [ ] **`rak hello`** (task p1-02). Prints `protocol 1.0` from a repeater built against link 1.0
  and `protocol 1.1` from one built against 1.1 - the minor the **RAK** chose, which is the
  highest both ends know (§5.1) - then `role 1 (repeater)`, `slot 0`, `max payload 240`, a
  `boot_id`, the RAK's firmware, board and upstream versions, the band on its own line (task
  p8-05: `band 868`, or `band: not said (a 1.0 radio)`), and its capability bits by name. Hold
  them against what the RAK's own console says (`stats-core`, its banner): the same version, the
  same board. Then `rak ping` — the nonce comes back, the uptime grows between
  two of them, `1 attempt` — and `rak status`: its uptime, why it booted, its clock, its flags and
  `link errors 0`.

- [ ] **`rak cli get radio`** (task p1-02). The reply is the line the RAK's own console would have
  printed for `get radio`. Try one the mesh refuses but this link does not (§5.7: `stats-core`),
  and `rak cli reboot` — no answer, the console says that is expected, and the RAK restarts.

- [ ] **`rak power` and `rak env`** (task p1-02). Three channels with the shunts already applied:
  panel positive into the charger, battery negative while discharging, load positive. Against a
  meter on the battery: the sign and the order of magnitude. `rak env` within a degree of the room.

- [ ] **A reset of the RAK by its own button** (task p1-02). `rak events` then shows the boot —
  `boot (seq 0): reset 2 (reset pin)` with the new `boot_id` — and the RAK's clock is set straight
  afterwards: `rak time` says `time state 2 (set over this link since boot)`. There is no time to
  give yet on a Walter with no modem (phase 3), so what sets it on the bench is `rak time set
  <epoch>` from a person; after that, `rak hello` says the clock has been set and `rak status`
  agrees.

- [ ] **NoiseScope on the RAK** (task p1-02, §9). With the scanner firmware flashed instead of the
  repeater: `rak hello` takes three seconds, fails with *the link is down*, and then says *the
  radio is running the scanner: scanner (text)*. `rak text` shows its `{"t":...}` lines — at least
  the `info` line that answered the probe, and a `stat` line within ten seconds. `rak ping` is
  refused without sending a frame. `rak reset` puts it back to *unknown*, and with the repeater
  firmware on it `rak hello` answers again.

- [ ] **Through both filters, an hour of `rak ping` once a second** (task p1-02). From a laptop
  script on the Walter's console, or `rak status` before and after: **no retries counted** and no
  dropped frames (`status`'s link line: `retries 0, timeouts 0, drops 0`). A retry here would mean
  the 470 Ω and 2.2 nF are taking the edges off 115200 baud, and the baud rate is the thing to
  change (§1 is frozen).

- [ ] **An attention wakes the Walter** (task p1-02, §8). With the RAK's admin command that asks
  for the Walter (or a battery low enough): `rak events` shows `attention`, with its reason and
  `repeat` counting up if the Walter was not listening at once. Deep sleep is phase 3's, so what
  this shows now is only that the event arrives and the two zero bytes before it are not mistaken
  for a frame.

- [ ] **A wake a person asked for, inside a wait** (task p14-06). This is 13 November 2026's
  *Wake it up* (meshmaster.dk job 28399), reproduced and then not reproduced, and it needs the
  release that carries p14-06 on the unit. Three steps, in order:

  1. **Leave a wait behind.** `set server.url https://127.0.0.1:1` (a host that refuses), then
     `agent wake` — it must fail — then `set server.url` back to meshmaster.dk's. `agent state`
     must now read a `hold … ms left` of thirty seconds or more. Do **not** wake again by hand.
  2. **Sleep and have the radio raise reason 4.** `sleep 900`, and while the board is down press
     *Wake it up* on the unit's page (or type the RAK's own admin command that asks for the
     Walter). The board should come up on the line within a few seconds of the event.
  3. **Read it at the console.** Expected in the boot's own lines and in `agent state`:

     ```
     agent state: restored across the last sleep (…)
       version 1; backoff 30000 ms, 1 consecutive failure(s) …; 30 s owed before the sleep, 12 s away, by the radio's uptime
       12 s of a wait was laid aside: a person asked for this Walter
     ```

     — and a heartbeat **on the wire in that same wake**: `wake`'s newest entry reading `-S-` or
     `MS-` and not `---`, and the unit's page on meshmaster.dk showing a check-in dated then.
     Before this release the same walk gives `no sleep this end could measure`, `---`, and
     nothing on the page until the timer wake a quarter of an hour later.

  Then the same walk with the **battery-low** attention (reason 2) instead, or any reason that is
  not 4: the wait must be *spent by the sleep* rather than laid aside — `agent state` reading
  `N s away, by the radio's uptime` with N near the sleep's own length — and only a sleep shorter
  than the wait should leave `wake` saying `a wait still owed, N s (the time away: the radio)`.

- [ ] **The radio restarted while the board slept: the wait is owed whole** (task p14-06). With a
  wait owed as above, `sleep 900`, and while the board is down pull the RAK's power for a moment
  (or let an update restart it). At the next wake `agent state` must read `nothing could measure
  how long this board was away` and the wait must be owed whole — the radio's `boot_id` changed,
  so its seconds are not the same seconds. **This is the honest answer and not a fault**; it is
  the one case left where a wait outlives a sleep for want of a measure.

## 4. SWD

**⚠ the protected-module item: opening one erases the radio's identity, and is a person's job.**

Needs: the Walter on USB with §2 walked, the RAK4631 on the RAK19001 powered, SWDCLK and SWDIO
wired — D-sub 4 and 5, Walter GPIO2 and GPIO4 — first with short wires, then through 470 Ω and
2.2 nF on each line (`BENCH-BREADBOARD.md` §4), then through the real bulkheads; a scope with two
channels. The firmware's side is `components/core/swd/` (the wire and the debug port), the
simulator every line of it was written against is `host_test/sim/swd_target.cpp`, and what the
host tests proved is in `tasks/phase-1/reports/03.md`. Arm's ADIv5 (IHI 0031G) is cited beside
every number; the nRF52840 Product Specification ("Debug and trace") gives the clock its range,
0.125 to 8 MHz, which is why the default is 125 kHz and not the 100 kHz the plan said.

- [ ] **`rak swd connect` prints `DPIDR 0x2ba01477`** (task p1-03): `revision 2, part 0xba, DPv1,
  designer 0x23b (Arm) - the nRF52840's`, then `power-up: debug and system domains acknowledged
  (CTRL/STAT 0xf0000000)` (the four top bits: both requests and both acknowledges; `READOK` may
  add `0x40`), then `power-up request withdrawn: the radio leaves debug interface mode`, then
  `pins released` with the counters: expect `4 transfers` or so and `0 WAIT retries, 0 faults, 0
  parity errors`. First with short wires, then through 470 Ω and 2.2 nF on each line, then through
  the real bulkheads: the same lines every time. The RAK's repeater firmware keeps running
  throughout (its console still answers): nothing here halts the core. **Why this matters:** the
  host tests show the protocol is right bit for bit against a simulator written from the
  document; only a chip shows the document was read correctly.

- [ ] **The sample point and the ceiling** (task p1-03). Scope on SWDIO and SWCLK during `rak swd
  connect` at the default speed. In the acknowledge phase (right after the request's park bit)
  the RAK's edges on SWDIO should follow SWCLK's rising edges by under 2 µs through the filters,
  and be settled well before the *next* rising edge — that is where this firmware reads them (the
  end of the low half). Then raise the speed until `connect` fails and record the ceiling: the
  half-period is `kDefaultHalfPeriodUs` in `components/core/include/core/swd/wire.h` (no console
  setting yet — phase 3's settings task adds one); 3 µs is 167 kHz, 2 µs is 250 kHz, 1.5 µs is
  333 kHz, and the lower bound of 1 µs is 500 kHz. Predicted: near 300 kHz through the filters,
  the turnaround into the acknowledge failing first. Note the ceiling and the first symptom
  (`no target`, `protocol error` or `parity error`) here.

- [ ] **With the RAK unpowered: "no target", and nothing is back-fed** (task p1-03). Kill the
  rail with the emulator or pull the RAK's power, wait for `status` to say `radio power: on`
  (the firmware believes the rail is on when the kill line is not driven; here it is wrong, which
  is the point), and `rak swd connect`: `error: rak swd connect: no target: nothing answered on
  the line` within a few milliseconds, `pins released`, and the RAK's 3.3 V rail stays at 0 V
  throughout (the SWD lines are driven for 226 clocks per attempt, two attempts: about 3.6 ms of
  current through 470 Ω into a dead chip's clamps, which is what the series resistor is for).
  Then with the RAK powered but its SWD lines disconnected: the same `no target` (the Walter's
  input floats at the park bit's level; if it reads `protocol error` instead, that is a floating
  input reading low and is also acceptable — the report says why both are refusals).

- [ ] **The radio's current after `rak swd connect`** (task p1-03). The nRF52840 is in debug
  interface mode while a debugger holds `CDBGPWRUPREQ`; the command withdraws it before releasing
  the pins. With a meter on the RAK's supply: the current after the command is back to what it
  was before it. If it is not, note it here: phase 2's flasher ends with a reset pulse anyway, but
  `rak swd id` (task p1-04) must not leave the radio drawing more.

- [ ] **`rak swd id`: the chip, and — above all — its variant** (task p1-04). Expected, on a
  RAK4630 that answers:

  ```
  DPIDR 0x2ba01477 (the nRF52840's)
  control access port: IDR 0x02880000 (Nordic); protection: open
  memory access port: IDR 0x24770011 (Arm, class MEM-AP; the Cortex-M4's AHB-AP)
  chip: nRF52840, variant AAF0, flash 1024 KB = 256 pages of 4096 bytes (INFO.FLASH 1024 KB)
  device id <16 hex digits>
  core: running
  ```

  **Write the variant down here: ______.** It is `FICR.INFO.VARIANT`, the build code; `AAF0` is
  revision 3 (build code Fx0), which ships with access-port protection on unless `UICR.APPROTECT`
  holds `0x5A` — the module batch decides, not the board (`BENCH-BREADBOARD.md` caveat 6,
  `PROJECT-KNOWLEDGE.md` §6), so the first production module gets the same command. Two numbers
  the documents did not give and the simulator had to take from Arm's Cortex-M4 TRM and Nordic's
  register table: the AHB-AP's `0x24770011` and the control port's `0x02880000` — if either
  differs, note it; the firmware insists only on *class MEM-AP* and *designer Nordic* and prints
  the rest. The RAK's own console keeps answering throughout: the command halts nothing. The flash
  size says `1024 KB`; a module that says otherwise is not the one the flasher is written for.

- [ ] **If `rak swd id` says `protection: PROTECTED`: stop.** The command then reads nothing
  else and says: *opening a protected module erases it whole (bootloader, SoftDevice, identity,
  UICR): a bench procedure for a person*. That procedure is `BENCH-BREADBOARD.md` caveat 6 —
  CTRL-AP `ERASEALL` with a debug probe, nRESET **released** until `UICR.APPROTECT = 0x5A` is
  written, then a full reflash of bootloader and SoftDevice — once per module, never this
  firmware's. Note here which modules arrived protected. (And a module whose firmware opens the
  port at run time — rev 3 with `0x5A` in UICR — is protected again from a reset until that
  firmware has run: `rak swd id` after `rak reset`, within the first milliseconds, may say so.
  Try it, and note whether it does: the flasher (task p1-05) halts a running core because of
  it.)

- [ ] **`rak swd mem 0x10000100 2` prints `00052840 41414630`** (task p1-04): `INFO.PART` and
  `INFO.VARIANT`, the second being the variant as ASCII, first character in the top byte
  (`41 41 46 30` = `AAF0`). **`rak swd mem 0x00026000 4`** prints the start of the application's
  vector table — the initial stack pointer (`2000....`) and the reset handler (`000.....`, odd),
  if MeshCore's application sits at `0x26000` after the S140 SoftDevice as the flasher assumes;
  blank (`ffffffff`) means no application there, and the flasher's region table (task p1-05) needs
  the real address. **`rak swd mem 0xE000EDF0`** prints `DHCSR` with bit 17 (`S_HALT`) clear and
  bit 24 (`S_RETIRE_ST`) set on a running core: `0x0100000x`. **`rak swd mem 0x50000000`** says
  `FAULT ... at 0x50000000`: nothing lives there, and the access port's error response is read
  and cleared, after which the next command works.

## 4a. The radio's base

**⚠ erases the radio whole: RUI3, any identity it had, UICR. A person's command, once per
radio, naming the radio (`spec/SYSTEM.md` S-5a).** Phase 6, task 03 walks this with the rig; this
is the walk.

Needs: §4 walked (`rak swd id` answers through the filters); a **factory RAK4630 with RUI3** on the
production chain — the LTE box's D-sub to the LoRa box's, through the bulkheads, as in the field
(the hardware repository's `walter-swd-bench/README.md`, *What you need*); a repeater release
that carries the board's `provision` file, pushed with `walterctl.py push --as base` (§8) **or
fetched from the server with `fetch <base-url> base`** (the item below, task p20-02), and its
`swd` image pushed `--as candidate`; the RAK's USB-C and a laptop for the end. The firmware's side
is `components/core/provision/` over the door of `core/nrf52/provision_door` (task p5-02); the
session, line for line, is `provisioning.md` *A factory radio*, and what the host tests proved —
every factory state, every refusal with nothing written, a power cut at every operation — is
`tasks/phase-5/reports/03.md`.

**The same command has a second way in since 22 December 2026** (task p20-03): the device id typed
on meshmaster.dk and carried by the job `twinoak.fw.provision`, which runs this same sequence on an
open access port only. Walk this section first, with the cable, on the first radio: §18's own item
(*The radio's base from meshmaster.dk, with no cable at all*) is the job, and it is the one that
proves a factory radio on a mast needs no visit.

- [ ] **The base into the store with no `walterctl` at all** (task p20-02): `lte up`, then
  `fetch <base-url> base` with the repeater release's base URL. Expected: *into the base of slot 0
  … checks 1 to 4 and 5p, the provision file*, both 5p lines passing, and
  *is the board's base; 'image list' shows it*. Then `image list` and `image verify base` must say
  exactly what a `walterctl push --as base` leaves — the same SHA-256, the same bootloader address,
  the same S140 version — which is the one thing to compare if a radio provisioned from a fetched
  base ever behaves differently from one provisioned from a pushed one. **Write down how long the
  download took: ______.** (§13 must be walked first: this needs the uplink up.)
- [ ] **`rak provision check` on the factory radio.** Expected: the base's line (`bootloader
  0x000f4000, S140 6.1.1`, with the real base's byte count and *check 5p again … ok* — **write
  down the milliseconds**, which is 5p over ~450 KB of HEX out of the Walter's flash); `battery:
  unknown … accepted` (RUI3 answers no POWER_GET); `swd: DPIDR 0x2ba01477; control access port IDR
  0x02880000; protection: open` or `CLOSED`; on an open radio `chip: nRF52840, variant AAF0:
  improved APPROTECT …` and `device id <16 hex digits>`; on a closed one `link: no application
  answers HELLO`; and `next: rak provision <that> confirm`. **Write down the variant and whether
  the port was open or closed: ______ / ______.** This is `spec/SYSTEM.md` §10.2's first half,
  and `PROJECT-KNOWLEDGE.md` wants it. A variant the table does not know is said here (*the
  command would be refused at step 3*), with nothing erased: stop, and extend
  `core/provision/variant.h` with its source before anything else.
- [ ] **The typed line, and the seven steps.** Type exactly what `check` said. Expected, one line
  per step as each ends, then `rak provision: PROVISIONED slot 0: device id …, variant …, base
  sha256 …, port after the reset open; N s in all`. **Write down the time of each step** — the
  simulator predicts, at 125 kHz with a real ~180 KB base, about 21 s for the write (447 µs a
  word) and 40 s for the verify (866 µs a word), under a second for the erase (tERASEALL 169 ms
  typical, polled every 10 ms), 1.6 s for the reset and the bootloader's `kBootloaderSettleMs`,
  and the base's 98 passes over its ~450 KB of HEX out of the Walter's flash on top (invisible on
  the host; `image verify base`'s milliseconds ×98 is the estimate): **about a minute and a
  half, and a stop after step 4 is a sentence, not a hang.** On a locked radio step 3 comes after
  step 4 (the identity is readable only then). If the port was closed and reads *still closed
  after the erase and one soft reset*, note it: that is a part the Product Specification's
  model does not cover.
- [ ] **The port after the reset — §10.2's second half.** The `[7/7]` line says `the port after
  it open, NRFFW[0] 0x000f4000` or `CLOSED`. **Write it down: ______.** Closed on an `AAF0` part
  means the RAK bootloader in the release does not copy `UICR.APPROTECT` into `APPROTECT.DISABLE`
  at start-up (it was built with an MDK older than 8.45.0): the radio works, the flasher cannot
  reach it, and `rak update --first-install` will refuse the chip as *protected* until the
  repeater firmware's release carries a bootloader that does. That is a finding for the repeater
  repository, not a failure of this command.
- [ ] **The RAK's USB-C on a laptop: a UF2 drive appears.** The bootloader waits in DFU mode with
  no application. (Unplug it again before the next item: the Walter's debug port and a DFU over
  USB are two masters.)
- [ ] **`rak watch` says the slot awaits its first install**, and `status` says `radio health:
  awaiting its first install`. Leave the unit for a few heartbeats (`rak ladder` asks now): no
  rung is climbed, no reset pulse, no kill — the radio is silent by design.
- [ ] **`rak update --first-install`** with the candidate pushed: the flasher accepts the chip
  (`SoftDevice` where the profile says, the settings page erased and written), the radio boots the
  application, the health check passes, *done*. `rak watch` no longer says *awaits*. **Write down
  how long the first install took: ______.**
- [ ] **The same command again, on a radio that now has an identity.** `rak provision check`
  names it by its device id (the port is open); typing that line erases the application and its
  identity with the radio, which is what naming an open radio consents to. Only if the radio is
  disposable (`bench.local.json`, phase 6).
- [ ] **No watchdog reset anywhere in the run, and `boot` says so afterwards** (task p8-01; the
  **release** build of v0.1.1 or later, and a spare radio — there is nothing to see here on a
  radio already provisioned). Steps 5 and 6 are about a minute of unbroken SWD traffic with a
  real ~180 KB base, and before v0.1.1 nothing on that path let the idle task of the core run:
  the task watchdog (30 s, panic) would have reset the Walter in the middle, exactly as it did to
  `rak update --first-install` on 6 November. So: watch the seven step lines come out **with no
  reboot between them**, and then run `boot` — it must say `power-on` or `software`, never
  `watchdog`. **Write down the time of steps 5 and 6 again here**, beside the base's size: the
  pauses cost about 10 ms per kilobyte of base written and the same again verifying (the
  simulated figure is 0.5 s of pause on a 48 KB base), so the measured write should be a few per
  cent slower than task p5-03's prediction and no more.
- [ ] **A power cut in the middle, if a radio can be spared:** pull the Walter's USB during step 5.
  Expected afterwards: `rak provision check` says *protection: CLOSED* on an `AAF0` part (something
  is in flash, `UICR.APPROTECT` is not `0x5A` yet) and `next: rak provision locked confirm`; that
  line finishes it. On a legacy part the port reads open and the line is the device id again.

## 5. Flashing

**★ one of the three that matter most. ⚠ writes the radio's flash.**

Needs: §4 walked (`rak swd id` answers through the filters), the RAK's own USB console on the
laptop, a repeater image for the RAK (phase 2's `rak flash`, or a UF2 to load over USB), and
time: a full flash at 125 kHz is minutes (`tasks/phase-1/reports/05.md` gives the budget). The
firmware's side is `components/core/flasher/`; the simulator it was proved against is
`host_test/sim/nrf52_chip.cpp`, down to the two bootloaders' `bootloader_app_is_valid()`. **This
is the most important bench session of the project**: the unit exists so that this never bricks a
radio, and the simulator can only show the documents were followed, not that the chip agrees.

- [ ] **`rak swd id` first; note the variant; stop if *protected*** (task p1-05; §4's items). The
  flasher refuses a protected chip before touching anything, but the point of this line is the
  person, not the firmware: a protected module is a bench procedure (`BENCH-BREADBOARD.md` caveat
  6), not a flashing session.

- [ ] **Note the RAK's identity and one setting from its USB console** (task p1-05): `get
  public.key` and `get name`. These live in the file system at `0xED000`, above the application
  region's end; after everything below they must be what they were.

- [ ] **`rak swd mem 0x00003004 3` prints `51b1e5db 00026000 ....00b6`** (task p1-05): the
  SoftDevice's information structure — the magic, S140's size `0x26000` (where the application
  begins and the profile says it does), the firmware id `0x00B6` of S140 6.1.1. A size other than
  `0x26000` means the module carries another SoftDevice and the flasher refuses it (`the SoftDevice
  does not end where the profile's application region begins`); note the numbers here either way.
  Also `rak swd mem 0x000ff000 3`: the bootloader's settings record as the RAK arrived — expect
  `00000001 ffff00ff 00000000` (bank 0 valid, CRC check off, size 0: a UF2 install) or `00000001
  ffff00ff <size>`; `ffffffff ...` means the page is erased and `000000ff` that an earlier flash was
  interrupted. Write it down.

- [ ] **`rak flash-test confirm`: passes; the RAK still boots what it had** (task p1-05; the
  word is task p3-03's). Expected: the
  `swd:` session lines, then one line per page for the scan (`reading the pages the image covers:
  page 1/2`, `2/2`), the write (`erasing, writing and verifying the pages: page 1/2`, `writing
  and verifying the first page: page 2/2`), the read-back, then `rak flash-test: done in <ms> ms: 2
  pages (0 skipped, 2 written in place, 0 erased, 0 retries), 2 erases, 2048 words written, <n>
  read`, `UICR.PSELRESET: nRESET is on P0.18`, `the radio was started by a pulse on the reset line;
  the next reset pulse waits out the spacing`, `pins released` - and, on a module whose
  `UICR.PSELRESET` says there is no reset pin, `the pin reset is NOT enabled on this module` and
  `the radio was started by a reset through the debug port` in their place (task p18-04). **Write the time down** — it is the first measurement of a page write and an
  erase through the real wire. The RAK restarts (its USB console shows a boot) into the firmware it
  had; `rak hello` answers with the same version; `get name` is unchanged. If the command says
  `the last two pages of the application region are not blank`, the RAK's application reaches
  `0xEB000` — note the address it prints and do not force it; the region table is right, the image
  is just large. A `retries 1` or a failure `a page did not verify` names a page that would not
  take a write: note the address.

- [ ] **A flash made to fail before its halt, and what the journal then says** (task p18-05).
  **The only destructive thing here is nothing**: the point of this item is that a flash that got
  nowhere changes nothing. With SWD wired and a candidate in the store, type `rak update` and
  **pull the SWD jumper (SWCLK, J4/J5 on the adapter) for the first few seconds of it** - during
  the `swd:` session lines and the first *reading the pages the image covers* lines, which is
  before the core is halted - then put it back. Expected, in this order:
  `update: flashing-candidate: the flash did not begin: once more after a pause`, a pause of five
  seconds, and then the flash again from the beginning, going through. The run ends `rak update:
  done:` and the radio never leaves the air: its own console keeps answering throughout, because
  the core was never halted. Then `rak update status` carries the line that says what failed -
  `flashing-candidate: the flash did not begin: once more - while <step>: <status> at 0x…; nothing
  was written` - and **the step and the status are the measurement to bring back**: on the wire
  they will be the debug port's (`connect`, `scan`), and which one tells a jumper pulled from the
  thing the unit at Bellevue met on 23 November. Pull it and leave it out: the second try fails
  too, the run ends `error: rak update: the flash did not begin, twice (…)`, nothing is flashed
  back, `image list` shows the candidate **not** on the bad list, and the radio is still serving.
  Put the jumper back and type `rak update` again: it runs. ★ **If instead the first try gets as
  far as *erasing, writing and verifying the pages* before the jumper comes out**, the chip *was*
  changed: the golden image is flashed back (`rak update: restored: the candidate's flash failed
  (…) and is NOT on the bad list`), which is nine minutes and the behaviour this task kept - note
  which of the two happened, because the two sentences are the whole of what this task is for.

- [ ] **A WAIT waited out, and the line that says how long** (task p19-01). Nothing destructive
  here either, and **it is the unit at Bellevue that answers this one**, not a bench: the next
  NoiseScope session or radio update after the release either has no failed first try - *a scanner
  is there* about five minutes after *flashing-scanner*, with no `the flash did not begin: once
  more` between - or it fails and `rak update status` (and the job's page, through the unit's
  report) carries **the line that says how long the port waited**: `the debug port waited a flash
  operation of the radio's out - scan: waited 91 ms at 0x036000, once`. Three things to bring back:
  whether the line is there at all (a flash that waited for nothing writes none, and that would
  mean the scan never met a WAIT and the reading was wrong); **the milliseconds**, against
  tERASEPAGE's 85 ms and the 500 ms bound (`core::swd::kWaitBoundMs`) - a figure near 85 is the
  radio erasing one page, a figure at the bound is something else; and **how many transfers
  waited**, because one is a single operation and many is a file system at work. On a bench the
  same thing can be provoked by hand: `rak flash-test confirm` while the RAK's own console is made
  to write its settings (`set name …` on the radio) should show the line with a small figure.

- [ ] **Flash a repeater image; the RAK restarts into it, not into its UF2 bootloader** (task
  p1-05; phase 2's `rak flash`, or until then a UF2 over USB plus `rak swd mem 0x000ff000 3` to
  see what the bootloader recorded). After the flash: `rak hello` shows the version flashed; the
  RAK's USB console answers `get public.key` and `get name` with what they were in the second item;
  `rak swd mem 0x000ff000 3` shows `00000001 ffff00ff <size of the image>`. Had the radio come up
  as a UF2 drive instead, the settings page is what to look at first: the flasher's record is the
  one the bootloader's own UF2 path writes, and a bootloader that refuses it is not one of the two
  read for this task (`core/flasher/bootloader_settings.h` names them) — note its version (the
  RAK's bootloader prints it on its USB drive's `INFO_UF2.TXT`).

- [ ] **Pull the Walter's power half-way through a flash; the RAK stays in its bootloader; flash
  again: it completes and boots** (task p1-05). With the stock bootloader the RAK shows a UF2
  drive on its USB (no valid application, no timeout); with OTAFIX it advertises BLE DFU instead
  and shows no drive (its README: no valid application defaults to OTA). Either way `rak hello`
  gets no answer and `rak swd mem 0x000ff000 1` reads `000000ff`: bank 0 invalid, which is the
  state the flasher put it in before the first erase. Then `rak flash` again: the scan finds the
  pages already written, writes the rest, and the counts show fewer erases than the first time.
  The RAK boots the image; identity and name unchanged. Do it twice: once with the power pulled
  during the pages, once in the last seconds (during the read-back or the settings write).

- [ ] **Double-tap the RAK's reset afterwards: the UF2 bootloader still works, and a UF2 of the
  stock firmware still installs** (task p1-05). The flasher never wrote the bootloader's pages,
  the MBR parameter page or UICR; this shows it. Then flash the repeater image back with `rak
  flash` and check `rak hello` once more.

- [ ] **Time a full flash; find the fastest SWD speed that still verifies** (task p1-05). The
  report predicts the budget at 125 kHz from the simulated clock (so many transfers a word, three
  reads of every page, 85 ms an erase); write the measured time here beside the image's size.
  Then raise the clock (`kDefaultHalfPeriodUs`, as in §4's ceiling item) and repeat until the
  read-back or a page's verify fails, and note the fastest setting at which the whole flash still
  verifies — which may be lower than §4's ceiling for `connect`, because a flash is a million
  transfers and the rarest bit error counts.

- [ ] **A build code Fxx module after an interrupted flash** (task p1-05; §4's protected item).
  Only if the variant is `AAF0` or later: with the application gone (the previous item's half-way
  state), does `rak swd id` still say `protection: open`? The flasher halts a running core instead
  of resetting it because a reset may close the port on such a module until *some* firmware has
  written `APPROTECT.DISABLE`; whether the bootloader alone does that is what this shows. If it
  says *protected*, the module cannot be re-flashed by the Walter after an interruption without a
  power cycle and a bootloader that opens the port — note it, loudly.

## 6. The kill line

**⚠ takes the radio off the air.**

Needs: §§2-5 walked, and **only now** the kill emulator (`BENCH-BREADBOARD.md` §5 - an LED and a
resistor in phase 1, the P-FET switch in phase 2), which is the order the hardware's bring-up puts
it in (`BENCH-BREADBOARD.md` §7 item 5: "Only now add the kill emulator"). A scope with two
channels and a meter on the LoRa 3.3 V rail. The firmware's side is
`components/core/board/radio_pins.cpp` rules 3 and 4; what the host tests proved is in
`tasks/phase-0/reports/03.md`.

**Why the mark.** A kill of a module that is mid-write to its own file system is the one way this
firmware could damage something it is not meant to touch, and nothing in it can know whether the
radio is mid-write. Keep the kills short, and never walk this section on a unit in service.

- [ ] **`rak kill 5`** (task p0-03; five seconds needs no `confirm`, and more does - task
  p3-03). With the LED emulator first (`BENCH-BREADBOARD.md` §5 phase
  1), then the P-FET switch: scope on TX (GPIO7), nRESET and SWDCLK against KILL (GPIO5). TX
  drops from its pulled-up high to floating (a 10 kΩ to ground on it would show it) and nRESET,
  SWDCLK, SWDIO are undriven **before** KILL rises; KILL is high for 5 s and then floats (it never
  goes low-driven: the 100 k pull-down on the A-board's Q3 gate is what takes it down); the LoRa
  rail falls and returns by itself. While it is down nothing is back-fed: the rail sits at 0 V, not
  at a diode drop (about 0.6 V would mean something of ours is pushing current into the radio).
  After it, `status` says `pins: power on` and TX is pulled up again. `rak kill 0` and
  `rak kill 31 confirm` are refused with the bounds and touch no pin, and `rak kill 31` without
  the word is refused by the parser before that (task p3-03).

- [ ] **Reset the Walter while a kill is in progress** (task p0-03). `rak kill 30 confirm`,
  then press
  the Walter's reset within those 30 s: the kill line floats the moment the S3 resets, the rail
  comes back by itself, and the new boot says `boot n: reset pin reset`; `status` says
  `pins: power on` after 200 ms. Nothing of ours holds the radio off across a reset.

- [ ] **The numbers that replace the placeholders** (task p0-03). With the scope on the LoRa rail
  during `rak kill 1`: how long after KILL rises the rail is below the nRF52's brown-out level
  (about 1.7 V) and below 0.5 V, with the radio in its normal receive load and with it idle; and
  after KILL falls, how long until the rail is steady at 3.3 V. Replace `kKillTiming` in
  `components/core/include/core/board/radio_pins.h` (min, max, settle) — the host tests and
  `help` follow — and note the measurements in this file.

## 7. The slot

Task p1-06 adds **no bench step**, and that is its result. A unit has one radio, slot 0, and every
`rak …` command means that slot without saying so; the dual adapter it makes room for does not
exist, and the firmware constructs no object that can steer one (`ARCHITECTURE.md` §2 rule 6). Two
lines are worth typing once while the rig is up, because they cost nothing:

- [ ] **`rak @0 hello` prints what `rak hello` prints, to the byte**, and `rak @1 hello` answers
  *error: slot 1: this adapter has 1 radio, so slot 0 is the only one* — with no frame on the
  UART and nothing on the seven pins. `rak @2 hello` is refused by the parser instead.

- [ ] **Every other item of §§1–6 behaves as it reads.** Nothing in task p1-06 changes a pin, a
  timing or a command's output except `rak flash-test confirm`, whose first line now begins
  `flash-test: slot 0, rak4630-single, …`.

When a dual adapter is built, this is where its bring-up goes: the selector programmed with a
scope on SWDCLK and nRESET (a window of 100–500 µs, two edges, and *no* reset at either module's
pin), the power-on default read back as module A, and `rak @1 hello` answering from the second
radio. None of it is verifiable today.

## 8. Images

From task p2-02 (`docs/ARCHITECTURE.md` §6, `docs/console.md` *Loading a radio image over USB*).
Needs: a Walter on USB, `pip install pyserial==3.5` on the laptop, and a **test-key build** of this
firmware (`tools/verify.ps1 -TestKey`, flashed as §1's first item) together with a repeater release
signed with the specification's public test key — the dry run `tools/verify.ps1` leaves in
`out/release/` is one, for the *Walter's* own image; a repeater release has to come from the
repeater repository's own dry run, or be made by hand with
`python spec/tools/manifestref.py` over a repeater image. A normal build accepts only a release
signed with the release key (`keys/release-keys.txt`), which is the point of the fourth item
below.

- [ ] **The store says what it is, on a board.** `image list` on a fresh unit prints the layout —
  `2 slots x 3 images of 815104 bytes (199 sectors)`, `plus one base of 655360 bytes (160 sectors)
  a slot`, `6242304 bytes of a 6291456-byte partition, 49152 left` — then `slot 0, rak4630-single`
  with three `empty` lines and `base       empty`, then `slot 1: no radio in this adapter`. The
  boot lines have gained `image store: rakfw at 0x630000 (6144 KB), …`. If either says something
  else, the partition table and the firmware disagree and nothing below is worth doing.

- [ ] **`walterctl.py push --as golden` on a test-key build, and `image list` shows it.** With the
  release directory on the laptop:

  ```
  python tools/walterctl.py push --port COM7 --as golden <release-dir>
  ```

  It prints the file it is sending, then `stored as the golden image`. Then on the console:
  `image list` shows `golden  repeater rak4630-single 868 <version>, <n> bytes at 0x00026000,
  sha256 …`, the commit it was built from and the key id `c17969deb0026955`; and `image verify
  golden` answers *the SHA-256 is the one in its record* — **write down how many milliseconds it
  took**, because that is the first measurement of reading 250-odd KB back out of the Walter's
  flash and hashing it on the ESP32-S3, and the radio's update (task p2-03) pays it before every
  flash.

- [ ] **A second push is refused, and a candidate is not.** `--as golden` again answers *the golden
  image is already there: it is replaced by a promotion, not by a load* (S-5), and `image verify
  golden` still passes — the refusal touched nothing. `--as candidate` with the same release
  succeeds, and `image list` then shows the same image twice in different areas.

- [ ] **A normal build refuses the same push at check 1, and `trust` says why.** Flash a build made
  without `-DTWINOAK_TRUST_TEST_KEY=1`; `trust` prints the release key's id (`trust: 1 key this
  build accepts a release signed with: 73efdd383a957596`, since 2026-10-20) and **not** the
  specification's test key, and the push ends with *check 1, the signature: the key id names no key
  this build trusts* — with nothing stored and no sector erased. A unit in service accepts a
  release signed by the release key and nothing else, which is the point.

- [ ] **Pull the Walter's power during a push.** Mid-transfer (a release of a few hundred KB gives
  a comfortable window), unplug the USB. Afterwards: the console comes up, and `image list` shows
  the slot either **empty**, or **empty with a half-finished transfer** (`a transfer of sha256 …
  stopped at N of M bytes (it can be resumed)`), or — if the slot had an image before — **nothing
  in between**: never a record over bytes that are not its own. Then run the same `walterctl.py
  push` again: it says `the Walter already has N of M bytes; sending the rest` and finishes, and
  `image verify` passes. Try it two or three times at different points.

- [ ] **The console comes back by itself.** Start a push and kill `walterctl` (Ctrl-C) in the
  middle. The port is silent for twenty seconds — that is the transfer waiting — and then prints
  `image receive: the other end went quiet: nothing stored` and a prompt. Typing `image list`
  works again.

- [ ] **`image erase`, and what it will not erase.** `image erase candidate` answers *candidate:
  forgotten in slot 0* and `image list` shows it empty; `image erase golden` is refused by the
  parser (*the golden image is not erased*). `image bad` says *no image has failed a health check
  on this unit* — task p2-03's update is what puts a hash there.

- [ ] **A push to `@1`.** `image receive candidate @1` answers *error: slot 1: this adapter has 1
  radio, so slot 0 is the only one*, and nothing on the port changes. The areas for slot 1 are in
  the partition all the same, which is what `image list`'s last lines say.

- [ ] **A whole repeater release pushed in, timed** (task p8-02; the **release** build of v0.1.1 or
  later, which is where the fix is). This is the item v0.1.0 failed on 6 November: the transfer's
  answers went out through the console's LF → CR LF, so the answer naming chunk 10 arrived
  corrupted and the push stopped at `no answer to type 0x03 seq 9`, four times. Push a real
  repeater release's `swd` file — 400 kB and more, **about 1,740 chunks**:

  ```
  python tools/walterctl.py push --port COM7 --as candidate <release-dir>
  ```

  Expected: `the console: protocol 2` on the second line, then a progress line every tenth of the
  file, then `stored as the candidate image`. **Write down the wall-clock time of the whole push**
  and the file's size: it is lock-step, one 240-byte chunk and one acknowledgement at a time, and
  the laptop's end waited out its whole 5 s reply timeout for every one of them until 6 November —
  two and a half hours for one image. **Seconds, not hours** is the answer this item is for; a push
  that takes minutes means the laptop is waiting on something and the figure is worth bringing back
  either way. Then `image verify candidate` passes.

- [ ] **The same push into a Walter still at 0.1.0, with nothing typed** (task p8-02; needs a
  second Walter, or this one re-flashed to v0.1.0 by cable and then back — only worth doing if a
  0.1.0 unit is at hand). `walterctl` reads the version off the console's ready line, which on
  0.1.0 names no protocol, and says *a Walter at 0.1.0 or older: taking its console's CR LF back
  out of its answers*. Expected: the push **finishes**, more slowly, and `image verify candidate`
  passes. `--undo-crlf` must not be needed; if it is, the ready line could not be read and that is
  worth knowing. Against a v0.1.1 Walter, `--undo-crlf` must be **refused**: *this push was set up
  for protocol 1 and the hello says 2*.

- [ ] **`walterctl.py push --as base` of a real release, over the cable** (task p5-01;
  `spec/FIRMWARE-MANIFEST.md` §4a, `spec/SYSTEM.md` S-5a). With a repeater release that carries a
  `provision` file — the real base: the MBR, SoftDevice S140 6.1.1 and the bootloader, ~450 KB of
  Intel HEX:

  ```
  python tools/walterctl.py push --port COM7 --as base <release-dir>
  ```

  It prints the file it is sending, then `stored as the base`, and then *nothing is written to a
  radio by this: that is `rak provision`, typed by a person*. **Write down how long the push took**:
  it is three times the bytes of a radio image and the first measurement of one.

- [ ] **`image list` shows the base with the right bootloader and SoftDevice.** The `base` lines
  say `the board's base, <n> bytes, sha256 …, bootloader 0x000f4000` and `S140 6.1.1, <n> bytes of
  flash, <n> UICR words, the MBR's parameter page at 0x000fe000`. If the bootloader's address is
  not `0x000F4000` or the SoftDevice is not S140 6.1.1, that release's base is not the one this
  firmware's board profile was written for and `rak provision` (§17) must not be run with it.

- [ ] **`image verify base` passes after a power cycle.** Unplug and replug the Walter, then
  `image verify base`: the SHA-256 is the one in its record, **and** `check 5p over the stored
  bytes: a base for rak4630-single (0x00026000 to 0x000ed000), bootloader 0x000f4000` with the same
  flash byte count and UICR word count as the record's. **Write down the milliseconds**: §4a's
  rules are read over ~450 KB out of flash, twice, and task p5-03 pays that before it writes
  anything to a radio.

- [ ] **`image erase base`, and the base again.** `image erase base` answers *base: forgotten in
  slot 0*; `image list` shows `base       empty`; `image verify base` says *there is no image in
  that slot*. Push it again and it is back. (The base is the one thing in the store a command may
  erase besides a candidate and a scanner image: nothing depends on its being there.)

Nothing here flashes a radio or writes a chip's UICR: putting a stored image on the RAK is §9's,
and giving a factory radio its base is `rak provision` — task p5-03's, and a person's.

## 9. Updating the radio

**★ one of the three that matter most. ⚠ writes the radio's flash.**

From task p2-03 (`docs/update.md`, `docs/console.md` *The radio's update*). Needs: §5 walked (a
real flash through the wire, the bootloader starting what was flashed), §8 walked (a repeater
release in the store), the RAK's own USB console on the laptop, and **two repeater releases
signed with the key this build trusts** - a good one and, for the second item, one that is valid
and signed but **broken on purpose**: a build whose link never comes up (the repeater repository
can make one by leaving the link task out, or by a `fw_version` in the descriptor that is not the
one the firmware reports). On a test-key build both are signed with the specification's test key.
With task p1-05's flashing session this is the one that matters most: the host tests prove the
procedure against a simulated radio that misbehaves on cue; only a RAK can show that a real
repeater boots inside the window, takes the clock, and stays up for the period.

- [ ] **The good path, watched.** With the golden image from §8 running on the RAK and a newer
  release pushed `--as candidate`: `rak update`. Watch the lines: `check -> flashing-candidate`,
  the flasher's pages, `-> booting: flashed; the radio was reset`, `-> proving: the radio
  answered` (within seconds of the reset: **write down how long**, that is `kBootWindowMs`'s
  bench number), then nothing for the proving period (three minutes today: `rak ping`'s cadence
  is inside it), `-> committing: the health check passed`, `-> done`. Afterwards `image list`
  shows the new version **golden** and the candidate slot empty, `rak hello` its version, `image
  bad` empty, and the RAK's own console `get name` / `get public.key` what they were in §5.
- [ ] **A broken candidate rolls back, and is never tried again.** Push the broken release `--as
  candidate`; `rak update`. It fails proving - `booting -> rolling-back: no HELLO inside the boot
  window` for a build whose link never comes up, or `proving -> rolling-back: HELLO's version is
  not the flashed image's` - and then `rolling-back -> rolling-back (booting the golden image)`,
  `-> rolling-back (proving the golden image)`, `-> restored`, and the last line names the reason
  and the step. `rak hello` shows the old version, `image list` the old golden image still golden
  and the broken one still the candidate, `image bad` lists its hash. **`rak update` again is
  refused at check**: *this image failed a health check once and is never tried again*, with
  nothing on the SWD lines. `rak update status` tells the whole story with the entries numbered.
- [ ] **Pull the Walter's power three times.** During the flash (the pages are going by), during
  proving (the quiet minutes), and during the rollback's flash of the golden image (use the broken
  candidate again after `image erase candidate` and a fresh push, since the bad list refuses it).
  Each time, after power returns, the boot lines include `update: the journal says a run was in
  progress (update); resuming at <state>`, the run goes on from the main loop printing its
  transitions, and ends *done* or *restored* as it would have without the cut; `rak update status`
  shows the resumed entry *(resumed after a restart)*. During proving, the whole period is run
  again - it is not credited with the minutes before the cut. A RAK cut mid-flash sits in its
  bootloader until the resumed flash finishes (§5's last items), which is right.
- [ ] **A role switch and back keeps the identity.** `image receive scanner` with a NoiseScope
  release, then `rak role scanner`: `-> done: a scanner is running`, `rak hello` says *the radio is
  running the scanner*, `rak text` shows its `info` line. Then `rak role repeater`: the golden image
  flashed back through the rolling-back states, `-> done: the golden image <version> is back and
  proved`, and `rak id` shows **the same public key and name as before** - the file system above
  the application region was never touched. `image list`: golden and candidate as they were,
  `image bad` empty.
- [ ] **The scanner is spoken to** (task p16-01, `spec/LINK-PROTOCOL.md` §9). With the scanner
  running from the item above: `rak say sweep`. Expected, in order: `ack: ok - started`, then one
  `sweep` line printed **whole** with `"n":281` in it and no cut - it is about 4 kB and `rak text`
  would have shown 320 bytes of it - and a `{"t":"done","cmd":"sweep"…}`, which ends the wait
  before the five seconds are up. A default sweep of the band is 281 points at 20 ms of dwell, so
  if the line lands after the window say it again, or narrow it: `rak say sweep 869.0 869.8 25`.
  Then `rak say nonsense`: `ack: not ok` with the scanner's own message, and `rak say stop`:
  `ack: ok`. Then `rak role repeater` and `rak say sweep` again: *the radio answers frames, not
  text: nothing was said*, and `rak status` shows no frame went out for it. **Not on a mast:**
  `rak say dfu` reboots the scanner into its bootloader and `rak say hang` stops its loop on
  purpose; both are for a radio on a desk.
- [ ] **A session: the scanner, one `sweep`, and the repeater back** (task p16-03;
  `docs/update.md`, *A session*). Needs the scanner image in the store (`fetch scanner` or
  `image receive scanner`), a golden image, `lte up` so that this board knows what time it is, and
  about **forty minutes** — the radio is not a repeater for any of it, so a dummy load or a site
  that can spare it. Type `rak session 30 sweep`. Expected, in order: the two lines naming the
  slot, the step and what it costs; `session: idle -> check`; `session: check ->
  flashing-scanner` with the flasher's page lines; `session: flashing-scanner -> scanner: a
  scanner is there`; `session: scanner -> step`; then, after about thirty seconds,
  `step 1 (`sweep`, 30 s) ended done: N lines, M bytes (the greeting's acks and its info line
  among them)` and **every line printed whole** — among them the three `ack`s of `time`, `auto 0`
  and `info`, the `info` line itself, and a `sweep` line with `"n":281` in it and no cut. Then
  `session: step -> room`, the `room:` line, `session: room -> flashing-golden`, `-> booting`,
  `-> proving`, `-> restored`, and `rak session: restored`. Afterwards `rak id` shows **the same
  public key and name as before** and `rak hello` the golden image's version.
  **Write down the wall-clock time of each of the two flashes** and the `room:` line verbatim:
  they are the two numbers this pile exists to replace guesses with (`kFlashWindowMs`, and whether
  the room is the right size). Since task p17-02 that line should say **`psram`** on a Walter whose
  PSRAM answers - the item below is the one that holds it - and task p16-03's
  `8192 of 27472, …` on one whose does not.
- [ ] **A minute of `scope` in 64 kB of PSRAM** (task p17-02; §1's `heap room` item first, so that
  the chip is known to answer). Needs the same as the item above. Type:

  ```
  > rak session 60 scope 863 870 250 0 1000
  ```

  Expected: the session runs as above, and then **the step's own three things**. Sixty `{"t":…}`
  frames, each printed whole, one a second; the step **ended `clock`** and not `full`; and the
  `room:` line saying

  ```
  room: 65536 psram of 2097152; internal <free>, block <block>; least <least>
  ```

  about 30 kB of it used by those sixty frames. **`full` after about thirteen frames, with a
  `room:` line that says `8192 of …`, is the small room** - correct behaviour on a board with no
  PSRAM, and on one that `heap room` said had 2 MB it means the room was refused between that
  command and this session: the pattern, or something holding external memory. Write the `room:`
  line down either way; it is the first figure from a real scanner about whether 64 kB is right,
  and `agent calls` carries the same line to the server from a session a job started (§18).
  On a **bench radio**, not a mast: it costs the site about forty minutes with no repeater.
- [ ] **A `hist` step leaves every line it sent** (task p18-03; `docs/update.md`, *A step, and
  what ends it*). Needs the same as the two items above, and a **session a job started**: queue a
  `twinoak.noisescope.session` on meshmaster.dk whose one step is

  ```
  hist 869.418 869.818 25
  ```

  with 40 seconds, and wake the unit once (§18). Expected on the job's page: **sixteen `hist`
  lines and a `done`**, with the scanner's own `seq` **unbroken** from the first to the last — on
  21 November the same step left `seq` 245 to 251 and 261, and nine measurements were nowhere.
  The step's row says `done`, and the session's journal has **no** line saying *the port lost
  bytes*. Then `agent jobs`: its fourth line should say `0 step(s) lost bytes at the port`, and
  `rak text` `the port lost bytes 0 time(s)`.
  A count that is **not** nought is the finding: write down the number, the step and the
  `seq` range the server holds. It means the ring of 4 096 bytes is not enough for what that
  scanner sends at that moment, and `kReaderWorkMs` in `core/link/client/port.h` — the 50 ms this
  end guesses the loop spends between two reads — is the number to raise.
  The same step typed at a cable (`rak session 40 hist 869.418 869.818 25`) prints the sixteen
  lines whole and must say nothing about a loss; this is the one to do first, because it needs no
  server.
- [ ] **The cable pulled while the radio is a scanner: the next boot brings the repeater back by
  itself** (task p16-03, rail 2). Start `rak session 300 dwell 869.618 300` and, while the step is
  running (the scanner's lines are coming in), **pull the Walter's USB cable** — or its power.
  Nothing else. Expected at the next boot, with the cable back in: the boot lines, and then
  **step 3 of the wake**: `cycle: an open session was taken up: flashing-golden`, the flasher's
  pages, and the wake's record saying `, a session was taken up`. The whole switch back runs with
  **no server, no uplink and no console command** — do not type anything until it is over.
  Afterwards `rak session` says *none open; the last one ended restored*, `rak hello` the golden
  image's version, `rak id` the same key, and `journal` shows the session's entries: `check`,
  `flashing-scanner`, `scanner`, `step-1: `dwell 869.618 300``, and then `flashing-golden`,
  `booting`, `proving`, `restored` with *taken up after a restart* on them. Do this one on a
  **bench radio**, not on a mast: it costs the site about twenty minutes of no repeater.
- [ ] **`rak role scanner` by hand is left alone, three wakes running** (task p16-03,
  deliverable 6). `rak role scanner`, then `stay off` and let three wakes go by (or
  `cycle now` three times with the cable in). Expected: **nothing flashes the radio back**, and
  `rak watch` says `running the scanner, left alone: nobody opened a session for it, so it stays
  one until 'rak role repeater'` — not *in a session*. `rak session` says *no session has been
  opened on this unit*, or that the last one is closed. Each wake's step 4 is skipped with *the
  scanner is running: it answers no frame*, and each wake still reaches sleep. Then
  `rak role repeater` puts it back by hand, as it always did.
- [ ] **A session on a desk radio ends *restored*, where 21 November's ended `stuck`** (task
  p18-01). Needs exactly what the first session item above needs, and the release that carries
  this task. The whole point is the four journal lines the first session on a unit left - and the
  fourth of them:

  ```
  22:30:38  flashing-golden: the golden image is going back
  22:39:52  booting: the radio was reset: waiting for it to answer
  22:39:54  proving: the golden image's health check
  22:40:53  stuck: the radio restarted inside the proving period      <- was
            restored: the golden image is back and proved             <- must be
  ```

  So: `rak session 30 sweep` as above, and then `journal` (or the console's own lines). Expected:
  the same four stages with **`restored`** last, about **three minutes** between `proving` and it -
  not the 59 s the watchdog allowed - and no second outage at the next wake. **What it means if it
  is not:** a `stuck` with *the radio restarted inside the proving period* about a minute into the
  proof is a watchdog still running, which means the pulse did not reach the chip - go to the next
  item, and to §2's `rak reset` item, before anything else.
- [ ] **`rak status` after a flash: the reset reason the pulse leaves** (task p18-01). Right after
  any flash - the item above, `rak flash-test confirm`, or an update - type `rak status` and read
  the first line:

  ```
  radio status: uptime <n> s, booted: 2 (reset pin)
  ```

  Expected `2 (reset pin)`, where the old exit left `4 (software)` or - as the unit's own report
  did on 21 November - something else again. The repeater's reading is the one to trust: it said
  `3 (watchdog)` after the watchdog's own reset, so it does read `RESETREAS` and is not reading a
  register the bootloader has cleared. **Write down what it says**: it is the one reading that says
  the reset line, and not the debug port, started the image. **What it means if it is not:**
  `4 (software)` means something still leaves by `SYSRESETREQ`; `1 (power-on)` on a radio that did
  come back means the bootloader cleared `RESETREAS` before the application read it, which is what
  the scanner's own `reset: por` hinted at (`tasks/phase-17/FOLLOWUPS.md`) - then this reading
  cannot tell the two resets apart, and the item above (a session that ends *restored*) is the one
  that can. `RESETREAS` is cumulative and nothing here clears it, so read it after the flash and
  before anything else power-cycles the radio.
- [ ] **`rak update --first-install` on a module whose application was wiped** (after §5's
  power-cut item, or `rak flash-test confirm`'s region). `rak update` is refused (*there is no
  golden image to return to*); with `--first-install` the candidate is flashed, proved and becomes
  golden. Do not try the broken candidate this way unless you mean to see *stuck: no image to
  return to*.
- [ ] **A whole image flashed with no watchdog reset, timed** (task p8-01; the **release** build
  of v0.1.1 or later, which is where the fix is). This is the item v0.1.0 failed on 6 November:
  a full repeater image is about seven minutes of SWD traffic at 125 kHz, and nothing on that
  path blocked, so the task watchdog (30 s, panic) reset the Walter twelve times over. Push a
  full repeater release `--as candidate` and run `rak update --first-install` (or `rak update`
  with a golden image). Expected: the flasher's page lines run through the scan, the pages and
  the read-back **without a reboot in the middle**, and the run reaches `-> booting` and then
  *done*. **Write down the wall-clock time of the whole flash and the image's size**: the
  simulated figure is 413 s for 417,284 bytes at 125 kHz, of which about 5.5 s is the pauses this
  task added — 548 of them at 10 to 11 ms each since task p9-01 made a millisecond a FreeRTOS
  tick, where at 100 Hz they were 511 at 10 to 20 ms and so 5.1 to 10.2 s. A reboot during the
  flash with the lines `boot N: watchdog reset` and `update: the
  journal says a run was in progress …; resuming at flashing-candidate` is this fault back.
- [ ] **The first install the 6 November failure left behind** (task p8-06; the unit's own radio,
  whose slot the journal says is *stuck*). That run ended on a **flash failure**
  (`fail(Reason::kFlashFailed, …)`, after the watchdog had reset the Walter twelve times over;
  report p8-01 has the reading), and a failure of any kind puts the candidate's hash on the bad
  list before the run enters *stuck* — `RadioUpdate::fail` marks the image first and only then
  decides there is nothing to return to — so **the image that failed is refused and cannot even
  be pushed back in**. Expected, in order: `image bad` names that hash;
  `rak update --first-install` on it is refused with *this image failed a health check once and is
  never tried again*, **with nothing on the SWD lines**; a push of the repeater's `v0.1.1`
  (a different file, a different hash) is accepted as the candidate; and `rak update
  --first-install` then runs to `-> done`, which makes that image **golden** and is the last word
  on a slot the journal had left *stuck* (`rak update status`, `image list`, `rak hello`). If the
  bad list is *empty* instead, the mark never reached flash on 6 November — say so, because then
  the stored `v0.1.0` candidate is usable and the refusal above will not appear.
- [ ] **`boot` afterwards says `power-on` or `software`, never `watchdog`** (task p8-01). Run
  `boot` (the reset-reason line, `docs/console.md`) right after the flash finishes, and again
  after the proving period. A `watchdog` there - even one, even with the update *done* - means
  some stretch of the run still monopolises the CPU for 30 s and is a finding against this task.
- [ ] **A radio that refuses its identity costs no rollback** (task p10-03; **needs a radio in
      repeater `v0.1.2`'s lost mode**, which is that repository's own bench line - one word
      written over `0xED000` with `"identity": "disposable"`, or a radio that has arrived there by
      itself). With a golden image in the store and a candidate pushed, `rak update`: expected
      `-> booting`, `-> proving`, and then **`rak update: the image is fine, the node is not: the
      radio refuses: its identity is lost, and no image mends that`** — *not* a rollback. Then
      check the three things the words promise: `image bad` is **empty** (or at least does not
      name this candidate), `image list` still shows the same golden image, and `rak update
      status` ends `node-fault`. `rak hello` says the **candidate's** version, because the flash
      was not undone. Afterwards `rak cli erase`, `rak cli reboot`, and the same `rak update`
      again must reach *done* — the image was never the fault. Write down whether the radio's
      `caps` in `rak hello` is `0x21`: that is what makes the check cost no frame on a healthy
      radio.
- [ ] **The numbers.** Against the lines above, `docs/update.md`'s table: the boot window (how long
  a real repeater takes from reset to `HELLO`; the window must be comfortably more), the proving
  period (long enough to catch a build that restarts itself after its first advert; short enough
  that a wake cycle can afford it), the battery threshold against the real pack's curve. Each is a
  constant in `core/update/radio_update.h` with a sentence; change the number and the sentence
  together.

## 10. Updating the Walter

From task p2-04 (`docs/update.md`, *The Walter's half*; `docs/console.md` *The Walter's own
update*). Needs: §1 walked, §3 walked (a radio answering `HELLO`, for the trial's second
condition), a **test-key build** of this firmware on the board, and **two more test-key builds of
this firmware as releases** (`tools/verify.ps1 -TestKey -Version 0.0.1+bench1`'s dry run in
`out/release/` is one: `manifest.json`, its `.sig`, the `ota` file) - a good one, and one built to
fail its trial. There is no build flag for the latter yet (the task asked for one that skips the
radio's `HELLO`); until phase 3 the simplest broken build is one whose radio UART is left closed
(comment out `link_port.open()` in `main/main.cpp` for the occasion and never release it), or
simply unplug the radio before the switch - the trial fails the same way, *the radio answered
before the update and not after it*. The host tests prove the machine against a fake of the
bootloader's rules; only a board shows that ESP-IDF's otadata and `esp_ota_*` behave as
`bootloader_utility.c` was read to say.

- [ ] **The factory image's first boot runs no trial.** After §1's flash: `self status` says
  `running: slot 0 at 0x010000 (3072 KB): valid (confirmed), version 0.0.0-dev`, `other: slot 1
  … undefined … (no image)`, `the running image is confirmed`, `no self-update has been
  journalled on this unit`; nothing of `self-update:` among the boot lines, and the same after
  three resets. This is the rule that a unit which has never been given a server does not reject
  itself (`docs/update.md`, *The uplink condition until phase 3*).
- [ ] **Push the next version and switch.** With the good release on the laptop:
  `python tools/walterctl.py push --port COM7 --as self <release-dir>`; it says `stored in the
  Walter's other application slot`. `self status` shows `received: 0.0.1 in slot 1 (N bytes),
  waiting for 'self switch'` and the story's first line. **Write down how long the push of a
  ~400 KB image took**: lock-step 240-byte frames over USB Serial/JTAG, the first measurement.
  The ready line says `(protocol 2)` and `walterctl` says `the console: protocol 2`; `self
  receive` is the same transfer as §8's and was broken in the same way until v0.1.1 (task p8-02),
  so a push that stops at `no answer to type 0x03 seq 9` is this board running 0.1.0.
  Then `self switch`: the line `self switch: making 0.0.1 (slot 1) the next to boot, from
  0.0.0-dev; the radio is told and the Walter restarts`, and the board restarts. Among the boot
  lines: `boot N: software reset, the Walter's own update, switching to the other slot`,
  `running from ota_1 … ota state pending-verify`, `self-update: this image (0.0.1, slot 1) is on
  trial: 300 s …`. Within seconds (the radio answers at once; no server is configured):
  `self-update: on trial -> confirmed: all three conditions hold: confirmed`, and `self status`
  says `running: slot 1 … valid (confirmed), version 0.0.1+bench1` and the four-line story ending
  `confirmed: all three conditions; no server configured`. **Write down how long the trial
  took** from the boot line to *confirmed*.
- [ ] **A version built to fail its trial rolls back, and says why.** Push the broken release
  `--as self` and `self switch` (or push the good one and unplug the radio's UART before the
  switch - then `self switch` refuses with *the radio does not answer HELLO and nobody has said
  why*, which is also worth seeing; plug it back, switch, unplug again during the first seconds of
  the trial). The trial image boots, `self status` shows `on trial for N s of 300: main loop met;
  radio pending (K HELLOs); uplink pending`, and after the window: `self-update: on trial ->
  rolled back: the radio answered before the update and not after it`, `restarting into the
  previous image`. The old image boots: `boot N: software reset, the Walter's own update, the
  trial image rejected itself`, `running from ota_0 … ota state valid`; `self status` shows the
  other slot `invalid (rejected by the image itself)` and the story ending `rolled back: …`;
  `image bad` lists the broken image's hash. **Pushing the same broken release again is refused**
  at the door: *this image failed its trial once and is never tried again*, with nothing erased.
  Since task p11-03 the old image also says **what ended the trial**: after the rollback's two
  lines, `what ended the last trial: software reset` (that is what a rejection's own restart is)
  and then `no core dump was attributed to it: the partition is erased…` - because a trial that
  rejected itself did not crash, and there is nothing in the `coredump` partition to find. The
  same two lines are at the end of `self status`.
- [ ] **A version that cannot start at all: the rollback carries the panic line.** This is the
  9 November fault (`ARCHITECTURE.md` §14, `tasks/phase-11/evidence/`) and the one case the panic
  line was built for. Make a test-key release whose `app_main` panics before the trial can begin -
  the simplest is one line at the top of `app_main`, `assert(false)`, in a build you never release
  - push it `--as self`, `self switch`, and let the board come back by itself. The old image boots
  with `boot N: panic` among its lines and then:
  ```
  self-update: rolled back: the image never reached its main loop (the bootloader gave up on it)
    the image 0.0.1 in slot 1 is on the bad list; this is 0.0.0-dev again
  what ended the last trial: panic
    the core dump is that image's own: panic: assert failed: false ...
    the task that crashed: main
  ```
  Then `coredump`: `a core dump whose checksum holds`, its size and format, `written by the image
  whose ELF sha256 begins …`, `that is the other slot's image: slot 1`, the panic line again, and
  its tasks with the crashed one marked. **Bring back all of it**, and `self status` as well: it is
  the first time a Walter has said why a trial died without a laptop and `esptool`. Then `coredump
  erase confirm` and `coredump` again - *the partition is erased* - and check that `self status`
  still has the reset reason and a **cut** panic line (the journal's copy, 31 characters, which is
  what an erase leaves). **Nothing else must erase it**: reset the board a few times, let a wake
  run, and `coredump` must still have the dump.
- [ ] **Reset the Walter during a trial.** Push the good release, `self switch`, and press the
  module's reset while `self status` says *on trial* (use the broken build, or hold the radio in
  reset so the trial waits on `HELLO`). The board comes up in the **old** image: `running from
  ota_0`, the other slot `aborted (was on trial at a reset; the bootloader gave up on it)`, and
  the boot lines say `self-update: rolled back: the image restarted during its trial (the
  bootloader gave up on it)` and `the image 0.0.1 in slot 1 is on the bad list; this is 0.0.0-dev
  again`. This is the bootloader's rule - pending → aborted - seen on silicon.
- [ ] **Pull power while `self receive` is writing.** Mid-push (a 400 KB image gives a comfortable
  window), unplug the USB. The board comes up in the same image, `self status` shows the running
  slot as it was and no `received:` line, and the same push run again finishes. The running
  image was never touched: `esp_ota_begin` erases the *other* slot only.
- [ ] **`self confirm` and `self reject` on the bench.** During a trial that waits (the radio held
  in reset): `self confirm` ends it `confirmed: on the console`; or `self reject` ends it with a
  restart into the old image and `rolled back: rejected on the console`. Both refused with *the
  running image is not on trial* at any other time.
- [ ] **S-7 on the board.** During a trial, `rak update` is refused: *the Walter's own update is
  unconfirmed: never both at once (S-7)*. After `rak update` has begun (the flasher's pages going
  by), `self switch` is refused: *the journal says a radio update is in progress*.
- [ ] **The numbers.** The trial window against a real LTE attach when phase 3 has one (today the
  trial ends within seconds); the `SLEEP_NOTICE` time against how long the board takes from `self
  switch` to the new image's first `HELLO` - the radio must not have given the Walter up for dead
  meanwhile (`STATUS` flag bit 2 after the restart). Each is a constant in
  `core/update/self_update.h` with a sentence; change the number and the sentence together.

## 11. The supervisor

**⚠ cuts the radio's power, and may reflash its application.**

From task p2-05 (`docs/supervisor.md`: the ladder, the four kinds of silence, the waits and the
caps as a table, and what to do when it has stopped; `docs/console.md`, *The supervisor*). Needs:
§3 walked (a radio answering `HELLO`), §5 walked (a real flash through the wire), §8 walked (a
golden image in the store), and **a jumper or a flying lead** to hold the RAK's nRESET to ground,
which is how a radio is made to go quiet on a desk. The host tests prove the ladder against a radio
that misbehaves on cue; only a RAK shows how long a real one takes to come back after each rung,
and that the rail actually collapses and returns.

`rak ladder` is minutes long by design - the waits are the real ones (30, 30, 60 and 120 seconds,
plus the update machine's three-minute proving period at rung 4). Have the console open and let it
run.

- [ ] **Hold nRESET to ground and climb.** With the golden image running and `rak watch` saying
  *healthy*, put the jumper from the RAK's RESET pin to ground and run `rak ladder`. Watch the
  lines: `rung 1, ask again later` after a pause, `rung 2, a reset pulse`, `rung 3, a power cycle`
  (the rail audibly or measurably off for five seconds - put a meter on the 3.3 V rail if one is
  handy), `rung 4, what is on the chip`. With the chip still holding the golden image, rung 4
  should end *the chip holds the golden image: nothing to flash* and the climb should stop:
  `rak ladder: STOPPED: the chip holds the golden image: this is not a firmware fault`. Then
  `rak watch`: the incident, with `rungs tried: 1, 2, 3, 4, 5`, every rung's outcome, the battery
  reading and `today: resets 1/6, power cycles 1/3, golden-image flashes 0/1`. **Write down how
  long the whole climb took** and how long the RAK took to answer after the reset and after the
  power cycle: those are `kAfterResetMs` and `kAfterPowerCycleMs`'s bench numbers.
- [ ] **Remove the jumper during the climb.** Run `rak ladder` again (`rak watch reset-caps` first
  if the counts are spent) and pull the jumper while it waits after rung 2. It should notice at the
  next question and stop climbing: `rak ladder: the radio is back after rung 2, a reset pulse`, with
  no power cycle in the lines and `power cycles 0/3` in `rak watch`. Pull it during rung 1's pause
  instead and it should be cured at rung 1, with **no pin having moved at all**.
- [ ] **Cured by the pulse, or came back by itself** (task p18-04). Holding nRESET to ground is a
  radio the pulse cannot restart, so the climb above is also the test of the new word: when the
  jumper is pulled during rung 2's wait, `rak watch`'s incident should read *cured by itself (rung
  2, a reset pulse restarted nothing)* and the rung's line *done, and the radio came back without
  restarting: not this rung's doing* — the radio never rebooted, it was simply let go of. Make the
  radio go quiet **without** holding its reset line instead (pull its UART jumper, or stop its
  firmware's loop) and the same climb should read *cured by rung 2, a reset pulse*, because the
  pulse really does restart it. The `the reset line:` line of `rak watch` follows the two.
- [ ] **Flash the RAK over USB with something else** (stock MeshCore, or NoiseScope's own release
  through the RAK's UF2 bootloader) and then `rak ladder`. Rung 4 should find that the chip differs,
  flash the golden image back through the update machine (its transitions and the flasher's
  progress lines appear inside the rung), prove it, and end *the radio is back after rung 4*.
  `rak hello` then shows the golden image's version, `image list` is unchanged - golden is still
  golden, nothing was promoted, `image bad` is empty - and `rak id` shows **the same public key and
  name as before**, because the file system above the application region was never touched. Then
  `rak watch`: `golden-image flashes 1/1`, and a second such incident the same day should be
  refused at rung 4 with *today's cap is reached*.
- [ ] **Power-cycle the Walter itself and watch it not call that an incident.** Pull the Walter's
  USB (or its battery lead) and plug it back in. The RAK restarts - the ESP32-S3's power-up glitches
  GPIO1-14 low for about 60 µs and that reaches nRESET (`docs/ARCHITECTURE.md` §2 rule 5) - and
  `rak ladder` run immediately afterwards must say *this Walter has just powered up: the radio is
  still booting* and do **nothing**. `rak watch` must show no new incident. Twenty seconds later
  (`kWalterPowerUpGraceMs`) the same command asks properly again. **Write down how long the RAK
  actually takes to answer after the Walter's power-up**: that is this constant's bench number.
- [ ] **A radio running the scanner is left alone.** `rak role scanner` (§9's fourth item), then
  `rak ladder`: it must say *the radio is running the scanner (NoiseScope): not a fault, left
  alone*, move no pin, and record no incident. `rak role repeater` puts it back.
- [ ] **The caps, and that they survive.** With the jumper in, climb until the day's resets are
  spent (`rak watch` counts them); the next climb's rung 2 must be refused - *today's cap is
  reached* - and the climb go straight to rung 3. Then: **press the module's reset** and check
  `rak watch` still shows the same counts (RTC memory); **pull the power** and check the boot line
  says `supervisor: today already: … read back from the journal` and the counts are still there
  (the journal, in flash). `rak watch reset-caps` empties them.
- [ ] **A stop stays stopped.** After a climb that ended *STOPPED*, `rak ladder` is the way past it
  (it lifts the stop first and says so in the journal); without it, the boot lines announce
  `supervisor: STOPPED: <reason>; N s of the quiet period left` at every restart until three days
  have passed. Check the boot line, and check `rak watch`'s *nothing more for N s*.
- [ ] **A boot loop.** Hard to arrange honestly - it wants a repeater build that restarts itself.
  If one exists (a watchdog bite every minute, or a `rak cli` command that reboots on a timer),
  three restarts inside ten minutes must make `rak watch` say *this is a boot loop* and the next
  climb start at rung 3, with rungs 1 and 2 recorded as *skipped*. Otherwise: note it as not walked,
  and watch for `EV_BOOT`s in `rak events` as the nearest thing.
- [ ] **The numbers.** Against the lines above, `docs/supervisor.md`'s table: the three waits
  against how long a real RAK takes to come back; `kKillOffMs` against the rail's measured fall and
  rise (§6's numbers); `kWalterPowerUpGraceMs` against the glitch's real effect; the caps against
  what a mast can afford of its battery in a day; the battery thresholds against the real pack's
  curve under two MCUs awake. Each is a constant in `core/supervisor/supervisor.h` with a sentence;
  change the number and the sentence together.

## 12. The modem

From task p3-01 (`docs/ARCHITECTURE.md` §9; `docs/console.md`, *The uplink*). Needs: **a SIM with
LTE-M data on a Danish network, an LTE antenna on the module's connector**, and §1 walked (a console
on USB). Nothing of this phase can be proven in a session: the policy is tested against a fake modem
that fails in every way a real one does, and every line below is about the real one.

- [ ] **`lte up` with the SIM in and the antenna on.** Expect `lte up: up in <n> ms (up)`, a
  `signal:` line with an RSRP, an RSRQ, an RSSI, the operator's name and a band number, and a
  `time:` line saying *from the network*. Then `lte time` within a second or two of a phone's
  clock, and `lte` showing the same readings without going back to the modem. **Write down the
  attach time and the band**: the band is what the first unit tells us about Danish LTE-M
  coverage, and the time is the first bench number this task needs.
- [ ] **How long an attach takes from cold, three times.** `lte down`, wait a minute, `lte up`,
  three times over, and write down the three numbers. They set `kRegistrationDeadlineMs` (2
  minutes today, a guess) and through it `kWakeBudgetMs` (4 minutes), which is the biggest single
  claim this task makes on the battery. QuickSpot's own example waits five minutes; if a real
  attach here is a minute, both numbers come down and every wake with no coverage gets cheaper.
- [ ] **The antenna off.** Unscrew it and `lte up`. Expect `not-registered` after
  `kRegistrationDeadlineMs` and not before, `reached 'waiting for the network'`, and
  `try again: growing`. Then `lte` again: it must name the number of wakes until the next
  attempt. Do it three or four times in a row and watch the interval double - 1, 1, 2, 4 - which
  is the whole point of the backoff.
- [ ] **No SIM.** Power down, take the card out, power up, `lte up`. Expect `no-sim - no card, or
  it does not answer` **promptly** (seconds, not the registration deadline), `reached 'the SIM'`,
  and `try again: next wake; not sooner (a person has to act)`.
- [ ] **A PIN-locked SIM, if one can be borrowed.** With no PIN provisioned (which is every unit
  until task p3-03), `lte up` must say `sim-locked`, `try again: never automatically`, and **send
  nothing to the card** - the whole point. Check `lte`'s `SIM PIN: none is set` line. Do **not**
  test a wrong PIN on a card anybody needs: the firmware sends it once and the card has three
  tries, and `sdkconfig.defaults` had to set the modem library's command attempts to 1 to keep
  that promise at all.
- [ ] **The current drawn, with the Walter's own supply and a meter in series.** Three numbers,
  each written down: while searching (the antenna off, inside `lte up`), while attached and idle,
  and with the modem down after `lte down`. These are what task p3-04's policy table is built
  from, and the first of them times `kWakeBudgetMs` is what a wake with no coverage costs.
- [ ] **PSM, once there is a reason to.** The default is *off between wakes* (the modem's radio in
  its minimum state) and PSM is a setting that nothing sets yet. When task p3-04 has the interval
  table, build with `kPowerSaving = PowerSavingMode::kPsm` and watch `lte`'s
  `power saving: … granted: sleep up to <n> s, reachable <n> s` - what the **network** granted,
  which is not what was asked for. Then measure the same three currents again. Which of PSM, eDRX
  and an off modem costs least is `spec/SYSTEM.md` §10 item 5 and only this measurement answers it.
- [ ] **A modem that is really silent.** Hard to arrange honestly - the module is inside the
  package. If the reset line can be held, `lte up` must say `modem-silent`, report *the modem was
  reset (the one reset a wake is allowed)*, and not reset it twice.
- [ ] **The deadlines, against the numbers.** Every one is a named constant with a sentence in
  `components/core/uplink/policy.h` and the report lists them; change a number and its sentence
  together. The one to look at first after the attach times is `kModemCallCeilingMs` (30 s, the
  library's own command timeout): if a deaf `AT` really does sit there for 30 seconds, a wake that
  finds a dead modem spends a minute of battery on finding out.

## 13. HTTPS

From task p3-02 (`docs/ARCHITECTURE.md` §9; `docs/console.md`, *HTTPS*; `keys/tls/README.md`).
Needs §12 walked: a SIM, the antenna, `lte up` saying *up*. Nothing of this section could be run
in a session - the client, the download and the fetch are tested against a scripted server through
the firmware's own HTTP, and the one thing a session cannot script is the modem's TLS stack.
**The third item is the test that the rail is real on the modem and not only in the source.**

- [ ] **`trust tls` after the first boot, then after a reboot.** On a fresh unit, before any
  request: both roots `not written yet: written at the next request`. Then `lte up` and
  `http get https://meshmaster.dk/`: the request's trace line is preceded by the roots going in
  (the first request of a unit's life is slower by two `AT+SQNSNVW` and two `AT+SQNSPCFG`), and
  `trust tls` says `written, matches this build's root` for both and `2 root(s) written in this
  boot`. **Press the module's reset and `trust tls` again**: still written, `0 root(s) written in
  this boot` - the record is in RTC memory and the slots were not rewritten. Pull the power
  instead, and they are written once more at the next request, which is the documented cost of a
  power cut.
- [ ] **`http get https://meshmaster.dk/` → 200.** The chain is `meshmaster.dk <- YR1 <- Root YR
  <- ISRG Root X1` (read 2026-10-14; `keys/tls/isrg-root-x1.pem`), held to slot 12 by profile 2.
  Expect `http get: 200 ...`, a `Content-Type`, the first bytes as hex and the time. **Write the
  time down**: it is a connect, a handshake and a small page over LTE-M, and it is what
  `kDefaultTotalMs` (60 s) and the fetch's `kManifestRequestMs` are guesses at.
- [ ] **A host whose chain ends at a root this firmware does not carry → refused.**
  `http get https://example.com/` (its chain ends at DigiCert as of 2026-10; if it has moved to
  ISRG or Sectigo by the time this is walked, any host behind DigiCert, GlobalSign or GoDaddy
  will do - check with `openssl s_client -showcerts` first). Expect *error: http get: no
  response: the modem refused the connection: the host was unreachable or the TLS handshake
  failed*. The modem library at 1.5.0 does not say which; this walk does: the same host answers
  `curl` on the laptop, so the name resolves and the port is open, and what refused it is the
  handshake against a root it does not chain to. **This is the rail on silicon.** If it answers
  200 instead, the profile is not validating and nothing else in this section matters until it
  is: check `AT+SQNSPCFG?` by hand against `WalterModem.cpp`'s `tlsConfigProfile`.
- [ ] **`http get https://expired.badssl.com/` and `https://wrong.host.badssl.com/` → both
  refused.** badssl.com's chain ends at DigiCert, so both are refused for the root before the
  expiry or the name is even reached - which is right but proves less. To test the name check on
  its own, a host behind ISRG with a certificate for another name is needed: any Let's Encrypt
  site reached by one of its other names (a bare IP in the URL will not do; the client wants a
  host). Note which refusal was seen and why.
- [ ] **`http get https://github.com/`** → 200 (or a redirect followed): the chain
  `github.com <- Sectigo E36 <- Sectigo Root E46 <- USERTrust ECC` held to slot 13 by profile 3.
  This is the one host on the other root; a 200 here and on meshmaster.dk is both profiles working.
  If it is refused, the modem's TLS stack may not take an ECC (P-384) root - Sectigo's E46 root
  (`crt.sectigo.com`) as an alternative anchor is noted in the task's report.
- [ ] **`fetch` of the repeater's dry-run release from GitHub, on a test-key build**
  (`tools/verify.ps1 -TestKey`; never on a unit in service). The base URL is the release's
  `https://github.com/twinoak/twinoak.meshcore.repeater-firmware/releases/download/<tag>`. Expect
  the 302 to `release-assets.githubusercontent.com` followed, the six checks passing one by one,
  the ranges with their `206`s, and `fetch: stored`. **Write down the bytes and the seconds**
  (`fetch: N bytes in R range(s) ... T ms`): they are what `kRangeBytes` (64 KB), `kRangeTotalMs`
  (2 min), `kDefaultBudgetBytes` (2 MB) and `kDefaultBudgetS` (10 min) were guessed at, and the
  bytes per second over a real LTE-M link is the number task p3-05's wake budget is built from.
- [ ] **Pull power half-way through the fetch and run it again - it resumes.** `image list` after
  the power cut says `empty; a transfer of sha256 ... stopped at N of M bytes (it can be resumed)`
  with N a multiple of 65536; the second `fetch` says `resuming at N of M bytes already in flash`,
  asks for ranges from N on (`range N-...`), and ends `stored`. Then `image verify candidate`.
- [ ] **A normal build refuses the same fetch at check 1**, after the manifest and its signature
  and before a byte of the image: `fetch: refused at check 1, the signature: the key id names no
  key this build trusts; nothing stored, the slot is empty`. The state every unit is in until the
  release key exists (`keys/README.md`).
- [ ] **`http get https://meshmaster.dk/` twice in a row, twenty times** (task p8-03; the
  **release** build of v0.1.1 or later, which is where the fix is). This is the item v0.1.0 failed
  on 6 November: every connection was socket 1, so the first connection's close landed on the
  second and the second request answered *no reply: the request did not go out* or *http 200 but
  the body did not arrive whole*. Type the two lines back to back, twenty times over:

  ```
  http get https://meshmaster.dk/
  http get https://meshmaster.dk/
  ```

  Expected: **forty answers of 200**, none of them *did not go out* and none *closed before the
  body was complete*. The pairs are the point - a single request always worked, on 0.1.0 too - and
  twenty of them because the fault was a race and some wakes got through. **Write down the two
  times of each pair.** With two sockets no connection should ever wait for a close another one
  owes; if the second of each pair comes out reliably slower than the first by about a quarter of a
  second, that wait is being spent every time - `kOwedCloseWaitMs` in
  `core/net/socket_rotation.h`, and a sign that the second socket id was not granted and the
  firmware is running on one (the report of task p8-03 says how that can happen).
- [ ] **`agent wake` with config, heartbeat, claim and observations all `done`** (task p8-03).
  Four requests in one wake, four connections, alternating between two socket ids. Expected: four
  trace lines with a status each and no step reported as *no reply*; `agent status` afterwards
  showing the wake as a whole. On 6 November the second step of the wake failed every time.
- [ ] **A job claimed, run and its result posted in one wake** (task p8-03; needs a job queued on
  meshmaster.dk for this unit - §18 is where that is set up). Expected: `claim` → the job → `POST`
  of the result, all inside the one `agent wake`, and the job on the server showing a result and
  not an expired lease. This is the expensive half of the 6 November fault: the claim's answer was
  lost after the server had leased job 21026, so the job died with its one attempt.
- [ ] **The rotation's own lines, read once** (task p9-02). After the pairs above, `lte`:

  ```
    sockets: ids 1 and 6, turn and turn about; 42 connections in this boot
      the last few: 1 6 1 6 1 6 1 6
      owed closes: 0 waited for, 0 timed out, 0 written off; 41 discounted; 0 events for an id not in the rotation
  ```

  **Write the whole block down.** It settles three things no host test can:
  - **whether the second socket id was granted at all.** `ids 1 and 6` is the good case;
    `id 1 alone (the library gave out no second one)` is the degraded one, and then every pair
    above is a quarter of a second slower in its second half.
  - **whether the modem answers `+SQNSH` for a close this end asked for.** `discounted` about
    equal to the number of connections means every close arrives one connection late, which is
    what the rule is for; `written off` other than 0 means closes are being lost, and
    `owed closes: N waited for` is N quarter-seconds spent.
  - **`events for an id not in the rotation`** other than 0 means the modem is ringing on a socket
    this firmware never dialled, which would be a reading of the library worth having.
- [ ] **The sixth connection** (task p9-02; the fault of 7 November, twice). On one boot, with
  `lte` read **between each step** and its socket block written down:

  ```
  http get https://meshmaster.dk/
  http get https://meshmaster.dk/
  lte
  agent wake
  lte
  agent wake
  lte
  ```

  On 7 November the stall came after five good connections, twice: *`WalterModem: Command time-out
  (TX) Attempt 1 of 1`* and then, 30.9 s and 31.1 s in, *no reply: the connection closed before the
  body was complete*. Since task p9-02 those two sentences are told apart - a modem that stopped
  answering now says **the modem stopped answering for this socket before the body was complete**,
  and *the connection closed...* means a close really arrived - so the first thing to write down is
  **which of the two sentences it is**. Then, from the `lte` block: **which id the stalled
  connection was on** (count forward from `the last few`), **whether that id owed a close** and
  **whether anything had been written off**. If `agent wake` goes through twice, say so: five
  connections in a wake with the new rule and no stall is the result.
- [ ] ★ **The trace, from the console, on a build of its own** (tasks p10-06 and p11-01). **The
  stall is read here, and it needs a build of its own: the trace build.** v0.1.3 compiled the
  modem library's `TX:` and `RX:` lines into the release image and could not start at all - the
  option that brings those lines brings 3 080 bytes of `.bss` with them, and `.bss` is the room
  the main task's stack comes out of (`docs/ARCHITECTURE.md` §14). So the release build has no
  debug log line in it: `trace` says so and `trace modem on` answers *the modem library's TX and
  RX lines are not in this build* and switches nothing on.

  **Making one** (`sdkconfig.trace` carries the two options and says why there are two):

  ```powershell
  .\tools\verify.ps1 -Shell
  ```
  ```bash
  # in the container, with the repository at /project:
  idf.py -B /build/trace -DSDKCONFIG=/build/trace/sdkconfig \
         -DSDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.trace" build
  python tools/heap_at_start.py --build-dir /build/trace    # must end "verdict: FITS"
  ```

  The model's line is not a formality: a trace build with the debug level and nothing else does
  **not** fit (it is v0.1.3's arrangement, short by 164 bytes), which is why `sdkconfig.trace` also
  leaves the core dump out - 2 288 bytes of `.bss`, and a board on a cable prints its panic on the
  cable. With both options the model says *fits* with about 13 kB to spare and the main task's
  stack stays at 16 KB. Then flash it by cable (`idf.py -B /build/trace -p <port> flash monitor`),
  and **put a release image back on the board when the trace is over** - a trace build keeps no
  core dump, so a crash on it is lost, and it is not what a unit in service runs.

  With that build on the board, the stall of 8 November is reproducible in minutes: with a backlog
  of adverts waiting, the answer to an `/agent/v1/observations` POST is lost almost every time, and
  meshmaster.dk's log says that answer was sent - a `200` in under a second, every time
  (`tasks/phase-10/FOLLOWUPS.md`).

  ```
  trace modem on
  lte up
  agent obs            # how many adverts are waiting; the stall wants a backlog
  agent wake
  trace modem off
  ```

  `agent wake` is where it happens: the wake's *first* observations POST is the resend of the batch
  whose answer was lost and comes back in about 1.5 s, and the *second* carries a new batch and
  stalls for the library's whole 30 s command timeout. **Keep the whole paste**, from `trace modem
  on` to `trace modem off` - it is the only copy, because nothing of the trace is kept in `dump`.
  Then read it for these five things, in order:
  1. **the last `TX:` line before the 30 s gap - the command that was not answered.** The reading
     from the code is `AT+SQNSRECV=<id>,<n>`: the request went out (a failed `send` would have said
     *the request did not go out* instead), the first byte of the response had not arrived
     (`r.status == 0`: no status line at all), and the 30 935 ms is the command timeout plus the
     connect;
  2. **whether an `RX:` line came at all in those 30 s**, and whether it was `+CME ERROR: 4` (which
     this firmware reads as *nothing buffered yet*), `+SQNSRECV: <id>,<n>` with a length, or
     nothing;
  3. **whether the `OK` behind the payload is in the trace.** This is what the stall was (*Why a
     receive was not answered*, below): the modem sent the count, every byte and the `OK`, and the
     library lost the `OK`. A trace that has all three and a gap after them is that fault again; one
     that has the count and fewer bytes than it says, or no `OK`, is another fault, and the modem's;
  4. **`+SQNSH:` lines**, with their ids and their timing against our own `AT+SQNSH`: whether the
     modem reports a close for a socket this end closed, and how long after;
  5. **the lengths.** Write down the `+SQNSRING: <id>,<n>` and the `+SQNSRECV: <id>,<n>` of an
     answer that arrived **and** of one that was lost, side by side, and hold the lost one's
     against the eight lengths below.

  **Why a receive was not answered** (task p26-01, found on 31 December 2026 in the modem library's
  own source; `tasks/phase-26/README.md`). The library's parser lost the `OK` behind a payload
  whenever one read of the UART ended between that `OK`'s CR and its LF, and the UART driver hands
  bytes over 120 at a time, so it was the **length** of a read that decided: one of **100, 220,
  340, 460, 580, 700, 820 or 940 bytes** lost its `OK` every time (and so on every 120, a little
  apart, past a thousand), and any other length did not. A whole `observations` answer is 820. The
  command then ran out the library's thirty seconds with the answer already in its response.
  Neither the server's close nor a count that changed under the read had a part in it.
  **v0.1.20 mended it**, by a patch on that parser ([`upstream.md`](upstream.md)); every release
  up to v0.1.19 has the fault. What a board has to show of the mend is §37.

  **Read the firmware's own record beside it.** Since task p15-02 a *release* build writes down
  the receiving side of a failed call itself, and `agent calls` prints it under its list — on the
  trace build too, so the two can be read side by side in the same minute. **For example** (what
  this firmware prints after a scripted wake, held to it line for line by
  `host_test/agent/test_bench_section_13.cpp`; no byte of it was read off a unit):

  ```
  agent calls
  ```
  ```the failed call
    1. observations, wake 2, at 1792022402, over a kept connection: nothing answered, the modem did not answer a call and was reset by its line: nothing more is asked of it before the next boot
    what the modem said in it (observations), on socket 1: 977 bytes sent, 0 receives answered "nothing buffered yet"
      it ended as: the modem did not answer a call and was reset by its line: nothing more is asked of it before the next boot
      it went over a connection kept from the call before it
      +255 ms: a ring: the modem announced 820 bytes
      +30255 ms (asked at +255 ms): a receive failed after 30000 ms: nothing answered, the library gave up on the command
        it asked for 820 bytes, with 820 announced and not yet read; the library's response held a receive's answer counting 820 bytes
  ```

  Four of the five things above have an answer in those lines, and that is what to check the trace
  against: the **ring and its length** is item 5's `+SQNSRING: <id>,<n>`; the **failed receive and
  its duration** is item 1's gap; the **close and its time**, when the server closed, is item 4;
  and the count of *nothing buffered yet* is how many `AT+SQNSRECV` commands item 2 should show
  before the gap - none, unless the server took over a second. The line under the failed receive is
  item 3's: *held a receive's answer counting N bytes* says the whole answer was in the library and
  only the `OK` was missing. What the record **cannot** say, and the trace can, is whether the
  modem sent that `OK`. So: take the paste, then run `agent
  calls`, and write the two down together. If they disagree — a ring in the trace that the record
  has not got, or the other way about — that disagreement is itself the finding, and it is about
  `socketEvent` in `components/modem/walter_tls.cpp`.

  Two things to check about the trace itself while it is on, because they are this task's own rails
  and no host test can see them on silicon:
  - **no secret in any line.** With `lte.pin` and `server.token` both set, the trace must show
    `AT+CPIN=********` and `Authorization: ****…` and never the values. Search the paste for both,
    and read `trace`'s own count: *N line(s) printed in this boot, M with a secret taken out* must
    have an M greater than zero after a wake that posted anything. A PIN or a token in the paste is
    a finding against task p10-06 and the paste must not be attached to anything.
  - **it ends at the next boot.** `trace modem on`, then `reboot`; after the boot, `trace` says
    *are off* and `status` has no `trace:` line. It is not a setting and `get`/`set` know no key
    for it.
- [ ] **The record on a unit with no cable** (task p15-02). The point of writing the receiving
  side down is that it survives a deep sleep and reaches a person who is nowhere near the board,
  so this is the item that proves it does. (On v0.1.20 and later a call may not fail in half an
  hour; it wants a unit whose list has one.) On a **release** build, with the unit left to its own
  wakes for half an hour: *Fetch now* on meshmaster.dk's Diagnostics tab, and read the report's
  `calls` section. Expected: the list's first entry and, under it, `what the modem said in it
  (observations)` with a socket id, the bytes sent, the count of *nothing buffered yet*, and the
  moments — a ring with a length, a receive that failed with its duration, the close. **Write the
  block down**, and with it: whether a ring came at all for the lost answer, what length it
  announced and how many bytes the failed read asked for, and whether the close arrived before or after the failed receive. Then `reboot` the
  unit, or pull its power, and fetch again: the same block, to the character — it is one value of
  the settings store and nothing of it is in RTC memory. If the section says *nothing kept yet*
  after a wake whose call failed, the write is not happening and that is the finding.
- [ ] **The second ask is gone, and what it cost with it** (task p15-05). The reading task p15-03
  asked for was taken on the morning of 17 November, after one night of v0.1.8: *asked again after
  a failed receive: 35 since this unit was made, 0 of them answered*, and both records read showed
  the second ask coming back at once with `+CME ERROR: 4`. The bytes are gone when the first
  command gives up, so the ask was taken out. On a **release** build of this firmware, after a
  night of the unit's own wakes, read three things — none of them needs a cable, they are all in
  the report after *Fetch now*:
  - **`agent calls` has no *asked again after a failed receive* line** above its list at all. It
    is gone with the rule, and the key it was kept under (`agent_reread`) is erased at the first
    boot of this firmware.
  - **the record below the list still prints the ask of the firmware before it**, if the kept
    record is one v0.1.8 wrote: *asked again after that: it failed too, +CME ERROR: 4*. A record
    written by this firmware has no such line, so the line's disappearing is itself the sign that
    a call has failed since the update.
  - **the wakes.** About 40 s for a wake whose observations call fails, and **none of 68 s** — the
    length of the first timer wake on v0.1.8, which is what a second command sent after one the
    modem did not answer can cost. If a wake runs into the five-minute bound again, that is task
    p15-06's line and not this one.
- [ ] **A call that worked, beside the one that did not** (task p15-07). Since that task `agent
  calls` prints **two** blocks: the record of the newest failed call, out of the store, and under
  it the latest call of *this boot* that the server answered, out of RAM. The second is what the
  first had nothing to be read against. No cable: both are in the report's `calls` section after
  *Fetch now*, and the report is made in the middle of a wake, straight after the calls that
  worked. **For example** (the same scripted wake, held to the firmware by the same test, and not a
  reading):

  ```the failed call and the one that worked
    what the modem said in it (observations), on socket 1: 977 bytes sent, 0 receives answered "nothing buffered yet"
      it ended as: the modem did not answer a call and was reset by its line: nothing more is asked of it before the next boot
      it went over a connection kept from the call before it
      +255 ms: a ring: the modem announced 820 bytes
      +30255 ms (asked at +255 ms): a receive failed after 30000 ms: nothing answered, the library gave up on the command
        it asked for 820 bytes, with 820 announced and not yet read; the library's response held a receive's answer counting 820 bytes
    what the modem said in the latest call that was answered (a result), on socket 1: 866 bytes sent, 0 receives answered "nothing buffered yet"
      it ended as: ok
      it went over a connection kept from the call before it
      +255 ms: a ring: the modem announced 197 bytes
      +265 ms (asked at +255 ms): a receive returned 197 bytes
      +275 ms: a ring: the modem announced 5 bytes
      +285 ms (asked at +275 ms): a receive returned 5 bytes
      the answer: http 200, framed by a length, 83 bytes of body read, and it said no Connection: close
      the other end's close was not handed over before the call ended
  ```

  **Write both blocks down, and read the differences one by one.** What each one would mean:
  - **the count of *nothing buffered yet*.** One a second in the failed block against none in the
    good one says the answer was slow to arrive, not that it arrived and was dropped.
  - **the rings.** Their lengths add up to what arrived: an answer of 820 bytes has rung as 815 and
    5. Two rings are not a fault, and neither is one.
  - **what each receive asked for, against the rings.** In both blocks a read is sent after a ring,
    for what the rings announced. In the failed block the figure is in the line under the receive;
    hold it against the eight lengths of *Why a receive was not answered*, above. One of them, with
    the library holding an answer of that length, is that fault: on v0.1.20 or later it is a finding
    against the patch. Any other length is a new fault.
  - **the bytes sent.** The size of the request, which has never been seen to matter.
  - **what the answer said of itself.** A good call that was *chunked* while the lost ones are not
    would be a difference in the route, not in the modem.
  - **where the close fell.** With a server that keeps the connection neither block has one. With
    one that closes, the failed call's close is handed over long before it gives up, because the
    call waits thirty seconds; a good call's often is not handed over at all before the call ends,
    because a body framed by a length ends on its last byte. It has never been what decided.

  If the two blocks are the **same shape** in every line but the one unanswered receive, the fault
  is in that one command and nowhere else, and the trace build's item 1 is the only thing left to
  read. Note that the good block is gone at the next sleep: it is RAM and nothing else, so it is
  read in the same report as the failed one or not at all.
- [ ] **A read asks for what the modem announced** (task p25-01). **What changed.** Until
  v0.1.18 this firmware asked the modem `AT+SQNSRECV=<id>,1500` whatever it held, and asked every
  50 ms from the moment a request was out; and since v0.1.18 a read that is not answered ends the
  wake's asking. Now a
  read asks for **the bytes the modem's rings have announced and nobody has read**, never more,
  and **no read is sent before a ring**; with nothing announced the modem is asked at once after
  the other end's close, and once a second on a connection that stays silent
  (`core/net/announced_reads.h`). **It was meant as the cure and was not**: v0.1.19 carried it and
  lost its receives as before, a read for exactly 820 announced bytes among them, which is how the
  cause was found (*Why a receive was not answered*, above). The rule stayed, because asking for
  what the modem says it holds is right whatever the parser does. None of it could be run in a
  session: the host tests run the board's own loop, over a modem that is modelled.

  **The unit in service, one wake after the update.** No cable: *Fetch now* on meshmaster.dk's
  Diagnostics tab, and the report's `calls` section. Expected, for the `observations` post:
  - **it is not in the list of failed calls**, and the wake's line no longer says *the modem did
    not answer socketReceive ... the modem was reset by its line*;
  - when the block *what the modem said in the latest call that was answered* is that post's (it
    is the call a report sees last only if the report is claimed after it; a claim's block reads
    the same way): **`0 receives answered "nothing buffered yet"`**, where every call collected
    four or more, and **each `a receive returned N bytes` is a ring's own length** - `815` after
    the ring for 815, `5` after the ring for 5 - **asked at or after the moment of its ring** and
    never before it. **Write the block down**: the rings' lengths and times, each read's size and
    its *asked at*. A read asked before its ring, or for more than the rings before it add up to,
    is a finding against this task.
  - **If it failed again**, the failed block has a line no record had before, under the failed
    receive: `it asked for N bytes, with M announced and not yet read; the library's response held
    ...`. **Write that line down first.** *Held a receive's answer counting K bytes* means the
    answer came whole and the `OK` behind it did not: the fault v0.1.20 mended, so on that release
    or a later one it is a finding against the mend (§37), and `K` is the figure to bring back.
    *Held nothing* is both *the modem sent nothing* and *the modem sent fewer bytes than it
    counted*, because the library fills its response in only once a `+SQNSRECV: <id>,<n>` line
    **and all `n` bytes behind it** are in: a fault nobody has seen yet, and the trace build is
    what tells the two apart. `N` 1500 with `M` 0, asked a whole second or more after the request,
    is the one blind read that is left, a second into a silent connection.
  - **the rings against the answer's length**, in any block with an answer longer than one ring:
    the task takes the lengths of a connection's rings to **add up to what arrived** (815 and 5
    for an answer of 820). If the reads' sizes add up to less than `the answer: ... N bytes of
    body read` plus its head, some bytes were read without a ring - look for a read made a second
    after the one before it, which is this firmware asking blind for what no ring announced.

  **A download, on a unit at the desk before any on a mast.** `fetch` of a release (the item
  above, *`fetch` of the repeater's dry-run release*), and **write down the bytes and the seconds
  beside November's**. A range's reads now wait for their rings, so the question the host cannot
  answer is whether the modem rings for **every** piece of a long answer while earlier pieces are
  being read. If it does, the time is what it was to within a few tens of milliseconds a range. If
  a 64 KB range takes about a second for every 1500 bytes - some 45 seconds where it took two or
  three - the modem does not ring for what a read left behind, the firmware is finding those
  bytes by its ask a second apart, and that is a finding to stop a rollout on: nothing breaks
  (the download resumes over wakes, `kRangeTotalMs` is two minutes), but an update would take
  several wakes. `agent calls` after it shows which: reads a second apart, each with nothing
  announced before it.
- [ ] **A dial refused on an id the modem may still hold** (task p9-02, the third shape of
  7 November: a result's `POST` refused at the dial after 12 532 ms, on the third connection of the
  wake, with the next connection going through in 3.7 s). Watch for
  *the modem refused the connection* on a connection whose id the `lte` block shows as having been
  used two connections earlier, and write down the seconds. If the trace shows `AT+SQNSD` answered
  `ERROR` on an id whose `+SQNSH` had not come, the dial needs that close first and the rotation's
  wait is the place for it - which is a change this task would not make without the trace.
- [ ] **The numbers.** Against the lines above: `kDefaultTotalMs`, `kDefaultPieceMs`
  (`core/net/http_over_tls.h`), `kRangeBytes`, `kRangeTotalMs`, `kRangePieceMs`, `kRangeTries`,
  `kRetryPauseMs`, `kDefaultBudgetBytes`, `kDefaultBudgetS` (`core/net/download.h`),
  `kManifestRequestMs` (`core/update/fetch.h`), `kTrustWriteDeadlineMs` (`core/net/trust.h`),
  `kOwedCloseWaitMs` (`core/net/socket_rotation.h`),
  `kHandshakeDeadlineMs` (`core/update/tls_check.h`), the socket's `kSocketConnectTimeoutS`
  (`components/modem/walter_tls.h`) and `kUnannouncedAskMs` (`core/net/announced_reads.h`, which
  since task p25-01 is what is left of the 50 ms `kReceivePollMs`). Each is a constant with a
  sentence; change the number and the sentence together.

## 14. Provisioning and the console

From task p3-03 (`docs/provisioning.md`; `docs/console.md`, *Settings*). Needs §1 walked, and
§§12–13 for the last two items. Everything else here is a laptop, a cable and five minutes, and
it is the one section a person walks on **every** unit before it leaves the bench.

- [ ] **The session of `docs/provisioning.md`, typed.** Line for line, against the document. A
  host test replays the same session against the firmware's own console
  (`host_test/core/console/test_provisioning_doc.cpp`), so what is being checked here is not the
  replies - those are held by the test - but the two things a test cannot see: that **the value
  of `set lte.pin` and `set server.token` echoes as asterisks on a real terminal**, and that the
  session reads as a session when a person is typing it rather than a program.
- [ ] **A power cycle, then `get`: the same answers.** Pull the cable, put it back in, and `get`.
  Every value that was set is still set; `settings: N of 11 keys set` in the boot lines says the
  same number as before. The settings are in the `nvs` partition, which is above the application
  slots (`ARCHITECTURE.md` §11), so this is also the proof that a reflash of the application
  keeps them: flash the application again with `idf.py app-flash` (not a merged image) and `get`
  once more.
- [ ] **`status` fits a terminal window.** Twelve or thirteen lines, each inside 100 characters,
  on an 80-column terminal with no wrapping that hides a line. If one wraps, the line is too
  long and `components/core/console/console.cpp`'s `status()` is where to shorten it. Read it
  once as a stranger would: it should answer *is this unit alive, does it know its radio, has it
  a way out, and when does it next do something*.
- [ ] **`help` fits too, and `dump` says what the boot said.** `help` is long - it is every
  command - but no line of it wraps. Then `dump`: the boot's own lines, then every reply since,
  oldest first, the first line whole. Pull nothing: `dump` is the command a person runs *before*
  asking what happened.
- [ ] **A secret is nowhere.** With a PIN and a token set, run `get`, `status`, `lte`, `journal`
  and `dump` and read the lot: neither value appears. Then, with the board in hand, read the
  `nvs` partition over USB (`esptool.py read_flash 0x610000 0x10000 nvs.bin`, then
  `strings nvs.bin`) and **find both of them**: that is what *NVS is not encrypted* means, and it
  is the reason the boot says so in a line of its own. If a unit is going somewhere that matters,
  turn flash encryption on - which is a decision with its own consequences, not a flag to flip
  here.
- [ ] **`erase confirm`, and what survives it.** With images in the store, something in the
  journal and a day's counts in the supervisor: `erase confirm`, then `get` (every key unset),
  `image list` (the images as they were), `image bad` (as it was), `journal` (its entries), and
  `rak watch` (the day's counts still there - RTC memory, which a `reboot` does not clear).
  Without the word, `erase` refuses and says what the word is.
- [ ] **`set swd.khz`, with a scope on SWDCLK.** `set swd.khz 250`, then `rak swd id`: the half
  period on the scope is 2 µs and the command still identifies the chip. Then `set swd.khz 25`
  (20 µs: slower than the nRF52840 is specified for, and it should still answer through the
  filters) and `set swd.khz 1000` (the wire's floor of 1 µs, so 500 kHz, above
  `BENCH-BREADBOARD.md` §4's predicted ceiling - **this is where the real ceiling is found**).
  Write down the fastest setting at which `rak swd id` is reliable over ten runs and put it in
  §4 beside the other SWD numbers.
- [ ] **`set lte.pin` with the card's real PIN, and with a wrong one** (needs §12: a SIM). With
  the right one, `lte up` attaches. With a wrong one, `lte up` says `sim-locked`, `lte` says the
  PIN was refused, and **a second `lte up` does not send it again** - which is the one rail in
  this firmware that protects something that cannot be undone (three refusals block a card). Then
  `set lte.pin <the right one>`: the line says the refusal is forgotten, and `lte up` attaches.
  Do this with a SIM you can afford to lose, or with one whose PUK you have.
- [ ] **`set server.url` and a self-update's third condition** (needs §13). Set it to a host the
  unit can reach over TLS, then `status`: its `backend:` line names that host and port as *the
  agent's server and a self-update's third condition*. After `erase confirm` the key is unset and
  its **default** is in force, so the same line names `meshmaster.dk:443` (task p20-01) — what
  makes the condition not apply on a unit nobody has provisioned is **no `server.token`**, and
  that is what keeps a factory image from rejecting its own first update. The only way to
  *no server (set server.url)* on that line is a URL this firmware cannot take apart:
  `set server.url https://meshmaster.dk:99999` says so in the reply as well.
- [ ] **`set log.level error`, then reboot.** The boot says only the invitation and the prompt;
  `get log.level` still answers, and so does every other command. Then `set log.level info` and
  reboot again: the boot lines are back. A unit on a mast with a noisy port is why this exists.

## 15. Sleep

**★ one of the three that matter most (the scope on nRESET, the second item).**

From task p3-04 (`docs/power.md`; `docs/console.md`, *Sleep, and what wakes it*). Needs §1 and §3
walked; the last two items need §12 (a SIM) and a meter. **This is the section that turns the
interval table's placeholders into numbers**, and until it is walked every number in
`docs/power.md` and `core/power/interval_policy.h` is a guess with a reason beside it.

Needs: a meter that can read microamps and integrate milliamp-hours (a Nordic PPK2, a Joulescope
or a bench supply with an integrating readout), a scope with two channels, a cable to the
repeater's own console, and a battery you can charge and discharge.

- [ ] **The Walter's current asleep, modem off.** `lte down`, then `sleep 300` with the meter in
      series on the Walter's supply. The Walter datasheet's deep-sleep figure is the target;
      anything a few times higher is a pin being driven or a peripheral left on. If it is high:
      `pins` before the sleep (everything should read released), then check whether the modem is
      really down — `WalterModem::begin()` sets its own reset pin's direction and enables the
      chip's deep-sleep pad hold, and that pin is the module's, not one of our seven.
- [ ] **A scope on nRESET and on KILL across sleep entry and wake: no pulse.** Two channels, 1 V
      per division, a timebase that shows the whole transition, triggered on the falling edge of
      nRESET. There should be no edge at all: the pads are configured to the safe state and then
      held, and at the wake they are configured to the same state before the holds come off
      (`docs/ARCHITECTURE.md` §2 rule 5). Then the proof a scope cannot give: `rak status` ten
      sleeps later, and the radio's **uptime still counting** from the same boot.
- [ ] **The radio's line wakes it.** From the repeater's own console, the command that raises
      attention reason 4 (a person asking for the Walter). The Walter wakes inside §8's repeat
      window, and `wake` says *the radio's line: it raised attention* with *a person asked for
      the walter*, the detail and which repeat it heard. Try it with the Walter two minutes into
      a six-hour sleep, so that the wake is unambiguous.
- [ ] **A wake keeps its beat** (task p22-01). A unit in service on an hour, left alone for a week:
      its telemetry check-ins on meshmaster.dk stay at one minute of the hour. Bring back the first
      and the last, and the `band` of a wake between them - in `plenty` the hour is the server's and
      not the battery's. What the host cannot show is the second or so a boot takes before its clock
      starts, and the sleep timer's own error; both add to every interval.
- [ ] **A line that chatters does not keep it awake.** Unplug the RAK's UART (or hold its TX low)
      while the Walter sleeps: it either does not wake at all, or wakes at most three times and
      then says *the radio's line is NOT armed as a wake source* at the boot and in `wake`. Plug
      it back in and wait for a timer wake: the line is armed again, and `journal` has both
      entries.
- [ ] **USB does not wake it, and a boot with a cable stays awake.** With the Walter asleep, plug
      the cable in: **nothing happens** — this chip cannot wake from deep sleep on USB
      (`docs/console.md`). Press reset: the boot says *a USB host is on the port, so this Walter
      stays awake while you are here*. Pull the cable and watch for a minute: nothing sleeps,
      because nothing in this firmware runs a wake yet (task p3-05 is what arms the bound).
- [ ] **`stay` and the bound.** `stay`, then `wake`: it says `stay` is on and how long is left.
      `stay off`: the line about the bound comes back. The bound itself cannot be walked until
      task p3-05 arms it; when it is, a wake that hangs ends in a reset and `reboots` says *the
      wake did not reach sleep inside its bound*.
- [ ] **The energy of one whole wake with an attach** (needs §12). The number that turns the
      policy's placeholders into a table. With an integrating meter: zero it, `lte up`, let the
      attach finish, `lte down`, `sleep 60`, read the milliamp-hours. Three times, from cold.
      Then the same for a wake that only talks to the radio (`rak ping`, `rak power`, `sleep 60`).
      Write both into `core/power/interval_policy.h`'s comment and into `docs/power.md`.
      The INA3221's own readings before and after a wake are the second, cheaper way to the same
      number: `rak power` reads channel 3, the total load.
- [ ] **The pack's voltage against its state of charge.** Charge it full, then run the unit on it
      with the interval forced short (`set wake.interval 15`) and write down `rak power`'s channel
      2 every hour until the repeater browns out. That curve is what the three thresholds are read
      off, and it is the one measurement nothing in these piles could even approximate.
- [ ] **The bands, once the thresholds are real.** With a bench supply standing in for the pack,
      set it to each threshold ±100 mV and read `power`: the band, the interval and what the wake
      may do. Walk it down and then up again and watch the hysteresis hold — the band should
      change once per crossing, not twice.
- [ ] **A day of it.** Leave the unit on the battery and the panel for 24 hours with
      `wake.interval auto`, then read `wake` (the last ten wakes and their durations), `power`
      (the band and the readings) and `journal` (the band changes). What a day cost the pack is
      the difference between the first and the last `rak power`.

## 16. A day

From task p3-05 (`docs/cycle.md`; `docs/console.md`, *One whole wake*). Needs §15 walked, a SIM
(§12) and a provisioned unit (§14). This is the section that turns a firmware whose every wake has
been simulated into one that has actually spent a day looking after a radio.

- [ ] **`cycle dry` with the cable in.** Before anything is left alone: `cycle dry` and read the
      ten steps. Every one should say what it would do and what it is allowed to spend; the
      preconditions should match what the unit is (a radio that answers, a band, a backoff). The
      last lines are the seam: `the backend: nothing to do` is this firmware being honest — there
      is nobody to report to (`spec/SYSTEM.md` §8).
- [ ] **`cycle now` with the cable in, once.** It runs one whole wake and **ends in deep sleep**,
      so the port goes quiet: that is the command working. Press reset to come back, then `wake`
      (the wake before this one, its reason and how long it lasted) and `journal` (the wake's
      record, if it had news). If it comes back *without* sleeping, the last line says why and
      that is a finding.
- [ ] **A day alone.** `set wake.interval 15`, pull the cable, and leave the unit on the battery
      and the panel for 24 hours. Then: `journal` shows one line per wake **that had news** and
      not 96 of them — a quiet day may be two or three lines, which is the design
      (`docs/cycle.md`, *What is journalled*); `wake` shows the last ten wakes, all of them having
      reached sleep; `rak status` shows the RAK's **uptime at a day** and its clock right, which
      together are the whole point: the Walter woke 96 times, set the clock each time, and never
      once reset the radio.
- [ ] **The letters.** Read one wake's record and check each letter against what the unit was
      doing: a day with coverage should be `yy-yyyy--y` or so, and any `x`, `r` or `t` should have a
      reason you can find in `journal` or `rak watch`.
- [ ] **Cover the panel (or lower a bench supply) until the band changes.** The interval follows
      (`power` says which band and what it allows), and in `critical` **the modem is not used at
      all** — `lte` should show no attempt in that wake and the wake record's uplink letter should
      be `s`, not `x`. Uncover it and watch the band come back up with the hysteresis holding.
- [ ] **A radio that goes quiet, for a whole wake.** Pull the RAK's nRESET to ground (§11's own
      item) and let a timer wake happen: the wake record should show the radio `silent`, the
      ladder climbed, and **the uplink still used** — that is the one thing a unit on a mast must
      do when its radio dies. `rak watch` has the incident and the day's counts; the counts must
      be inside the caps.
- [ ] **A wake that overruns.** With the cable out, make a step hang — the easiest is a SIM pulled
      half out, so the modem answers and the card does not. The wake should end in a reset inside
      five minutes; `reboots` then says *the wake did not reach sleep inside its bound*, and the
      next sleep should be **longer** and not shorter.
- [ ] **`heap` after a day on the cable** (task p11-02). Both of `heap`'s watermarks are **this
      boot's** - a deep sleep is a boot and the heap is built again from nothing - so the day
      alone above leaves nothing to read. This item is the other kind of day: the cable in, which
      is what keeps the unit awake (§15), and a day of being left alone or of walking the rest of
      this document. Then `heap`, and write all four figures down.
      - **How much of the main task's 16 384-byte stack has never been used** is the one worth the
        wait. 16 KB is the biggest single thing this firmware asks the heap for, and taking it
        down is the one move that would give kilobytes back in a single step (`ARCHITECTURE.md`
        §14) - but it was raised after an overflow, so nothing moves it without a figure from a
        day in which the console, a whole wake, an update and the agent have all run.
      - **The least free since this boot** is the other: what the console and the copied library's
        reply parsers cost at their worst. A figure that keeps falling for a day, with the free
        following it down, is a leak and a finding - this firmware's own code allocates nothing
        (every `no_allocation` check in `host_test/`), so it would be the library's.
- [ ] **A day's energy, against the simulated figure.** The sessions' simulated month says
      **421 seconds awake a day at 18 wakes a day** (`tasks/phase-3/reports/05.md`). With an
      integrating meter in series: zero it, leave the unit for a day, and read the milliamp-hours.
      That number against §15's "the energy of one whole wake" is what finally says whether the
      interval table is right.

## 17. The agent

From tasks p4-02, p4-03 and p4-04 (`components/agent/`; `docs/ARCHITECTURE.md` §13;
`docs/console.md`, *The radio, over the box link*, *The agent's uplink* and *The agent's
identity*).

**In this order**, which is the order a person meets them: the unit registered and its token set,
the first call to the server, who this unit says it is, what a heartbeat would carry — and then
the mesh, which needs §3 walked and a **second repeater** on the bench: any MeshCore repeater on
the air, with this unit's key granted on its console (`setperm <this unit's key> 1`), because a
bare status request is answered only to a key the repeater's ACL holds. (A login is the agent's
business, task p4-05, not `rak mesh status`'s.) The uplink's items need §12 and a token;
everything in §18 needs this section first.
- [ ] **The unit registered, before its repeater is** (task p4-04, and meshmaster.dk's
      *Register an exit node*). On meshmaster.dk: *Exit nodes -> Register an exit node*
      (`/exit-nodes/new`), **with no repeater chosen** — a unit may be registered before anybody
      has registered the radio it looks after. It gives a token, once; copy it into
      `set server.token …` at the cable (`docs/provisioning.md`, *The session*) and **type
      nothing else** — `server.url` already points at meshmaster.dk (task p20-01). The page then
      shows the unit *never seen*, with no key beside it. Nothing is on the wire yet.
- [ ] **`agent probe` against meshmaster.dk** (task p4-03; §12 walked, a SIM, and a token from
      `/exit-nodes/new` on meshmaster.dk typed once as `set server.token …`; no `server.url` is
      typed since task p20-01). `lte up`, then `agent probe`: *-> http 200 ok*, the bytes and the
      milliseconds, and the config printed - the agent's id and label as the register shows them,
      `transport native`, the budget, the poll interval, the server's time within a few seconds
      of a watch. Write the milliseconds in the table below against `kLeastCallMs`: the first
      real figure for what one call costs from a cold socket. `dump` afterwards holds no byte of
      the token.
- [ ] **A wrong token** (task p4-03). `set server.token` to anything else and `agent probe`
      again: *-> http 401 not ok* and *the token was refused* - the status the agent's loop halts
      on (task p4-05) - and no body of the server's printed. Then the right token back.
- [ ] **A host whose chain this firmware does not carry** (task p4-03). `set server.url` to an
      https host whose chain ends at a root `trust tls` does not list (`docs/bench.md` §13 names
      the pair that tells a refused chain from no route), `agent probe`: one `error: agent
      probe: no reply: …` line naming the handshake, not a connection and not a status, and the
      token not on the wire - the modem refused the chain before the request head went. Then
      `server.url` back.
- [ ] **`agent id` shows the RAK's own key and version** (task p4-04). With the radio up
      (`rak hello` first, or after a wake), `agent id`: the `repeater:` line is the key the RAK's
      own console prints for `get public.key`, character for character; the `name` is its
      `get name`; `firmware` is its `ver`'s first word and `built on` is the MeshCore tag inside
      the same reply. Nothing of it was typed on this Walter — that is what the item is for. The
      `job types (14)` line and `server.token set` are the other two to glance at.
- [ ] **The radio block the RAK's console agrees with** (task p4-04). `agent id`'s `radio:` line
      against `rak cli get radio` on the same unit, and against `get radio` typed on the RAK's own
      console: the same four numbers, the frequency to three decimals. Then move one of them on
      the RAK (`set radio 869.400,62.5,8,8` there) and run `agent id` again: it still shows the
      old block, because the key did not change and the block is read once — and after
      `rak cli set radio 869.400,62.5,8,8` **through the link**, the next `agent id` shows the new
      one. That is the `config.apply` path, walked by hand.
- [ ] **`agent heartbeat` against the contract fixture** (task p4-04). Print it and read it beside
      meshmaster.dk's `tests/fixtures/contracts/AgentHeartbeat.json`: the field order, the
      `transport native`, the `board walter`, the radio block, the fourteen job types, the
      `accessList` word, and the two
      optional fields — `nextCheckInS` the band's interval in seconds and
      `maxTransactionsThisWake` the band's cap. Write the band `agent id` said beside it. Nothing
      is sent; this is an eye on the bytes before task p4-05 posts them.
- [ ] **A radio with no identity, and what a heartbeat says then** (task p4-04). Before the radio
      has a key — a factory RAK with no application, or `rak role scanner` — `agent id` says *the
      radio has no identity yet*, `job types (0): none`, and `agent heartbeat` prints a body with
      **no** `companionPublicKey`, no `companionFirmware`, no `radio` and `"jobTypes":[]`. That is
      what a unit registered before its repeater sends, and the page must show it **alive and
      *radio not identified*** rather than refusing it. `rak role repeater`, then `rak hello`, and
      the next `agent id` has the key again.
- [ ] **A radio that refuses, told apart from one awaiting its first install** (task p10-03;
      **needs a radio in repeater `v0.1.2`'s lost mode** — that repository's `docs/flashing.md`
      §3a, and its own bench line for making one). `agent id` must say **the radio refuses: its
      identity is lost**, name its evidence (*IDENTITY answered ERR_STATE*, and `caps 0x21` if
      the session carries it), and tell the person to read `docs/flashing.md` §3a and then type
      `rak cli erase` and `rak cli reboot` — and it must **not** say *the radio has no identity
      yet*, which is the sentence for a radio awaiting its install and which is what this
      firmware said at it until 8 November. `agent heartbeat` carries `"radioIdentityLost":1`
      among its `errors` and no `companionPublicKey`; after a wake, meshmaster.dk's exit-node
      page shows `radioIdentityLost 1` in its **Counters** row — read it there, because that row
      is the whole point of the counter. Then the way out, as a person: `rak cli erase`, `rak cli
      reboot`, `rak hello`, `agent id` — a key again, a **new** node, so confirm the key on
      meshmaster.dk and register the repeater again (§3a's *What then*).
- [ ] **The repeater registered, and the unit shown as its uplink** (meshmaster.dk's pile 4.16,
      task 132). With the radio's key in hand (`agent id`), *Register this unit's repeater* on the
      exit node's page: the repeater's own page then shows **this unit as its uplink, at once**,
      and the exit node's page shows the key it is linked by. The first heartbeat after that
      carries `companionPublicKey` — which is the link the server makes, and the first thing to
      check if the two pages disagree about who looks after what.
- [ ] **`rak mesh status <key>`** (task p4-02), `<key>` the neighbour's public key as its own
      `rak id`-equivalent prints it. **One packet on the air, one reply, `client_tx` up by one**:
      the console prints *sent as a flood* with a tag, then *reply after N ms (via a returned
      path, snr …, rssi …)* and the repeater's battery, uptime, noise floor and packet counts,
      then `client_tx A -> A+1 (+1)`. Hold the three against the neighbour's own console
      (`stats-core` on it: its packets received up by one) and against a sniffer if one is up:
      exactly one packet from this unit, flooded, two-byte path hashes. The second run goes
      *direct*: the first reply taught the route (§6.3), and `client_tx` is up by one again.
- [ ] **Silence** (task p4-02). The same command with a key nobody on the air has: sixteen
      seconds, then *no reply: the record says timeout after 16000 ms* — the RAK's own record,
      read with `REPLY_GET` after the Walter's timer ran out — and `client_tx` still up by one:
      the packet went, nothing answered. `rak events` afterwards shows nothing of it: the
      mesh client takes its own events. A third run must not be refused *busy*: the wait was
      ended with `JOB_BEGIN` again.
- [ ] **A password crosses once** (task p4-02; a laptop on the RAK's console or a logic
      analyser on D-sub 8). Not this command's — task p4-05's first `password.set` job is where
      a password first crosses this link. What to hold then: the `SEND_LOGIN` and the
      `SEND_CLI` frames carry it, the RAK's `password now:` reply comes back, and `dump` on the
      Walter afterwards holds neither; the host test of the same reads every buffer back.
- [ ] **`agent obs` and §7's drain** (task p4-04; the second repeater of the mesh items, or any
      node advertising on the air). `agent obs` first: the ring empty, and the radio's own count
      of what is waiting. Then `agent obs pull`: the records go into the ring, and the rows show
      the key, how long ago, the hops, the SNR and the RSSI, and the role — and **no name**, which
      is the thing to check by eye (§7: neither end logs the name a stranger chose). Hold a row's
      key against the advertising node's own, and its SNR against what the RAK's `stats-radio`
      says of the same packet. Then `dump`: no name there either. An advert from the unit's **own**
      repeater must not be in the ring at all — the counts line says how many were dropped as its
      own.
- [ ] **A job the radio never answers, in a wake of the cycle's own** (task p16-06). The one item
      of this section that must **not** go through `agent wake`, because that command raises the
      bound for the whole exchange and the bench would never meet this. With a `status` of a
      repeater waiting on the bench server and the radio's link pulled (the D-sub off, or the
      repeater powered down): `stay off`, then wait out a wake on the timer with nothing on the
      USB port — a serial log from a second cable is enough, or read it afterwards. What to hold:
      the job's page on the server shows a **result** and not a lease left to lapse; `wake` after
      the next boot says the unit woke **by the timer** and not by a watchdog; `journal`'s wake
      entry carries `the bound was raised to N s for 1 job(s)` with N about the lease the server
      gave; and the sleep after it is the ordinary interval, not the half-hour a reset buys. A
      `watchdog` in the list, or thirty minutes of sleep, is the failure of 17 November 2026
      happening again.

## 18. A day as an exit node

From task p4-05 (`components/agent/agent_backend.h`, `firmware_jobs.h`; `docs/ARCHITECTURE.md`
§13; `docs/console.md`, *The agent behind the seam*). This is where §16's day and §17's agent meet:
a unit that not only looks after its radio but is **asked** to, by meshmaster.dk, and answers.
Needs §16 walked (a provisioned unit that sleeps and wakes on the battery), §17 walked (the uplink
up, a token, `agent id` showing the radio's key), and — for the firmware items — a release of the
*Repeater* product on the server to be offered, **one more Repeater release broken on purpose**
(§9's), and the *Walter* product's own release for the self-update item. The simulated month (300 wakes) is the figure every item is held against; it
printed **185 heartbeats, 49 jobs, 2 offers (both stored), 2 applies (1 committed, 1 rolled back),
8192 bytes downloaded, every wake slept**.

- [ ] ★ **A token is enough: the cable pulled, and the unit heard from within ten minutes**
      (task p20-01). The one item of this section that is walked by typing **nothing but the
      token**. A Walter flashed with the release's factory file and a SIM activated with its
      operator: `set server.token <token>` at the cable — no `server.url`, no `lte.apn`, no
      `lte.pin`, no `unit.name` — and then **pull the cable and look at a clock**. The boot's own
      lines must have said *no wake cycle runs while a host is here, so nothing goes to the
      server*, and the exit node's page must show *last seen* **within ten minutes**: a minute of
      grace, the bound's reset, and the boot after it runs the wake cycle and heartbeats. Write
      down how long it actually took. **If the page still says *never seen* after fifteen
      minutes**, go to the items below with the cable back in — `lte up` says whether the SIM was
      activated, `agent url` says `https://meshmaster.dk` and `server.token set`, and
      `agent probe` says whether the token is this unit's. (The host test of the same is
      `host_test/agent/test_a_token_is_enough.cpp`; what it cannot show is an attach, which is
      most of those ten minutes.) **And the wakes after it are five minutes apart** (task p21-01):
      with a token set and no golden image in the radio's slot the unit is *being built*, so the
      page's *asleep until about HH:MM UTC* should be about five minutes ahead at every wake until
      the first install has committed. `status` at a cable says `next wake: 5 min, band
      no-reading (being built)` and `wake` says the same in a line of its own.
- [ ] ★ **`agent wake` with the cable in, once — the first heartbeat recognised.** `lte up` first,
      then `agent wake`: it runs one pass of the loop through step 8's seam and prints each part —
      the config call (the first boot only), the heartbeat with this wake's intent, the offline
      buffer, the claim, and whatever the claim handed over — then the `WakeReport` and the sleep
      it chose. With nothing queued on the server it is one heartbeat and *nothing to do*;
      `agent jobs` then shows the last jobs empty and `agent state` shows the loop having
      heartbeated once, the poll interval, and no kept image. Nothing should print a token, a
      password or a reply body — glance at the output and then at `dump`.
      **Then the page**: the exit node shows *this* unit, by its repeater's key, last seen now, and
      asleep after the wake ends. **If it does not**, the token belongs to another unit or the
      repeater was never linked (§17's last two items) — and nothing further in this section can
      work until it does, which is why this is one of the three marked ★.
- [ ] **A job for a neighbour.** Queue a `status` job for the second repeater (§17) on the server,
      then `agent wake`. **One packet on the air, `client_tx` up by one**, and the result posted:
      the server's job page shows it `ok` with the neighbour's battery, uptime and packet counts.
      Hold `client_tx` against the runner's transaction count in the `agent wake` output — they
      must be equal, which is the one-send-per-command rail made visible.
- [ ] **A job for the unit's own repeater.** Queue a `telemetry` and a `config.read` for *this*
      unit, then `agent wake`. Both go through the local door: **`client_tx` does not move** and no
      packet is on the air (a sniffer sees nothing), yet both post a result — the telemetry's LPP
      channels, the config without the access list. This is the seam's own §13 table, walked.
- [ ] ★ **A `config.read` of the unit's own repeater, at the budget as it is** (tasks p9-01 and
      p9-05; the **release** build of v0.1.2 or later, which is where both halves of the fix are).
      This is the item v0.1.1 failed on 7 November: job 22032, the scheduled daily read of the
      unit's own repeater — the server's full key list, 34 lines through the local door — reset
      the Walter with `task_wdt: … IDLE0 (CPU 0) … CPU 0: main … Aborting` and a core dump,
      because agent-core waited out the airtime budget with `delayMs(1)` in a loop and a
      millisecond was not a tick. **Change nothing about the budget first**: on meshmaster.dk the
      unit's is *2 a minute, gap 20 s*, which is what made some of those waits 40 s, past the
      30 s watchdog. Turn the repeater's scheduled config read back on (or *Read config* on its
      page), `lte up`, then `agent wake`. **Expected now: seconds, not minutes** — the read walks
      its 34 lines with **no** `waiting … for the airtime budget` line anywhere in it, no reboot,
      the result posted `ok` with the values on the repeater's Configuration tab, and `agent jobs`
      showing the job at **0 transactions**. The simulated figure is **3.4 s**, where the same
      job was 983 s of budget waiting before task p9-05; so **write down how long it took**, and a
      read that still takes minutes means `answersLocally()` is not answering for this radio —
      check `agent id`'s `local door: open` line and the key beside it.
- [ ] **`boot` after it says `power-on` or `software`, never `watchdog`** (task p9-01). Run `boot`
      (the reset-reason line, `docs/console.md`) right after the read finishes. A `watchdog` there
      — even one, even with the job posted `ok` — means some stretch of the wake still holds CPU 0
      for 30 s and is a finding against this task. `journal` must show no `faults_in_a_row` from
      the wake either: nineteen resumed watchdog boots is what 6 November looked like from inside
      the journal.
- [ ] ★ **The radio read before the claim, with no `rak hello` typed** (task p8-04). This is the
      item v0.1.0 failed on 6 November: `agent wake` with no session ran a job for the unit's own
      repeater as an ordinary mesh job, and the association's discover went out on the air from the
      radio to itself. **Power-cycle the unit** so that nothing has asked the radio anything — the
      boot line says `agent: no identity read yet` — then, without typing `rak hello`:

      ```
      lte up
      agent wake
      ```

      Expected, in this order, before the claim: one line `agent: the radio is known (boot
      0x…): a job for this unit's own repeater goes through the local door, and every job type
      this unit serves is offered`, and then the config, the heartbeat and the claim. Queue a
      `telemetry` for *this* unit first and it must go through the local door in that same wake —
      **`client_tx` unmoved** — where on 0.1.0 it would have flooded. `agent id` afterwards shows
      the key and `job types (14)` without a `rak hello` of its own. **If the line says the radio
      was not known** while `rak hello` by hand works, the wake is not opening the session and
      this is the 6 November fault again.
- [ ] **A silent radio, and the unit still answering for itself** (task p8-04). Pull the radio's
      jumper (or leave the slot empty, as §2 does it), then `lte up` and `agent wake`. Expected:
      two lines `agent: the radio did not answer a HELLO: ...` and `agent: only this unit's own
      job types are claimed: twinoak.fw.offer, twinoak.fw.apply, twinoak.fw.state,
      twinoak.power.cycle, twinoak.report`, a
      heartbeat that goes out all the same with **no `companionPublicKey` and no mesh job type**,
      and — with a `twinoak.fw.state` queued — that job claimed, run and answered. **A mesh job
      queued for this unit must not be claimed in that wake**: the server's job page still shows it
      waiting, with no lease, and it is claimed at the next wake once the radio answers again. A
      power cycle queued as `twinoak.power.cycle` is the one job meant for exactly this state.
- [ ] ★ **An offer, in resumable ranges — and the cable pulled in the middle.** Queue a
      `twinoak.fw.offer` for a Repeater release larger than one wake's download budget, then
      `agent wake` twice. The first wake downloads part of the image, posts `progress`, and
      **posts no result**; `agent jobs` shows the offer still claimed and `agent state` a
      candidate part-stored. The second wake resumes from where the bytes stopped and posts
      `stored`. Write the bytes-per-wake you set against `kWakeDownloadBytes` in the table below:
      the first real figure for what a metered plan allows a wake to pull.
      **Then do it the unkind way**, which is the one that matters (★): queue the offer again for
      a fresh release and, while the first wake is downloading, **pull the antenna or the SIM** (or
      the whole battery) so that the wake dies mid-range rather than ending politely. Power it
      back, `agent wake`: the download must take up again from the bytes already in the candidate
      slot — `agent state` says how many — and the image that finally lands must have the
      manifest's SHA-256, which `agent jobs` shows in the `stored` result. **If the hash is wrong
      after a resume**, a range boundary is off by a byte and nothing before the rig could have
      shown it; stop and report it.
- [ ] **An offer into the scanner slot** (task p16-02; needs a release with a scanner image for
      this board and band). Note what `image list` says the candidate is first — its version and
      its hash. Then queue a `twinoak.fw.offer` whose payload carries `"into":"scanner"` and
      `agent wake`. Expected: the job answers `stored` with `imageId`
      `scanner.rak4630-single.868`, `image list` now names the scanner image, and **the candidate
      is the line it was, character for character** — the one thing to read by eye, because a
      scanner offer that moved the candidate would take the radio's next update with it. Queue the
      same offer again and wake: it answers `stored` at once, with **no range asked for** (the
      job's page shows no progress and the bytes figure is the file's), because the slot already
      holds that file. Then an offer with `"into":"golden"`: `stored: false` with the reason and
      nothing fetched.
- [ ] ⚠ **A session from a bench server** (task p16-04; a **bench radio**, not a mast: it costs
      the site about forty minutes with no repeater, and the scanner image of the item above has
      to be in the slot). Queue a `twinoak.noisescope.session` whose payload is two steps —
      `{"slot":0,"steps":[{"command":"stat","seconds":30},{"command":"sweep","seconds":30}]}` —
      and `agent wake`. It is the whole of task p16-03's first bench item with a server at the
      other end, so watch the same two things *and* these:
      **the posts and their `{from}`**, read off `agent calls` afterwards (*scanner lines* among
      the kinds; the job's page is where the lines themselves are) — the first at `{from}` 0 and
      the second at the count the first carried, each body the lines whole and ended with a
      newline; **a progress line for every journal line** as it is written, `room` among them with
      the heap's five figures; and the **result**: `restored`, the scanner's version, a row for
      each step with how it ended and what it handed over, `lines` the two posts' counts added up
      and `linesUnanswered` 0. `agent jobs` then says *1 session(s), 0 refused* and the line
      count. What to bring back: **the `room` line verbatim** and **the wall-clock time of each of
      the two flashes** from the job's page (the simulated figures are nothing like a board's),
      and that a scanner's line is in no other place — `dump` and `journal` on the port must not
      carry a byte of one (S-12).
- [ ] ⚠ **The cable pulled while the radio is a scanner, with the job's result owed** (task
      p16-04). Start the session above and pull the Walter's power while the radio is a scanner
      (the job's page says `step-1`). Type nothing: the next wake must flash the golden image back
      by itself and **then post the job's result** — `restored`, with `notRun` for every step and
      counts of nought, which is what this end can vouch for after a restart. `agent jobs` before
      that wake says *owed … a session … follows the wake that ends it*.
- [ ] **An apply that commits.** With the offered image stored (above), queue a `twinoak.fw.apply`,
      then `agent wake`. It flashes the candidate through §9's machine, health-checks it, and the
      result is `committed`; `rak status` shows the radio on the new version. One update step this
      wake, and no second — S-7, which the wake record's letters show.
- [ ] **The page fills in while it flashes, and the lease outlasts the flash** (task p14-04).
      From the same apply, **watch the job's page while the quarter of an hour goes by**: a
      progress line must appear for every journal line as it is written — `check`,
      `flashing-candidate`, then `booting`, `proving`, `committing`, `done` — each with the time it
      was reached, and *nothing has come back yet* must never be what the page says for more than a
      few seconds. **Write down the wall-clock of the flash** (`flashing-candidate` to `booting` on
      the page) and of the whole apply: `core/update/radio_update.h`'s `kFlashWindowMs` is sixteen
      minutes from two runs of 14 min 44 s and 14 min 51 s, and a release that flashes slower than
      sixteen is the day that number has to move. And **read the lease on the job's page against
      the flash**: the extension before the flash asks for 1 800 s, so the lease must stand some
      twenty-five minutes past the end of the flash and the result must arrive inside it, marked
      neither `late` nor `failed`.
- [ ] **An apply that rolls back, timed end to end** (task p14-04). From the rollback item below,
      with a stopwatch: a whole run is two flashes and two proofs and should land near 37 minutes,
      against the 46 min 10 s this firmware now allows one wake (`core::update::kWholeRunMs`, which
      carries the second boot window of task p18-04 and the one second try of task p18-05). The
      three things to bring back: that the **result arrives in that same wake** (and not at the
      wake after, which is what a bound too short looks like from the server); that the unit
      **slept** at the end of it rather than being reset by its own guard (`reboots` at the next
      cable shows a `wake-overrun` if it was); and the figure itself, which is the one that says
      whether 46 min 10 s is enough or generous.
- [ ] ★ **An apply that rolls back on a bad candidate.** The same again with a release that is
      **signed and valid but broken on purpose** (§9's deliberate bad image, offered by the server
      instead of pushed over the cable): offer it, then apply it. The flash goes in, the radio does
      not answer as itself, **this firmware's** health check fails it, the golden image comes back
      and proves itself, and the result the server gets is `rolledBack` with the journal in it —
      `ok` as a job, because a rollback is the system working. The page says `rolledBack`, the
      candidate is on the bad list (`image list`), and **a second apply of the same hash is refused
      `badList` with nothing flashed**. If instead the server's verdict decided anything here — a
      `committed` for an image that does not run — that is the most serious finding this section
      can produce.
- [ ] **An apply of the Walter itself, across the trial.** Queue a `twinoak.fw.apply` naming a
      *Walter* release. The wake makes it the next to boot and sleeps; the board reboots into the
      new image and **the result is posted by the *next* boot's wake**, after the trial's third
      condition (one heartbeat `ok`) is met. If the new image never heartbeats, the next boot rolls
      back and the result is `rolledBack` — walk it both ways, with a good release and a broken one.
- [ ] **A power cycle.** Queue a `twinoak.power.cycle`, then `agent wake`: the kill line drops and
      restores the radio within the §6 bounds (a scope on the rail confirms the timing), and a
      `HELLO` proves it came back. The result carries the cycle's outcome; `rak watch` has the
      incident inside the supervisor's caps.
- [ ] **A day as an exit node.** With a release on the server and a job or two queued across the
      day, `set wake.interval 15`, pull the cable, and leave the unit a day as §16 does. Then
      `journal` and `agent jobs`: every job claimed either posted a result or left its lease to
      expire with its bytes kept (an offer mid-download), and `agent state` across the reset shows
      the loop's counters having survived every sleep. Hold the day's heartbeat and job counts
      against the simulated month's rates, and the day's energy against §16's figure — a day that
      ran real jobs costs more than a quiet one, and *how much more* is the number this item brings
      back.
- [ ] **The release a unit is running, on the server's page** (task p7-01). After any wake of a
      board flashed from `v0.1.3`, the exit node's page shows the firmware version it reported —
      `agentVersion`, this firmware's own string, **`0.1.3+<sha7>`** — beside the heartbeat. It is
      the one place a person sees which release a unit out there is actually on, and *LTE test
      node*'s page said `0.0.0-dev` until this one was flashed. Check that the seven characters
      are the tagged commit's.
- [ ] **The band a 1.0 radio does not say** (task p8-05). With **repeater v0.1.0** on the radio -
      the unit's own state this morning - `rak hello` says `band: not said (a 1.0 radio)` on the
      line after the firmware and the board, and `status`'s radio line says `band not said`. Everything else about the
      session is as before: this is the 1.1 Walter talking to a 1.0 radio, which is the pairing
      the whole phase has to keep working.
- [ ] ★ **The band a 1.1 radio does say, and the state read without a golden image** (task p8-05).
      With **repeater v0.1.1** on the radio (the repeater firmware's pile 3.8) `rak hello` says
      `band 868` and `status` says `band 868, link 1.1`. Then, **before** `rak update
      --first-install` has made anything golden, run *Read the unit's state* on meshmaster.dk: the
      slot must report `role repeater`, `board rak4630-single` **and** `band 868`, and *Mark
      canary* must offer the release instead of saying *Read the unit's state first*. This is the
      item job 20990 failed on 6 November, and the band is the only one of the three words that
      was missing. **If the slot still reports no band** while `rak hello` says one, the state
      report is not reading the session - stop and report it.
- [ ] **A scanner slot refuses an apply, and nothing is flashed under it** (task p9-03). ⚠ needs
      `"radio": "disposable"`. `rak role scanner` (§11's scanner item), then queue a
      `twinoak.fw.apply` of a stored Repeater candidate and `agent wake`. Expected: the result
      `refused` with `refusal: link` and the `check` line *the link is down and nobody has said
      why*; `image list` unchanged, the candidate still held, `image bad` still empty, and
      `rak watch` with no new incident. `rak role repeater` puts the radio back and the same apply
      then commits. **If the apply flashes a radio running NoiseScope**, this is the 7 November
      regression again (the review's S1) and the refusal has been lifted by something that is not
      the supervisor.
- [ ] **A dead radio nobody has classified refuses an apply; one the supervisor has given up on
      does not** (task p9-03). Pull the radio's jumper, power the Walter so that the boot is fresh
      (`rak watch` says `radio health: unknown`), then `lte up` and `agent wake` with a
      `twinoak.fw.apply` queued: `refused`, `refusal: link`. Then `rak ladder` until it ends
      *STOPPED* - `rak watch` says `radio health: silent` - and `agent wake` again: the same apply
      now runs the machine and ends `stuck` (there is no radio to prove anything on), which is the
      unbrick path task p2-05 built and the one case where the battery-unknown refusal is lifted
      too. **The difference between the two wakes is a decision of the supervisor's and nothing
      else**, which is what this item is for.
- [ ] ★ **The cable ends the wake an `agent wake` raised** (task p9-04). The item of 23 October
      and again of 7 November: after a bench session of several `agent wake`s, pull the cable and
      watch the current. Expected: the drop from about 41 mA to **8 mA** within a minute or so of
      the cable — the USB grace (`kUsbGraceMs`, 60 s), one reset (the next boot's `boot` line says
      `software` and `reboots` says *the wake overran its bound*), and then the ordinary wake that
      ends in deep sleep. The last lines of each `agent wake` name the figure before you pull:
      *the wake's bound is back to 300 s from the boot (awake N s)* and *pull the cable and this
      wake ends in 60 s*. **If it stays at about 41 mA for a quarter of an hour**, the bound is
      being left raised again and this is the fault back.
- [ ] **The local door, on the console** (task p9-04). After a wake that ran a job for the unit's
      own repeater: `agent id` ends with a `local door:` line — *open: a job naming this radio is
      answered here* and the four counts — and `agent jobs` ends with two blocks of its own,
      `local` (the same four, and this radio's key shortened) and `begun` (the last ten jobs,
      newest first, each saying *the local door: nothing went on the air* or *the mesh*).
      A job for a **neighbour** (§18's second item) must read *the mesh; NOT this radio's key
      …* with both keys shortened, which is the line that would have explained 7 November's
      telemetry job in one glance instead of the server's audit log.
- [ ] ★ **An admin job of the unit's own repeater with no password stored anywhere** (task p9-05).
      This is the refusal of 7 November: job 22016, a scheduled `config.read` of a repeater whose
      settings had been lost, so its admin password is a random one nobody knows (S-13) —
      meshmaster.dk refused the claim with *no admin password stored* and the job never left the
      server. On the repeater's Access tab, **clear the stored admin password** for this unit's own
      repeater; its sentence must then read *This repeater's own unit needs no admin password for
      its own jobs, but Wake it up and the exit nodes reaching it over the mesh still do.* Queue a
      `cli ver` (or *Read config*) for it, `lte up`, `agent wake`. Expected: the claim comes down
      with **no credential at all**, the job ends `ok`, and its log on the server carries
      *answered by the board, no password needed: the empty material at class admin* and **no**
      *nothing to log in with*. A refusal here with *its Walter is older* is the server's version
      gate, not this change — see the version item below.
- [ ] **And a repeater that is not this unit's own still pays for both** (task p9-05). The same
      unit, the second repeater of §17, over the air. A `status` for it must still show the
      `waiting 20 s for the airtime budget` lines, a real transaction count and `client_tx` moving;
      and a `cli` at `admin` for it **with nothing stored** must still come back `unauthorized`
      with *the claim carried no admin material; nothing to log in with* and **nothing on the
      air**. This is the item that catches a door left open — an `answersLocally()` that stays
      true after the job, or an own key that matches too much.
- [ ] **The version meshmaster.dk gates both on** (task p9-05). `agent id`'s first line must say
      `version 0.1.2+…` (or later), and the unit's page on meshmaster.dk must show the same: the
      server reads the heartbeat's `agentVersion` and hands nothing for a unit's own repeater only
      from **0.1.2** (`LocalDoor.NoMaterialFrom`), keeping the stored password and the refusal for
      anything older. A version string the server cannot parse counts as older too, so this is
      worth one glance before the two items above are read as findings.
- [ ] ★ **The link at 1.2, and the request itself** (task p9-06). **Needs the radio at repeater
      v0.1.2 too** (the repeater firmware's pile 3.9, offered over LTE like the Walter's); until
      then every item below reads as the 1.1 line and is not a finding. `rak hello`: the
      `capabilities` line must carry **`local-request`** (bit `0x80`) and the `protocol` line must
      say **1.2** — the session's minor is the highest both ends know, so a 1.2 Walter against a
      0.1.1 radio still says 1.1 and no `local-request`. Then `rak request 01`: *local request 0x01
      (status)*, `ok: 56 byte(s)`, the hex, and the fields by name — battery, uptime, transmit
      queue, noise floor, last RSSI and SNR, packets in and out, airtime, duplicates, errors.
      Compare the battery with `rak power`'s channel 2 and the uptime with `rak status`: they are
      the same radio read two ways, and a mismatch is the layout and not the link. Then
      `rak request 07` (three lines of text: version, name, owner info) and `rak request 06
      000a0000000611223344` (a page of ten neighbours, newest first, six-byte prefixes). And
      `rak request 03`, which must be refused: *the handler answered nothing, which over the mesh
      would have been silence* — telemetry's local form is `rak cli`'s `LPP_GET`, on purpose.
- [ ] ★ **The repeater leaves *stale* on meshmaster.dk** (task p9-06). With both 0.1.2s on the
      unit, `agent id` must say `from LOCAL_REQUEST: status, access list, neighbours, owner info`
      on the line under `local door:`. Then let the schedule run (or press *Read now*): the
      repeater's page must take a `status` and a `neighbours` reading **through its own unit**, at
      **0 transactions** and with nothing on the air, leave *stale*, and start filling the graphs
      a status read feeds — battery, noise floor, packets, airtime. A *Read config* of it must now
      report a real **access list** instead of the note *no ACL in this snapshot*. If the page
      still says *Its own unit answers no status over the box link until its Walter and radio are
      at 0.1.2*, read which half it names: that sentence is the server's version gate
      (`LocalDoor.OlderHalf`) and not this change.
- [ ] ★ **The link at 1.3, and the flood scope** (task p14-01). **Needs the radio at the repeater
      firmware's own 1.3 too** (its pile 3.13, offered over LTE like the Walter's); until then
      every item here reads as the 1.2 line and is not a finding. `rak hello`: the `capabilities`
      line must carry **`flood-scope`** (bit `0x100`) and the `protocol` line must say **1.3** —
      the session's minor is the highest both ends know, so this Walter against a radio of 1.2
      still says 1.2 and no `flood-scope`. Then `rak scope`, which must print the region the radio
      floods in — `dk` on a unit that follows the Danish standard, the same word `rak cli region
      default` answers — and *the next send takes the default scope (mode 1)*. Nothing on the air
      for it, and `rak status` right after must show `client_tx` unmoved.
- [ ] **And a radio of 1.2 says so, in words** (task p14-01). Worth doing **before** the radio is
      updated, which is the state the unit is in the moment this release lands: `rak scope` must
      say *this radio speaks 1.2 — it has no 'flood-scope' capability*, and the unit's exit node on
      meshmaster.dk must carry **no flood line at all**. That is correct and is what every unit
      says until both halves are on it.
- [ ] **A scoped login on the air** (task p14-01). With both 1.3s on the unit, a `status` or a
      `cli` job for a repeater the server knows **no path to** (or `rak mesh status <key>` of a
      neighbour the unit holds no path for): the line must say *flood in the radio's default
      scope*, and a second try of the same transaction — one the first flood got no answer to —
      *flood with no transport code*. Read the radio's own `rak cli stats-core` before and after if
      the scope is in doubt: a scoped flood and an unscoped one are the same packet but for the
      transport code, and what tells them apart on the air is whether a repeater that holds the
      region forwards it.
- [ ] **A restarted radio says nothing about scope** (task p14-01). `rak reset`, then `rak scope`
      **without** a `rak hello` first: the radio must answer that nothing is scoped in this
      session, because its own session is back at 1.0 until the next `HELLO`. One `rak hello` and
      `rak scope` must be `dk` again. This is the window in which this unit must tell the server
      nothing rather than a scope the radio is not using.
- [ ] **The three counts move, and by one** (task p14-02). **Needs the radio at 1.3 too.** Before
      the flooded login of the item above, `agent state`'s flood line — `flood: scope dk, answered
      scoped A / unscoped B / none C in all; the second flood of a transaction goes unscoped`.
      After it, the same line with **exactly one** of the three up by one, and the job's own line
      says which it should be: a reply to the first try (*flood in the radio's default scope*) is
      `scoped`, a reply only to the second (*flood with no transport code*) is `unscoped`, and a
      transaction that got neither is `none`. A job whose sends went **direct** must move none of
      them. On a radio of 1.2 the line reads `scope none` and the counts never move.
- [ ] **They outlive a sleep and a power cut** (task p14-02). Note the three, then let the unit
      sleep and wake (or `sleep 60`), and read them again: the same three or more, never 0 / 0 / 0.
      Then **pull the power** for ten seconds, let it boot, and read them once more: still there.
      That is the whole reason they are in the settings store and not in RTC memory, and it is the
      one thing a host test cannot show on this board.
- [ ] **The line on meshmaster.dk** (task p14-02). **Needs the radio at 1.3 too.** After the next
      check-in, the unit's exit node page must carry the companion's own sentence — *Floods scoped
      dk; one unscoped retry; answered N scoped, M unscoped, K not at all* — with the same three
      numbers `agent state` printed, and `agent heartbeat` at the console must show the `flood`
      object they came out of. If the page shows no flood line at all, the radio is still at 1.2:
      that is correct, and the item above it is the one to read.
- [ ] **And the counts can be trusted** (task p14-02). `agent state` after a day of flooded jobs
      must carry **no second flood line**. The one that would appear — *N flood(s) went out in a
      scope this end had not asked for* — is the floods whose answer said they went out in a scope
      this end had not asked for, a `region default` changed under the unit's feet, and each of
      those is a count the agent library may have filed under the wrong one of the three
      (`tasks/phase-14/FOLLOWUPS.md`). On a healthy unit it is not printed; a unit that prints it
      has a flood line worth less than it looks.
- [ ] **And a radio at 0.1.1 is exactly what it was** (task p9-06). Worth doing **before** the
      radio is updated, which is the state the unit is in the moment v0.1.2 of the Walter lands: a
      scheduled `status` or `neighbours` of the unit's own repeater must come back **`failed`**
      with *the packet could not be built*, a *Read config* must carry the note *no ACL in this
      snapshot, and no evidence either way*, and `agent id` must say `from LOCAL_REQUEST: none -
      this radio is older than link 1.2`. Nothing on the air either way. This is the pairing the
      fleet will be in for as long as it takes to offer the radio its own update, so it has to be
      the old behaviour and not a new failure.
- [ ] **The clock check runs when the uplink has been up** (task p9-04). `rak update` typed in a
      boot where nothing has given the Walter a time prints, after the outcome, *the clock check
      was skipped: this Walter had no time of its own in this boot*. Do `lte up` first and the
      line is gone: `lte up` now says *this Walter's clock is set from it, so the radio can be
      given it too*, and the proof's step 2 sends a real `TIME_SET` (`rak watch`'s clock line says
      *was set*). The old message said *until phase 3's modem*, which has been wrong since
      phase 3.
- [ ] **The journal names the image of a run's first entry** (task p9-04). `rak update status`
      after any run: the oldest entry of it, `check`, carries the candidate's `sha256` and not
      `0000000000000000…`. On the first unit the 6 November run's `seq 28` was all zeros and the
      journal never said which image that run was about.
- [ ] **The Walter's own release over LTE, 0.1.2 to 0.1.4** (tasks p9-07, p10-07 and p11-04). The
      item this release exists to make possible, and **the first one that would put a new image on a
      unit with no cable in it**.
      **The field has already given half of it** (10 November 2026, `tasks/phase-12/evidence/`,
      [`flashing.md`](flashing.md) *What it did on 10 November*): a unit at `v0.1.2` was offered
      `v0.1.4`, stored it at **14:52 UTC** — `manager.walter.lte-m`, **780 528 bytes**, result
      *stored*, `resumed: false` — and the apply after it came back **committed at 15:20**
      (`0.1.2 → 0.1.4`), with the heartbeat reporting `0.1.4+62538fa` since. **Nobody was at it and
      no console was watched**, so what the server saw is ticked by that and nothing else is.
      Given by the field, from the server's pages: **the result** (*stored*, then *committed*), the
      **bytes** (780 528, the manifest's hash), the **requests** (14 of them for 12 ranges, 877 kB
      billed — a retry the unit's own result does not mention, `phase-12/FOLLOWUPS.md`), one
      **progress** line (687 kB of 781 kB at 14:51:31) and the **version on the heartbeat**. Three
      offers expired unclaimed before it (11:05, 11:58, 12:30), which is the thirty-minute window
      and a unit that was not checking in.
      **Still only a cable gives these, and they are what this item is still open for**: the six
      checks in the console's `fetch` lines as they pass, the **twelve ranges** one by one with
      their attempts, `self status` saying `received: 0.1.4 … waiting for 'self switch'` before the
      apply and `valid` rather than `pending-verify` after it, the trial's own `self-update:` lines,
      the banner of the boot after it, and — the figure nothing else can give — **the wall-clock
      seconds of the download**. The field bounds that one from above only: the job was made at
      14:42:11 and stored at 14:52:26, and the page does not say when the unit claimed it, so it is
      known as **at most 10 min 15 s** and no closer. Write the real one down here.
      When it is walked, offer `v0.1.4` (or whatever is current) to a unit still at `v0.1.2` or
      `v0.1.1`; a unit at `v0.1.3` or newer is already past the server's half, below.
      **Both halves are in place now (task p10-05).** On 8 November job 22841 failed in two seconds
      because no download had ever sent `X-Agent-Version`, which the server requires on every
      `/agent/v1` request. meshmaster.dk's pile 4.28 task 177 serves the three download routes
      without it, for the units already out there, and is **deployed since 8 November 2026 16:17
      UTC** (its release 61); v0.1.3 sends the header itself. So a unit at **0.1.2 or 0.1.1** can
      walk this, and a unit at v0.1.3 or newer needs nothing of the server's half. A refusal that
      still comes back names its status and its file now, which is where to read what went wrong.
      *Offer a release* on the unit's page, product `twinoak-walter-firmware`,
      release `v0.1.4`, with a reason; then `agent wake` (or wait for one). Expected, in this
      order: the six checks in the console's `fetch` lines, **twelve ranges** of 64 kB for
      **780 528 bytes** (the last one 58 kB), a `progress` line on the job's page every 128 kB, and
      the result `stored` with the manifest's hash — then `self status` saying
      `received: 0.1.4 … waiting for 'self switch'`. The `fetch:` summary line is worth a glance for
      its **retries** and **restarts**: on 10 November the server billed 877 kB for this 781 kB file
      in 14 requests, and that line is the only place the repeat is said at all.
      **Write down the wall-clock seconds of the download and the wake's own elapsed time**: the
      Walter's slot does **not** resume across wakes (`SelfUpdate::beginWrite` erases it), so the
      whole file has to fit one wake's exchange (twenty minutes until task p14-04, 39 min 40 s
      since). The field says it fits — the whole file was stored inside one wake on 10 November — but the only bound it gives is *at most 10 min 15 s*,
      which is not a measurement. If the wake's budget cuts it short, the job's message now says
      so (task p10-04): the result's reason is *this slot keeps no progress, so the next wake starts
      the file again from zero* and the console's line ends the same way — note the bytes that were
      paid for twice. **Write the download's seconds into this item**, whether it finished or not:
      it is the figure that decides whether a resume is worth building at all, and nothing but the
      bench can give it.
      Then *Apply the candidate*: the board restarts, the trial's three conditions hold inside the
      next boot's own wake, and that same exchange posts `committed` with `0.1.4+<sha7>` — the
      banner, `agentVersion` on the page and `self status` all saying it, and `self status` `valid`
      rather than `pending-verify`. The job's journal comes back as three lines with **one second**
      on all three (15:20:13Z on 10 November): that is right, not a stall — `at` is when the result
      was composed in the wake after the restart, not when the step happened
      ([`flashing.md`](flashing.md), *What it did on 10 November*). **If the trial rolls back**, the
      previous image returns by itself and the page says `rolledBack` with the journal: read it
      before flashing anything by cable, because the rollback working is the better half of this
      item — and it has been seen in the field, on 9 November with `v0.1.3`
      (`tasks/phase-11/evidence/`).
- [ ] **The budget's message, for the box it is about** (task p10-04). Only reachable if the
      download above is cut short by the wake's budget, which on a megabyte-a-wake cap and a 785 kB
      file it should not be — so this is the item to read **if** the release above comes back
      part-downloaded, and otherwise one to force by setting `kWakeDownloadBytes` lower in a bench
      build. The console's line and the job's `reason` must both say *starts the file again from
      zero* for the Walter's own product, and *resumes*/*continues it* for a **repeater** release
      (§18's repeater offer, where the store does keep the bytes: `image list` says `empty; a
      transfer of sha256 … stopped at N of M bytes (it can be resumed)` and the next wake's
      `fetch` line says *resuming at N of M bytes already in flash*). A Walter offer that said
      *continues it* would be v0.1.2's wording and a finding against this task.
- [ ] ★ **The download says who it is** (task p10-05). The item that unblocks the two above, and
      the first thing to walk of this release. **Needs the unit at v0.1.3** — over LTE from 0.1.2,
      which the server's exemption now allows, or by cable — **and the uplink up.** Two readings, in this order:
      1. **A release fetched over LTE at all.** *Offer a release* for either product and
         `agent wake`. Expected: the console's `fetch: manifest.json, N bytes` line — which on
         0.1.2 never came, because the manifest's own request was answered 400. The job must not
         come back in two seconds with a refusal. **If it does**, read the next reading's sentence:
         it now says which status and which file.
      2. **A refusal that names itself.** Force one at the cable, with no job needed:
         `lte up`, then `http get https://meshmaster.dk/agent/v1/firmware/999999/manifest.json`.
         Expected: `http get: 400 failed` (or 401/404 — whatever that server answers an
         unauthenticated request to a release that is not there) and **the line under it naming the
         status and the file**: `http 404 for manifest.json`, with the server's own sentence after
         it when it sends problem details. *a status this firmware does not act on* appearing
         anywhere is v0.1.2's wording and a finding against this task. **No token may be in that
         line**, whatever the server wrote: check it against `dump` as well.
      Worth noting while the cable is in: `agent url` still prints the `X-Agent-Version` the
      agent's calls carry, and it must be the banner's version. A download carries the same one
      now, which the server's own log is the place to confirm.

- [ ] ★ **A base by an offer, and `image list` naming it** (task p20-02). The one firmware item of
      pile 20 that needs the server: *offer the release's base* into slot 0 from the exit node's
      page (meshmaster.dk's 4.68 has to be deployed for the page to offer it) and `agent wake`.
      Expected on the console: `fetch: check 5p, the manifest's region against this build's:
      passed`, the ranges, `fetch: check 5p, the base against this build's region for the board:
      passed`, and the job's result `stored: true` with `imageId` *repeater.rak4630-single.868*.
      Then `image list`: the slot's `base` line, with **the release's own SHA-256** and
      `bootloader 0x000f4000, S140 6.1.1`, and `image verify base` passing 5p over the stored
      bytes. **Write down how long the download took and how many bytes it was** (~450 KB of Intel
      HEX, which is minutes on LTE): the host suite's base fixtures are 688 bytes and ~132 KB, so
      the real file's time over a metered link is the one figure no simulator gives. Offer the same
      base **again** afterwards: the second job must answer `stored: true` with **no range and no
      manifest requested at all**, which the server's own log is the place to confirm.
- [ ] **An empty slot asking for its first image** (task p20-02). On a unit whose slot holds no
      golden image and whose radio answers no `HELLO` — a new RAK, or §4a's factory radio before
      its first install — run a `twinoak.fw.state` from the page. Expected: the slot now carries
      `role: repeater`, `board: rak4630-single` and `band: 868` where it used to carry nothing but
      `slot: 0`, with `baseSha256` beside them once the base is there. The reading that matters is
      the page's: meshmaster.dk must now be able to **offer that slot an image**, which it could
      not before.
- [ ] ★ **A first install by job, on a radio with no gauge** (task p20-02). The end of the walk
      §4a begins: a radio that has its base and no application, so nothing answers `POWER_GET` and
      the band is `no-reading`. Offer the repeater release's image, then *apply* it as a **first
      install** from the page. Expected: the job runs — before this task it came back `refused`
      with `battery` on every such radio — and ends `committed`, with the console's
      `update: committing -> done` and the radio answering `HELLO` as the new image. **Write down
      what the pack read before and after**: this is the one flash the firmware makes with no
      battery figure at all, and whether that is safe on a half-empty pack is a measurement and
      not a rule. A reading that is low must still refuse it: `set wake.interval`, let the pack
      fall into `saving`, and the same job must come back `refused` with `battery`. **And the wake
      it is claimed in is at most five minutes after the press** (task p21-01), because the slot
      still holds no golden image — and once it is `committed` the unit's next `status` says a
      band's own interval again, with no `(being built)` after it and nothing typed to end it.
- [ ] ★ **The radio's base from meshmaster.dk, with no cable at all** (task p20-03;
      `spec/SYSTEM.md` S-5a's second way). ⚠ **erases the radio whole** — phase 6 only, and only on
      a radio `bench.local.json` names `"radio": "disposable"`. A factory RAK4630 with RUI3 on the
      production chain and the base in the store (§4a's first items, by `fetch` or by `walterctl`),
      the unit asleep on its battery and no cable on its console. From the exit node's page:
      1. **a check first** — `twinoak.fw.provision` with no device id. Expected `checked`, with
         `deviceId` the sixteen digits this unit read, `variant` the chip's four characters,
         `port: open`, `golden: false`, `answers: false`, `holdsBase: false` and an **empty**
         `refusal`. **Write the device id down here: ______** and hold it against what `rak swd id`
         says at the cable afterwards — they are the same sixteen digits or something is wrong.
         Nothing was written: the chip is as it was.
      2. **then the provision**, with that device id typed on the page. Expected `provisioned`,
         `step: 7`, `erased: true`, and **`ms` written down here: ______** — the host suite cannot
         give it, the typed command on this bench took about a minute and a half (§4a), and the job
         adds one compare pass, so anything over five minutes is a finding against
         `kProvisionBoundMs`. The unit's own `journal` must carry the line that a job asked, with
         that id.
      3. **the same job once more.** Expected `held`, with nothing written — `image verify base`
         and the chip's own contents unchanged. A job run twice erases once.
      4. **then the first install by job** (the item above), and then, for the record,
         `rak provision check` at a cable: the device id the page showed, and the slot no longer
         *awaiting its first install*.
      **Nothing is pressed on the unit between 1, 2, 3 and 4** (task p21-01): a unit with a token
      and no golden image in its radio's slot wakes every **five minutes**, so each press on the
      page is picked up inside five minutes — **write down how long each actually took** — and the
      first install of 4 should run in the **provision's own wake**, seconds after 2 and not an
      interval later. If 4 waits for a wake of its own, read the unit's `wake`: the line *being
      built: a token and no golden image* must be there, and the job's page says whether the server
      had the first install queued when the provision's result came in.
      Then the two refusals that must **not** touch the port, each on a radio that has something
      to lose: offer the job to a slot **with a golden image** (`refusal: golden`, `port: unread`)
      and to a slot whose radio **answers a HELLO** (`refusal: answers`, `port: unread`). In both,
      `rak events` and the supervisor's counts must show **no reset pulse and no SWD traffic at
      all** — that is the whole promise, and the only place it can be seen on silicon.
- [ ] ★ **The stall, with the trace on** (task p10-06). The one item of this pile that is meant
      to come back with a *paste* rather than a tick, and the reason the pile exists: with a backlog
      of adverts the answer to an observations POST is lost almost every time, and the server's log
      says it was sent. It is §13's *The trace, from the console* - `trace modem on`, `lte up`,
      `agent obs` to see the backlog, `agent wake`, `trace modem off` - run **here**, where the
      adverts are, because a wake with nothing to post does not stall. Keep the whole paste; it is
      the only copy. The five things to read it for, and the two rails to check while it is on, are
      in §13.

## 19. A night that is not silent

From task p10-01 (`core/cycle/wake_reason.h`'s `timeAwayMs()`, `components/agent/agent_backend.h`,
agent-core at `6290e092` — the exit-node firmware's tasks p1.10-42 and p1.10-43). **This is the
section the pile exists for.** On the night of 8 November 2026 the unit woke 56 times and
meshmaster.dk heard from it on about every sixth wake: a call that fails sets a hold of 30 s or
more, the library saved what was left of it across the sleep, and **the sleep counted for nothing**,
so a 30 s hold was spent five seconds at a time across six wakes that each sent nothing. At the
unit's hourly interval that is six hours of silence after one failed call. The library now takes
the time away off the hold and this firmware measures it; these items are whether it did.

Needs §18 walked, and the unit on the battery with the cable out for the first item.

- [ ] ★ **The first boot of 0.1.3 loses the wake log, once.** The duty-cycle retained record grew
      by four bytes to carry the seconds a sleep asked for, and a record of another size in the
      same slot is not the same record, so the first boot after the update reads none. Expected, on
      that boot only: `wake` says **the record did not survive**, the last-ten list is this wake
      alone, the band is `unknown` and the next interval is **60 min** rather than the 15 the pack
      would have allowed. The wake after it is normal, with the band back and the list growing.
      Anything else — a record that did not come back on the *second* wake, or a band that stays
      `unknown` — is a finding and not this.

- [ ] ★ **A failed call costs one wake, not six.** Make one call fail and no more: `lte up`, then
      point `server.url` at a host that refuses (or pull the SIM's data for one wake), `agent wake`,
      and put it back. Then `agent state` on the **next** wake. Expected: the hold's line ends
      `hold 0 ms left; 30 s owed before the sleep, 810 s away, by the sleep timer` — the second
      figure is 90 % of the interval the last sleep asked for (810 s of a quarter of an hour,
      3 240 s of an hour) — and the wake **heartbeats**. The library's own line *N s of a wait the
      server asked for is still owed from before the sleep* must **not** appear: at any interval
      this unit sleeps, a 30 s to 120 s hold is spent whole by one sleep. If it appears, read the
      clause after the comma: since task p14-06 it names which of three measured this boot — *by
      the sleep timer*, *by the radio's uptime*, or *nothing could measure how long this board was
      away*, which is the only one that leaves a wait owed whole.

- [ ] ★ **And then the night.** Unplug, leave it, and read the morning: `wake` for the count of
      wakes and `agent state` for the heartbeat counter. **The two must be within a wake or two of
      each other** — 31 heartbeats against 56 wakes was the symptom — unless the server really was
      away, which the server's own page settles. This is the one item that cannot be checked any
      other way, and it is the acceptance of the whole pile.

- [ ] **A wake on the radio's line still owes the whole wait.** ~~Deliberate, and the right way
      round~~ — **this item is superseded by task p14-06**, which is §3's *A wake a person asked
      for, inside a wait*. It was deliberate while nothing on this board knew how much of a sleep
      had passed when the line moved; the radio knew all along, and a line wake is measured by its
      `uptime_s` now. Walk §3's item instead: `agent state` must read *N s away, by the radio's
      uptime*, and **no sleep this end could measure** is a line this firmware no longer prints at
      all.

- [ ] **A `Retry-After` the server really names, across a shorter sleep.** The one case where the
      wait outlives a sleep. Provoke a 429 with a long `Retry-After` (or ask on the server side for
      one), then `sleep 900` on the console — a person's sleep, shorter than the wait. The next
      wake must come back owing **the remainder** (`agent state`: *1 800 s owed before the sleep,
      810 s away, by the sleep timer*, and the library's *still owed* line present) and must not
      call before it. The wait was shortened, not forgotten.

- [ ] ★ **The read that would have been refused, priced as local.** The other half of this task
      (agent-core's p1.10-43), and the item the exit-node firmware's report asks for by name. A
      34-line `config.read` of the unit's **own** repeater — job 22032's shape, thirty keys — is now
      priced at its thirty-four reply waits, **272 s**, and not at 34 × (20 s gap + 8 s reply) =
      **952 s** of air it never touches. Queue it (*Read config* on the Configuration tab) and
      expect `ok` in **seconds** at `transactions` **0**, with no *wake budget* anywhere in the
      result's log. The figure is only visible as a refusal that no longer happens, so the way to
      see it is to make the wake small: `agent wake` is given the whole exchange bound, but a unit
      whose `kBackendBoundMs` were set between the two prices would have refused this job in
      seconds at no transaction before this change and must run it now.

- [ ] **A refusal that is a real one reads as local.** If a local job ever is refused, the message
      must carry the **272 s** figure and the clause *answered without the air*: that is what tells
      a reader the bound was the wake's and not the channel's. **952** appearing for a job of the
      unit's own repeater means the door is not answering for this radio — `agent id`'s `local
      door: open` line and the key beside it are where to look.

- [ ] **A job for a repeater that is not the unit's own is still priced as air.** The item that
      catches a door answering for too much. The second repeater of §17, over the air: a refusal
      must carry **952 s** and no clause, and a wake large enough must pace the job at the gap and
      count its transactions.

- [ ] **An empty `get` is a value.** Came with the sync (the exit-node firmware's p1.10-44) and
      costs one look: a `config.read` whose key list includes `guest.password` on a repeater with
      **no** guest password must bring `"guest.password": ""` back under `values`, and no
      `get guest.password: >` line under `raw`. Before the sync the key arrived as a raw line and
      the server left its stored guest password alone.

## 20. What a wake did

From task p10-02 (`interfaces/backend.h`'s `Reached`, `core/cycle/wake_reason.h`'s `kDid*`,
`core/cycle/wake_cycle.cpp`'s `journalWake`). The night of §19 was read wrong twice, in this
firmware's own words: `wake` gave each wake's length and nothing else, and the journal said *the
backend was reached* about wakes that had sent nothing. These items are whether the console now
says what each wake did. **Nothing here needs a night of its own** — §19's walk produces every
case — and nothing here changes what the unit does, only what it says it did.

- [ ] ★ **`wake`'s letters, read against `lte` and `agent state`.** After a few wakes on the
      battery, `wake` must print the legend *M the uplink came up, S the server answered, J a job
      ran; '-' not, '?' not recorded* and then three letters beside each wake of the list.
      Expected on a healthy unit with nothing queued: **`MS-`** for every wake, `MSJ` for a wake
      that ran a job, and `M--` for a wake whose heartbeat failed. Check them against `lte` (the
      attempts and the failures) and the server's own page: the two readings that went wrong on
      7 November were exactly *did the modem come up* and *did the server answer*. **No line of
      `wake` may run past 100 columns.**

- [ ] ★ **A wake that never reached sleep shows `???`, and only that one.** The wake that was
      running when the cable or the reset took it has no letters: `wake` prints `???` and *it
      never reached sleep*. A `???` beside a wake that *did* reach sleep would mean step 10 is not
      writing the bits down.

- [ ] ★ **The journal says *reached* only when the server answered.** `journal` after a wake that
      heartbeated must carry *the backend was reached*; after a wake that sent nothing it must
      carry **none** of that and instead *nothing sent: …* with the reason — and the one to look
      for is `nothing sent: a wait still owed, N s` on a timer wake, which is §19's symptom made
      visible. A unit before `server.token` is set says *nothing sent: not configured* in its wake
      record line at every wake and writes **no** journal entry for it: one entry a wake would
      wrap the 1024-entry log in ten days, and this is the item that catches it if it does.

- [ ] **`agent wake` names which of the three it was.** Its last line is *asked for something (the
      backend answered)*, *nothing to do (a wait still owed)*, *the exchange failed (it did not
      say)* and so on. With the token deliberately wrong (set a bad `server.token`, then put the
      right one back), two wakes in a row must read *halted on a 401* and *the loop did not run* —
      and no part of either token may appear in any line of it.

- [ ] **The wake record line of a unit that sends nothing.** The one line the port prints at every
      wake ends `, nothing sent: <reason>`; an answered wake's line has no such clause. This is
      what a person watching the port at 3 a.m. reads, and it is the cheapest of these items.

## 21. What the unit says about itself

From task p13-01 (`twinoak.report`, `core/console/report_source.h`,
`components/agent/firmware_jobs.cpp`). A unit on a mast is read through meshmaster.dk or not at
all, and what it answers with is **the console's own lines**: a section is a console command,
printing into the result instead of into the port. So every item here is the same test — *is the
section the same bytes as the command typed on the cable in that same wake* — and that is a thing
only a unit and a server together can show. **meshmaster.dk's task 216 has to be deployed first**;
until it is, nothing here can be asked for.

- [ ] ★ **A report, against the port.** Queue a `twinoak.report` for
      `wakes, agent, uplink, jobs`, then `agent wake` on the cable. Type `wake`, `agent state`,
      `lte` and `agent jobs` immediately afterwards and read the job's page beside them: the four
      sections must be **those four commands' own lines**, in the order asked, each ending at its
      last line. A section that reads like a summary of a command rather than the command is this
      task's whole premise failing.

- [ ] ★ **The 13 November question.** With a wake request sent from meshmaster.dk to a unit on
      the mast, ask for `wakes` and `agent` afterwards. Read: did it wake at that time, by what,
      how long was it awake, did the uplink come up, did the server answer — and what wait was
      still owed. **This is what the first open item of `tasks/phase-13/FOLLOWUPS.md` is to be
      decided from**, and `journal`'s dated wake entries are where the wakes under the top of the
      list are timed.

- [ ] **All eleven sections in one answer.** Ask for every name. On a unit that has been running a
      while the result will be full: the last section written comes back `cut` **at a line end**
      (never half a line), and the ones after it are named in `left`. Ask again for just those,
      and they come back whole. Measured in the simulator: eleven sections of a fresh unit are
      ~7 kB, and a full result is ~7.7 kB of the 8 000 the contract allows.

- [ ] **Two reports in one hour, against the wake's bytes.** The second one may not fit the wake's
      32 kB: it must be **kept and posted at the next wake**, not dropped. `agent jobs`' `buffer`
      line shows it waiting and `agent state`'s *result(s) posted late* counts it. A report that
      vanished is the thing to catch here.

- [ ] **A report changes nothing.** Ask for all eleven twice in two wakes, with nothing else
      happening in between. `rak events`, `agent obs`, `power` and `journal` on the cable must
      read the same before and after: no event taken out of the queue, no advert pulled, no
      battery sample added, no journal entry written.

- [ ] **No secret and nothing a stranger said.** With the token, the SIM PIN and a repeater
      password all set, and a scanner line heard: grep a report of all eleven sections for each.
      The token and the PIN appear as *set* and never as a value; the scanner's words appear
      nowhere at all.

- [ ] **The `radio` section with the radio's jumper pulled.** It must come back with `rak status`'s
      refusal line in it, promptly, rather than holding the wake open on a link that is not there.

- [ ] **The four new console lines, on the port.** `wake`'s `the clock: <epoch>, from <source>`;
      `journal`'s wake entries reading `seq <n> at <epoch>`; `agent state`'s own clock line; and
      `rak events` printing the link's counters (`link: ...; retries, timeouts, drops, events`)
      before the events themselves. All four were seen in the simulator and none on a board. **No
      line of any of them may run past 100 columns.**

## 22. What is kept for the asking

From task p13-02 (`walter_agent/call_log.h`, `core/cycle/wake_counters.h`,
`core/cycle/wake_reason.h`). Three things a unit forgot before this release, each answering a
question 13 November 2026 could not be answered from: *which calls failed and with what*, *why a
wake sent nothing*, and *what woke it*. §21's report is how they are read from a server; these
items are them against the cable and a real network.

- [ ] ★ **A failed call, on a real network, and the list a boot later.** With the unit attached,
      point `server.url` at a host that answers 503 (or pull the SIM's data while a wake is
      running). `agent calls` must name the call, what came back and the wake's number. Then
      `sleep 60`, let it wake, and type it again: **the same list, with the same wake numbers**.
      Then pull the power, put it back, and type it a third time — the list is in the settings
      store and a power cut does not take it.

- [ ] **The eighth and the ninth.** Nine failures in a row (the host that answers 503 is the
      easy way): the list holds eight, newest first, and the oldest is gone. The counters line
      says `9 recorded`, `1 pushed out`.

- [ ] **What a real failure looks like.** The interesting entries are the ones no simulator
      writes: a handshake that failed on the modem, a socket the modem stopped answering for, a
      timeout at the wake's budget. Bring back the words `agent calls` printed for each — they
      are `interfaces/http.h`'s sentences, and this is the first time they are read off a board.

- [ ] ★ **Why a wake sent nothing, for a wake on the radio's line.** Make one call fail (above),
      so a wait is owed, and then have the radio raise an attention inside that wait — `rak`
      side, or a wake request from meshmaster.dk. The unit wakes, sends nothing, and goes back to
      sleep. `wake` must then read `; nothing sent: a wait still owed, <n> s` against that entry,
      and the seconds must be the wait the server asked for. **This is the line the first open
      follow-up of phase 13 is to be decided from.**

- [ ] **And for the uplink's backoff.** With the SIM out or no coverage, let two wakes fail to
      register; the third wake's entry must read `; nothing sent: the uplink's backoff`.

- [ ] **The wake log starts again, once.** The first boot of this release reads no wake record —
      the record grew by two bytes an entry — so `wake` says *the wake log starts at this wake*
      and the spurious count, the band's hysteresis and the faults in a row all begin again. One
      wake, and then it is normal. Check it happens exactly once.

- [ ] **The four counters on the exit node's page.** After a day: `wakesTimer`, `wakesRadio`,
      `wakesSpurious` and `wakesSilent` in the unit's *Counters* row on meshmaster.dk, and they
      must agree with what `wake` and `journal` say happened. A `wakesRadio` that stays 0 while
      wake requests are being sent is the 13 November fault, visible from a desk at last.

- [ ] **What it costs the flash.** `agent state`'s counters and the NVS wear: a wake now writes
      `agent_wakes` as well as `agent_state`, and `agent_calls` only when a call failed. Watch
      that a unit with a healthy server writes exactly two values a wake and no more.

## 23. A trial the wake before it cannot sink

From task p14-05 (`core/update/self_update.h`, `components/agent/agent_backend.cpp`,
`core/cycle/wake_cycle.cpp`). On 15 November 2026 v0.1.6 went on trial owing a wait an older
image's failed call had left, sent nothing for five minutes, and rolled itself back for a server
it had never asked. These items are that fault reproduced on silicon and then not reproduced.
Walk them with a release that is **not** wanted on the unit: item 3 puts an image on the bad
list, which is S-6 doing its job.

- [ ] ★ **A trial that owes a wait.** Make a call fail first — `set server.url` to a host that
      refuses, one wake, then set it back — so `agent state` shows a hold owed. Then offer and
      apply the next release from meshmaster.dk and watch the console through the restart.
      Expected: the trial's boot line, `agent state` reading `… s owed before the sleep` and then,
      on a line of its own since task p14-06, `… s of a wait was laid aside: this image is on
      trial`; a heartbeat on the wire in the trial's **first** wake, and `self-update: on trial ->
      confirmed`. **This is the one that matters.**

- [ ] **A trial whose first heartbeat fails.** A Faraday bag over the LTE antenna for the first
      half-minute of a trial, then off again. Expected: `self status` during the trial reading
      `uplink failed, trying again (1 sent, the last: the server was not reached)`, then a second
      heartbeat and a confirmation; `agent state`'s last line counting the trial's own heartbeat
      and the asks its wait held off.

- [ ] **A trial rolled back for want of an uplink.** The same, with the coverage away for the
      whole five minutes. Expected: a rollback at the window's end, and after the restart
      `self status` saying `N heartbeat(s) tried in 300 s; the last: the server was not reached`,
      with the same sentence in the apply's result on meshmaster.dk. Then check the image is on
      the bad list.

- [ ] **The owed result after a rollback.** From the same walk: the old image's **first** wake
      after the rollback posts the result (`agent state`: `N s of a wait was laid aside: a
      result is owed`, on a line of its own since task p14-06; the words were `a rollback's
      result is owed` until task p25-02), not the timer wake
      after it. Read the result's timestamp on meshmaster.dk against
      the unit's `journal`.

- [ ] **An apply's result goes straight after the heartbeat** (task p25-02). The unit in service
      first: the apply that puts this image on it reads *succeeded* on meshmaster.dk **within
      minutes of the switch**, whatever its `observations` post then does. On the unit:
      `agent jobs` has no line beginning `owed` for the Walter's own apply, and the trial
      boot's log has `wake: a result is owed, so a first heartbeat goes alone and the result
      straight after it` followed by `jobs: the Walter's own apply N: committed, posted after the
      restart` **before** the line of the claim. At the desk, with a server log to read: the
      trial wake's calls are `config`, `heartbeat`, `jobs/N/result`, `heartbeat`, and then the
      rest ([`cycle.md`](cycle.md), *The order of a wake's calls*) - two heartbeats in that wake
      and one in the wake after it.

- [ ] **The result of a trial whose radio was slow to answer** (task p26-04; tested on the host
      only, and it cannot be made at will - the next trial on a unit whose radio is slow to say
      HELLO is the one to read). The job reads *succeeded* on meshmaster.dk from the trial's own
      wake all the same, and that wake's log has the claim **before** `jobs: the Walter's own
      apply N: committed, posted after the restart`. The next wake sends **one** heartbeat and no
      result.

- [ ] **The heap, on the board.** `heap` at the console on the first boot of this release,
      against `tools/heap_at_start.py`: the model says the main task is created with 11 512 bytes
      to spare and that the tightest big allocation has 116. The model is a model.

## 24. The sleep after an update

From task p15-01 (`core/image/store.cpp`, `core/cycle/wake_cycle.cpp`). The unit in service woke
140 times in the 13 hours after its radio update of 15 November 2026 - every 5 minutes 40 seconds
against the 15 minutes it was set to - because a promotion leaves the candidate area's record void
with the markers of its own download still above it, and those read as a download half done. These
items are that, read off a unit that has taken an update. **No port is opened by a session**: this
is the walk after the release.

- [ ] ★ **A wake after a radio update sleeps for the interval.** On a unit whose radio has been
      updated by this firmware (so its candidate area is the old golden image's), read `journal`
      at the console or *Fetch now* on meshmaster.dk's Diagnostics tab. Expected: every wake line
      saying `next 15 min` - the interval `wake.interval` is set to - and **none** of them saying
      `the sleep was shortened`; the wakes in an hour about a third of what they were before the release (four, not eleven).

- [ ] **The candidate slot says plainly empty.** `image list` on the same unit: `candidate  empty`,
      and not `empty; a transfer of sha256 … stopped at N of M bytes (it can be resumed)`. The same
      slot on meshmaster.dk's page for the unit: nothing held, and no download part done.

- [ ] **And a download that really is half done still shortens it.** Offer a release, let one wake
      take part of it (the wake's download budget stops it at a 64 KB boundary), and read `journal`:
      that wake's line says `the sleep was shortened` and `next 5 min`, and `image list` says
      `empty; a transfer of sha256 … stopped at N of M bytes`. The next wake resumes from N and the
      wake after the download finishes is back to `next 15 min`.

## 25. What a wake was doing when it was ended

From task p15-06 (`core/cycle/wake_progress.h`). The night of 17 November 2026 ended two wakes by
the bound - 01:29 and 02:05 UTC, each holding meshmaster.dk's hourly `status` job of this unit's
own repeater - and nothing anywhere said what those five minutes had been spent on. One retained
line now does. These items are whether that line is written and whether the boot after prints it;
**nothing here changes what the unit does**, only what it says it did.

- [ ] ★ **A wake held past its bound, and what the next boot says.** With the cable in,
      `stay off` first (the bound does not apply while `stay` is on), then `agent wake` on a unit
      whose server is reachable - and **pull the cable** while the exchange is running. A minute
      of USB grace later the wake's bound ends it by reset. Plug the cable back in and read:

      * `wake`'s list of ten: the entry under *this wake* says *it never reached sleep (a reset,
        a crash or the bound)* and under it, on a line of its own, `it was in: step 8 (backend),
        …`. **No line may run past 100 columns.**
      * `journal`: two lines, *the wake before did not reach sleep (watchdog)* and the same
        `it was in:` phrase. A *watchdog* and not a *reset*: this firmware's own bound records
        who asked (`core/cycle/wake_guard.h`).
      * `agent heartbeat`: `"wakesMidway":1`, and one more for each such wake after it.

      What the phrase names depends on where the wake was when the cable went, and any of these is
      a pass: `a \`status\` job, N request(s)`, `the call out: \`heartbeat\``, or the step alone.
      What would be a **failure** is `no step written down` - that would mean the wake cycle is
      not writing the step as it goes.

- [ ] **A bench session that ends tidily leaves no word.** `stay on`, wait, `stay off`, let the
      wake sleep: the next boot's `wake` has no `it was in:` line anywhere and `journal` has no
      *did not reach sleep* entry. And a boot with the cable in that is simply reset by hand - no
      `cycle now`, no `agent wake` - leaves none either: it never ran a step, which is not a
      fault.

- [ ] **`wakesMidway` on the exit node's page.** After the item above, *Fetch now* on the
      Diagnostics tab and the counter is there beside `wakesTimer`, `wakesRadio`,
      `wakesSpurious` and `wakesSilent`. A unit that has run 0.1.8 keeps those four across the
      update: the stored value is read in either shape.

- [ ] **A power cut leaves the word behind and keeps the total.** Pull the power while a wake is
      running, then power up: `wake` has no `it was in:` line (RTC memory went with the power,
      which is honest), and `agent heartbeat`'s `wakesMidway` is what it was - the settings store
      is flash.

- [ ] **The telemetry ring starts again, once.** The first boot of the release that carries this
      task reads no telemetry record: its retained slot gave twelve bytes to the new one and a
      record of another room is not the same record. `wake cycle` shows no kept readings at that
      one boot, and the boot after it has them again. Nothing else of RTC memory is lost - the
      boot log, the supervisor's day, the uplink's backoff, the TLS trust table and the wake log
      are all byte for byte where they were.

## 26. The agent core at 0.7.3

From the sync pile's task 01, the bump of the copied agent core from `v0.6.0`+8 to **`v0.7.3`**.
Three of its thirteen upstream tasks change what a person can see, and none of them has been on a
board: everything below was tested against simulators only - a simulated stock repeater behind the
RAK and a scripted meshmaster.dk - so these items are the first time a real repeater and the real
server see them.

- [ ] ★ **Every value of a configuration read is under its own key.** `agent job config.read` on a
      neighbour over the mesh, and the same on this unit's own repeater (the local door). Stock
      firmware reflects the two characters and the `|` this firmware now puts in front of every
      console line of a job, and the reply is only taken as that line's answer when it carries
      them - so what this proves is that a real repeater reflects it: **every key's value is its
      own** (`name` the name, `tx` the transmit power), and **no value has a `|` in it**. A read
      whose values are shifted by one key, or one where every line reads *no reply*, is the
      failure this item exists for: the first would mean the prefix is not reflected and the old
      swap is still possible, the second that it is reflected in a way this end does not read.

- [ ] **A region map loaded into a repeater by a job.** A `config.apply` whose plan carries the
      `regions` entry (`region load`, the map's lines, the one-space line that ends it). The
      loader's lines go out bare and nothing waits for a reply to them, so this is the one
      sequence where this firmware gives up an exchange the radio is still waiting on before it
      sends the next line. All of them must leave: the job's result ends with the repeater's own
      `OK - loaded N regions`, `region` read back afterwards shows the map, and **no line is
      reported as *the packet could not be built*** - which is what the radio answers when it is
      still awaiting the line before, and what this bump fixed.

- [ ] **The same adverts are not stored twice.** The unit's observation batches on the exit node's
      page after a night of hourly wakes: the hundred newest rows must be the neighbours it heard
      and not the same handful over and over. A batch the server took but whose answer did not
      reach the board goes out again after the sleep **under the id it was built with**, and the
      server answers *had it already* - the log line for which is *the server had this batch
      already*. Six wakes in a row sending 13, 14, 15, 16, 17 and 18 adverts for 19 distinct
      neighbours was the failure of 16 November 2026 that this is the fix for.

## 27. A batch waiting for its answer

Task p15-04, the half of the kept batch id that is this board's. The library keeps the batch
across the sleep; this firmware says **since which wake** it has been waiting, in `agent obs` and
so in the report's `observations` section. Tested here against a scripted meshmaster.dk whose
answer to one post is lost on purpose; what a real unit adds is a real lost answer, which is the
one thing no simulator decides (§13's ★ line and `tasks/phase-15/FOLLOWUPS.md` are still where
the cause of that is chased).

- [ ] **`agent obs` names the batch that is waiting.** On the unit in service, over a night of
      hourly wakes: *Fetch now* on the Diagnostics tab and read the `observations` section. While
      a post's answer is being lost there is one line more -
      `a batch is waiting for its answer: N advert(s) since wake 1214, as obs-…` - and the wake
      it names must be the **same number** as the `observations` entry of `agent calls` for the
      failure that lost that answer, or earlier. A line that moves its wake forward at every wake
      would mean the batch is being rebuilt rather than kept, which is the failure of
      16 November 2026 coming back.

- [ ] **It goes when the batch goes.** The wake after the one whose post the server answers: no
      such line at all, and the ring back to `0 of 64 waiting`. The value behind it
      (`agent_batch`) is erased then, so a unit whose posts are all answered carries none.

- [ ] **The exit node's page.** Over the same night, the count of distinct neighbours in the
      unit's newest hundred rows against the count of adverts its heartbeats say it heard. They
      must agree: that is §26's third item read from the other side, and the number that was
      three times too high before.

## 28. The agent core at 0.7.7

From the sync pile's task 02, the bump of the copied agent core from `v0.7.3` to **`v0.7.7`**.
Eight of its upstream tasks, and **one** of them changes what a person can see on this unit
without anything here asking for it: a claim whose answer does not come back whole is now made
once more in the same wake. Everything below was tested against a scripted meshmaster.dk only -
nothing of it has been on a board, and the one thing no simulator decides is a real answer going
missing.

- [ ] **A claim whose answer was lost, and the work still done in that wake.** On the unit in
      service, after a night of hourly wakes: wherever `agent calls` shows a `claim` entry that
      says *nothing answered*, the wake it names must still have run its jobs - the exit node's
      page shows their results at that wake and not an hour later. Before this bump such a wake
      did nothing and the jobs it had been leased sat until their leases lapsed, which is the
      evening of 21 November 2026 at Bellevue. Two `claim` entries at the same wake number are
      the expected shape, not a fault: the first is the lost one and the second is the one that
      was answered.

- [ ] **And nothing done twice.** Over the same night, on the exit node's page: no job with two
      results, and no download or flash of the radio begun twice. The claim now says which
      results this unit is still holding, and the server hands back only what it has heard
      nothing about; a job handed back whose result the unit kept is answered with that result
      and is not run again. A second run of the same job id is the failure this item exists for.

- [ ] **Replies still come home flooded.** Nothing to do, and here so that it is not read as a
      fault: the library can now teach a repeater the way back to the exit node, and a Walter
      tells none - its link to the radio has no request for it. So a job's log says *this mesh
      tells no way back* and each reply reads *route unknown*, and a trace still says nothing
      about the way an answer will take. The Heltec's own firmware is where that gain is.

## 29. A wake that takes what is waiting

From task p18-02. The band of the battery now says how many claims one wake may make - eight in
`plenty`, four in `normal`, one in `saving` - so a wake takes jobs until none are left or the
battery says sleep. Nothing here has been on a board: every case was run against a scripted
meshmaster.dk, and the two things no simulator settles are what a wake of several claims costs the
pack and what it does to a real LTE plan's bytes. **meshmaster.dk's pile 4.47 has to be deployed**
for any of it: the server's `jobsWaiting` in a result's reply is what a wake claims again on.

- [ ] ★ **A report, a scanner image and a session queued, and one wake.** Queue all three on the
      exit node's page and wake the unit once (*Wake it up*). Before this task that was five
      wakes and the better part of five hours; it should now be **one**, with the report and the
      offer in the first claim, the session in a claim of its own, and the unit asleep after it.
      What to read: the exit node's page has a result for every one of them at the **same wake
      number**, and the console's `agent wake` or a `twinoak.report` of the `jobs` section says
      *N claim(s), M job(s) run; the last was the last: nothing waiting*.
- [ ] **The journal's line for that wake.** `journal` at the cable, or the `journal` section of a
      report: the wake's entry carries *N claim(s), M job(s) run; the last was the last: …* on a
      line of its own. A wake of one claim writes no such line - it is what every wake did before
      this - so the line itself is the evidence that the wake claimed again.
- [ ] **What it cost the pack.** The same reading §17 asks for, now against a wake that does
      eight claims instead of one: the battery before and after a wake that empties a full queue,
      against a wake that claims once. That is the number `kClaimsPlenty` and its four neighbours
      are placeholders for - and the one that decides whether eight is generous or mean.
- [ ] **The bytes.** `kWakePostBytes` is 32 kB a wake and a wake of eight claims can reach it:
      the host suite measures sixteen one-section reports at 19 469 bytes and six whole-console
      reports at 32 684, which keeps two results for the next wake. On the unit: a wake whose
      `agent wake` says *a result kept* is that cap, and the plan's own bytes for the day are the
      other half of the reading (`tasks/phase-18/FOLLOWUPS.md` has it as Thomas's to decide).
- [ ] **A wake after a session, and after an apply.** Both take the radio away and both end with
      it starting again. A wake that ends *the radio is away* is the unit refusing to take more
      work on a radio that did not come back - which is right - and a wake that ends *nothing
      waiting* after a session is the radio back and the supervisor calling it healthy. Either is
      a reading and not a step; what must **not** happen is a session or a flash begun twice in
      one night, which the exit node's page shows as two results for one job.

## 30. The agent core at 0.7.19

From the sync pile's task 03, the bump of the copied agent core from `v0.7.7` to **`v0.7.19`** -
twelve releases in one. **Two** of them change what a person can see on this unit without
anything here asking for it: every heartbeat now says `accessList`, so meshmaster.dk may mark a
claim `login: none` and such a job logs in to nobody; and a result the server answers with a
verdict - 400, 404, 409, 410, 413 or 422 - is now dropped instead of being sent again at every
wake for ever. Everything below was tested against a scripted meshmaster.dk and a simulated RAK
only; nothing of it has been on a board, and the two things no simulator settles are what a real
repeater does with a request that carries no login and what the server really answers a bad result
with.

- [ ] ★ **A job the server marks `login: none`, on a real repeater.** Put this unit's key in the
      repeater's ACL (`setperm` on its console, which is what the server reads `accessList` as
      permission to rely on), then ask the exit node's page for a status of that repeater. What
      to read on the job's page: `login: none`, **one** packet sent and no login at all, and an
      answer. Before this bump every job of every type began with a login. The failure this item
      exists for is a repeater that answers a bare request with nothing: the unit then reports
      `unreachable` after three tries, which is three packets spent on a repeater that was never
      going to answer - and if that is what happens, `accessList` is a word this unit should stop
      saying (`components/agent/identity.cpp`).

- [ ] **The three tries, and `client_tx`.** The same job, read at the cable: `rak mesh status`
      before and after, or `agent jobs`. A `none` job's one command may go out **three** times
      where a job that logs in sends it twice, and the radio's `client_tx` must move by exactly
      as many as the job's log says went out - one per try, never two. That is rail R16 on a real
      radio; the host suite holds it over a simulated month.

- [ ] **A route survey.** From the exit node's page, a `route.flood` for a neighbouring repeater:
      **one** flooded login and nothing else on the air, and the route its reply came back by in
      the result. A survey that names a **region** comes back `unsupported` with nothing sent -
      that is the link protocol and not a fault (§6.5 has three modes and none that names a
      region; `tasks/phase-18/FOLLOWUPS.md`), and it is here so that a person reading the page
      does not take it for one.

- [ ] **A result the server will not take.** Only the server can refuse one for real. If the
      exit node's page ever shows a job whose result was **rejected**, the unit's `agent calls`
      must show that post **once** and the result must be gone from what it holds: `agent jobs`
      says nothing is owed, and no later wake posts it again. Before this bump such a body was
      re-posted at every wake until the unit was reflashed.

- [ ] **The heap went up by about eight kilobytes.** `heap` at the cable, or the `heap:` line of
      the boot, against the release before this one: `sizeof(mm::JobRunner)` fell from 66 472 to
      60 496 bytes and the allocator's block with it, so the board should report **about 8 kB
      more free** than it did. A reading and not a step - and the one number that says whether
      the figure QEMU prints (54 816 bytes at the main task's creation, an upper bound) tracks a
      real board at all.

## 31. A modem call that is not answered

From task p24-01, which exists because of 27 December 2026: wake 722 of the unit in service
dialled a host that answered nothing, the modem's library gave up at its own 30 seconds, and
every call into it afterwards waited for ever - so the unit never slept. Since that task one
unanswered call ends the asking for that boot, the modem is reset by its line, and the wake goes
to sleep. **Everything about it was tested against a simulated modem and a simulated library
only.** The unit in service has run it since 30 December 2026 and answered one of the three things
no simulator settles: a modem reset by the bare pulse, with nobody speaking to it, stays awake
(the second item). The other two are still to be seen: whether the modem really answers a
swallowed dial at its own 20 seconds, and whether the pulse this firmware gives is the one the
library gives.

- [ ] ★ **A server that swallows the connection.** Point the unit at a host that accepts nothing
      and refuses nothing - a firewall rule that drops the SYN is the plainest (`http get
      https://<that host>/` after `lte up`, or `server.url` set to it and a wake). Expected: the
      dial comes back **refused after about 20 seconds**, not 30, the call fails as *the modem
      refused the connection*, **the next call is made**, and the wake ends in its sleep.
      `journal` has **no** `the modem did not answer` line: the modem answered. If the dial takes
      30 s and `lte` says ``the modem did not answer `socketDial` ``, the modem is not honouring
      the 20 s it was given (`kSocketConnectTimeoutS`, `components/modem/include/modem/walter_tls.h`)
      and that is a finding - the rule below will still have put the unit to sleep.

- [ ] ★ **The load of the sleep after a call that was not answered.** *(This item was "the load
      after the modem is reset by its line" until task p25-03. The unit in service answered that
      one on 30 December 2026: **25.3 mA** over an hour with one ordinary wake in it, against
      15.4 and 16.8 mA the same morning on the firmware before. The pulse restarts the modem and
      leaves it awake.)* Since p25-03 a wake in which a call was not answered ends in **a
      restart**, and the boot after it starts the library, asks the take-down, and sleeps what
      was left of the wake's sleep (`docs/cycle.md`, *A call that was not answered*). **Tested on
      the host only: no board has run that boot.** A healthy modem leaves no call unanswered for
      the asking, so the desk makes one: §35's `stall unanswered`, with the cable out.

      **The figure to bring back** is the radio's own total of the unit's load over the hour
      that follows that boot: what an ordinary hour reads, **15 to 17 mA** on the unit in
      service, and **not 25**. And the three times of it, from the load: how long the wake was up
      (the thirty seconds of the call are in it), how long the one boot more was (seconds: the
      modem's start and one command), and that the wake after came **on the beat** - an interval
      after the stalled wake began, not an interval after the extra boot. `journal` has the
      lines of §35's block, and the last of them ends `then asleep for the N s left of M`.

      If the hour reads about 25 mA, the take-down that was asked did not put the modem to sleep
      after a reset by the line, and that is the finding: bring back the journal's line (it says
      the take-down was `asked`, or which call `was not answered`) and `lte` typed in the wake
      after.

- [ ] **The same, with the modem left up.** `lte up`, wait for it to register, then press the
      board's reset button (not `reboot`: a reset in the middle of a wake is the case) with the
      battery low enough, or the backoff long enough, that the wake after it leaves the modem
      alone. Before task p24-01 that unit slept with its modem registered until the next wake
      that used it; p24-01 reset it by its line, which left it awake (the item above). Since
      p25-03 that boot **starts the library and asks** - no call of it went unanswered, so it
      may - in the same boot, with no restart. Expected: the load falls to the sleeping figure
      within the minute, **and the hour after reads 15 to 17 mA**, not 25.

- [ ] **A scope on the reset line**, once: GPIO 45 goes low for about 10 ms and comes back, once
      per boot at the most from this firmware - and once more in the boot that puts the modem
      down, from the library's own start (`WalterModem::begin()` in a boot that is not a wake
      from deep sleep). It is the library's own pulse (`WalterModem::reset()`), given from
      `components/platform/pins.cpp` - and the pad is **held** afterwards, as the library holds
      it, so it must still be high through the deep sleep.

- [ ] **If it ever happens on a mast,** this is what to read: `journal` has `wake N: the modem
      did not answer <call>` with *the modem was reset by its line; not asked again that boot*
      under it; the wake's own line ends `nothing sent: a modem call was not answered`; `agent
      calls` shows the call it happened in with the same words; the line after it in `journal`
      is `wake N: its modem had been reset by its line; one boot more to put it down by a call`
      (task p25-03), with how that boot ended under it; and **the next wake is an ordinary
      one**, on the beat. A unit that says it at most wakes, and always for the same call, is the
      thing to bring back - with which call. Where that boot was not answered either the line
      after it is `the modem is awake through this sleep: reset by its line and not put down by
      a call` (task p26-03), `reboots` in a report says `the modem was left awake by its reset
      line` until a take-down is answered, and the journal says when it was (§35, under `stall
      unanswered`). **Tested on the host only.**

## 32. A wake ended from outside its own task

From task p24-02. Since it, a second task asks once a second whether the wake has to be ended -
the bound, and a modem call that has not returned at its ceiling - and restarts the board if so,
with no help from the main task. **All of it was tested on the host, against a simulated clock
and a library that can be told never to return; the task itself was started in an emulator and
nowhere else.** No board has run it. A healthy modem never gives the fault for the asking, so the
steps marked *stall* are walked with `stall modem` and `stall main` (task p24-05), and **§35 has
how a stall is armed and the lines each must leave**; the rest can be done with what is on the
console.

- [ ] ★ **The boot line.** The second line of a boot now ends `; the second task's 3072-byte stack
      is static, <n> of it never used ('heap')`. Write the number down, then type `heap` after the
      unit has been up ten minutes with a cable in and write down its `second task stack:` line.
      Expected: about 2 300 never used both times (the emulator said 2 292), and **never under
      1 000**. A `WARNING: the second task would not start` line at boot is a finding and the unit
      is not to go on a mast.

- [ ] ★ **The bound, with the main task still well.** Pull the cable from a unit whose wake is
      held open and that has nothing to do (no token is the plainest). Expected, as before this
      task: a minute's grace and then the five-minute bound end the wake, the next boot's `wake`
      reads `watchdog`, and **`journal` has the main task's own line for it**. The second task
      asks at the same second and must not get there first in a way a person can see: no `ended
      from outside its own task` line, because no modem call was out.

- [ ] ★ *stall* **A modem call that never returns.** §35's `stall modem`: armed at the cable,
      `sleep 60`, the cable out. Expected: **105 seconds after the wake's first modem call the
      board restarts by itself** (`begin`, three commands; a call of one command would be 45 s).
      After the boot: `journal` has *the wake before wake N was ended in a modem call:* with
      `` `begin` did not return in 105 s `` and *counted as a failure of the uplink* under it,
      `reboots` says *a modem call did not return* and the call, and `wake` has the same words
      under that wake's entry. A stall does nothing while a cable is in, so the case *with a
      cable in and with `stay` typed* is not one the bench can make: it is held by the host
      tests alone.

- [ ] *stall* **Twice in a row.** Not with a stall: one is taken off before it stalls and the
      boot after is by design an ordinary one. Two such ends in a row are a modem that really
      hangs twice, and what the third boot does then - step 6 skipped with *two wakes in a row
      ended in a modem call*, the journal's *the second in a row, so the modem is not started in
      this boot* - is held by `host_test/core/cycle/test_a_wake_ended_from_outside.cpp` and is
      what to look for in a journal brought back from a mast.

- [ ] *stall* **A main task that stops anywhere else.** §35's `stall main`. Expected: five
      minutes after the wake began, a restart; the next boot reads `watchdog`, **and nothing in
      the journal was written by the wake that was ended** - what there is, the boot after wrote.

- [ ] **The load, across the restart.** A scope or a meter on the supply while the second task
      ends a wake inside a modem call: the modem is still up after the restart (nothing took it
      down - the restart is all the second task does). The boot after is a wake that starts the
      library and brings the uplink up, so the modem comes down **by a call**, at that wake's
      sleep. *(This item said "by its reset line" until task p25-03; that is the second such
      boot in a row and no other, `core/uplink/modem_calls.h`, row 6.)* Bring back how long the
      modem was up across the two and what it draws. It is the cost of one such wake, and
      nothing has measured it.

- [ ] **If it ever happens on a mast,** read `journal` and `reboots`: which call, and how often.
      One such line in a month is a modem that hiccuped. The same call at most wakes, or `the
      second in a row` at all, is a modem, a SIM or a supply to bring back.

## 33. A unit that is switched on checks in at once

From task p24-03. A power-on owes no wait, and until the server has answered once the sleep is a
minute, three times at the most. **Tested on the host only, over a simulated server; no board has
run it.** With no cable in: a boot that finds a USB host is a person's and runs no wake cycle.

- [ ] ★ **Off and on at the desk.** A unit in service, its token set, switched off for a minute and
      on again. Expected: **heard on meshmaster.dk within two minutes of the switch**. Write the
      seconds down; nearly all of them are the attach and the first connection.

- [ ] **The same, owing a wait.** Read `agent state` at the cable until it shows a hold (a failed
      `observations` post leaves one at most wakes), then pull the cable and switch off and on.
      Expected: heard as above, and in that wake's console output or the report's `journal` no
      `nothing sent: a wait still owed`.

- [ ] **The module's reset button**, no cable in. Expected: the same again, and `wake` and
      `reboots` read afterwards begin at that press.

- [ ] **With nobody to answer.** The antenna off, or the SIM's service stopped, and the unit
      switched on. Expected on a meter: four wakes a minute apart, then the interval of the band;
      `journal` afterwards has one `duty cycle, switched on, not heard by the server yet: a minute,
      2 more`. Write down what the four wakes cost: each is an attach that failed.

- [ ] **A `reboot` keeps its wait.** Typed at a unit that owes one, and the cable pulled. Expected:
      `wake` in the boot after says `nothing sent: a wait still owed` where the wait had not run out.

## 34. The chip's own watchdog under the bound

From task p24-04. Under the two tasks that end a wake there is now the chip's own RTC watchdog,
armed with each wake's bound and a minute and switched off before every sleep. **The rule was
tested on the host through a seam; the register calls have run in an emulator that has no such
watchdog, and on no board.** Nothing below has been seen.

- [ ] ★ **The boot line.** After the `heap:` line a boot prints `the chip's watchdog: there;
      4260 s (the longest bound and a minute) fits it at <n> Hz (slow clock measured <m> Hz,
      nominal 136000)`. *(Since task p25-04 `reboots` prints the same sentence under its list, and a
      report's `restarts` section with it: no cable is needed to read it.)* Write down `<n>` and
      `<m>`, at room temperature and - if the unit has
      been outside - cold. Expected: `<m>` within a fifth of 136 000, and `<n>` the larger of
      `<m>` and 136 000. `not there` on a board, or a `WARNING` line, is a finding and the unit
      is not to go on a mast.

- [ ] ★ **A day of hourly sleeps.** A unit at its hour's interval, no cable, for a day. Expected:
      every wake in `wake` and in `journal` is `timer`; **no** `the chip's watchdog` in either, and
      the list of boots in `reboots` shows only `wake from deep sleep (timer)`. One watchdog boot in
      that day is the
      watchdog ending a sleep, which it must never do: bring back the journal.

- [ ] ★ *stall* **Everything dead.** §35's `stall all` - armed at the cable, `sleep 60`, the
      cable out. Expected: the unit is back **six minutes** after the wake began - the
      five-minute bound and a minute - and not at five; time it with a watch against the load
      coming down and going up again. §35 has the lines `wake`, `journal` and `reboots` must
      show afterwards, and what to read if RTC memory did not survive it.

- [ ] *stall* **The same in a wake whose bound was raised.** Not with a stall: it blocks at step
      5, before anything of a wake raises its bound. That the watchdog follows a raised bound is
      held on the host (`host_test/core/cycle/test_chip_watchdog.cpp`) and by no board.

- [ ] *stall* **With a cable in.** `stall all` with the cable left in, then `cycle now`.
      Expected: **nothing stalls** - a stall does nothing while a USB host is on the port, because
      under one neither the bound nor this watchdog applies and a stalled wake would be ended by
      nobody. All ten steps run, the unit sleeps, and `stall` after a reset still says `` `all`
      is armed ``; `stall off`.

- [ ] **A `reboot` is still a reboot.** Type `reboot`. Expected: `boot <n>: software reset, asked
      for on the console` as before. `the chip's watchdog reset, asked for on the console` here
      would mean the software reset is not happening and the restart's own second of watchdog is
      doing the work - harmless, and worth knowing.

- [ ] **A panic still leaves its core dump.** `coredump` after a provoked panic (a bench build)
      reads as it did: the panic handler takes the watchdog over for ten seconds and the dump is
      written inside them. A boot that reads `the chip's watchdog` after a panic is a dump that
      took longer than that.

## 35. The bench stalls a wake on purpose

From task p24-05 (`core/cycle/stall.h`; `docs/console.md`, *A fault on purpose: `stall`*). The
three layers of §§31, 32 and 34 each end a wake that is stuck, and none of them had ever been seen
to do it on a board, because a healthy unit cannot be made to get stuck for the asking. `stall`
makes it: one fault, armed by a person at the cable, for **the next wake that runs with no USB
host on the port**, taken off by the stall itself before it stalls. **Tested on the host only, on
the wake bench with a simulated clock, modem and watchdog. No board has run a stall, and none of
the times below has been measured.** This section is the last thing between phase 24 and a mast:
a unit goes up after the three stalls and the swallowed connection have each been walked on a
unit at the desk and read back. Task p25-03 added a fourth, `stall unanswered`, which stalls
nothing: it leaves one modem call unanswered, so that the boot which then puts the modem down by
a call can be seen and the sleep after it measured (§31's second item).

**Never on a unit in service.** A stalled wake is a wake that sends nothing and costs the pack
between one and six minutes awake; `stall all` leaves the unit to one layer on purpose.

How each stall is walked, the same every time:

1. Cable in, press reset, wait for the prompt. `stay off` if `stay` was typed.
2. Type the stall. The console says what the next wake will do and what ends it; `stall` alone
   says what is armed. **While the cable is in nothing stalls**: `lte up`, `agent wake` and
   `cycle now` all run as they always did and leave the stall armed.
3. `sleep 60`, and **the cable out** while the unit sleeps. Start a watch when the minute is up:
   that is the wake.
4. Watch the load come up, stay up, and come down again (the radio's own reading of the unit's
   load: about **41 mA** awake, about **8 mA** asleep, `docs/power.md`). A restart in the middle
   is not seen on the load; the wake after it is short and ends in the sleep.
5. Read it back: by cable (plug in, press reset, `journal`, `wake`, `reboots`) or by a report from
   meshmaster.dk, whose `journal`, `wakes` and `restarts` sections are the same lines. **The reset
   button empties `wake` and `reboots`** - this chip reads it as a power-on - so by cable only
   `journal` is left; a report is the better reading, and I read them.

A stall is kept in memory a reset and a sleep leave and a power cut takes. `stall off` takes it
off, and so does switching the unit off and on.

The lines in the four blocks below are **the firmware's own**: `host_test/core/cycle/test_stall.cpp`
runs each stall on the wake bench, reads this section, and fails on a line the firmware did not
print for that command. Left of the bar is what was typed; right of it, words that must be in the
answer. The numbers in front of them - the entry, the sequence, the wake - are the unit's own.

- [ ] ★ **`stall modem`: a modem call that does not return.** Steps 1 to 5 with `stall modem`.
      The wake runs its first five steps, starts the modem, and the first call into the library
      (`begin`) never comes back. Expected: **the unit restarts 105 seconds after that call** -
      three commands of thirty seconds and fifteen, `core/uplink/call_in_hand.h` - which is under
      two minutes after the wake began, and well before the five-minute bound; then a short wake
      that brings the uplink up, checks in and sleeps. Write the seconds down: ______.
      **No boot more than that one** (task p25-03): a call that does not return is not a call
      that was not answered - nothing pulsed the modem's line, and the wake after starts the
      library itself and takes the modem down by asking. The boot that only puts the modem down
      is the next item's.

      ```stall modem
      stall modem | stall modem: armed, for one wake: the next that runs with no USB host on the port
      stall modem | that wake: its first modem call does not return
      stall modem | ended by: the second task, at that call's ceiling
      stall       | stall: `modem` is armed, for the next wake that runs with no USB host on the port
      journal     | was ended in a modem call: `begin` did not return in 105 s
      journal     | ended by the second task, by a restart; counted as a failure of the uplink
      journal     | the wake before did not reach sleep (watchdog)
      journal     | it was in: step 6 (uplink), stalled on purpose by `stall modem`
      wake        | it never reached sleep (a reset, a crash or the bound)
      wake        | it was in: step 6 (uplink), stalled on purpose by `stall modem`
      wake        | ended from outside its own task: `begin` did not return in 105 s
      reboots     | software (a modem call did not return): `begin` did not return in 105 s
      ```

      And the heartbeat of the wake after carries `wakesMidway` one more. **If the unit is not
      back after two minutes** the second task did not end the call: wait for five (the bound)
      and for six (the chip's watchdog), and bring back which of them it was - `reboots` says. If
      the wake simply sleeps and nothing stalled, the band or the uplink's backoff kept that wake
      from the modem (`wake` shows no `M`): the stall is still armed (`stall`) and the next wake
      that starts the modem is the one.

- [ ] ★ **`stall unanswered`: a modem call that is not answered, and the one boot more.** From
      task p25-03, and the desk's only way to it. Steps 1 to 5 with `stall unanswered`. The wake
      runs its first five steps, starts the modem, and its first call (`begin`) is left
      unanswered: the library is not entered, **thirty seconds** pass - the library's own
      time-out for a command - and the door ends the call as one the library gave up on. The
      modem is reset by its line and nothing more is asked of it in that boot. Expected: the
      wake writes its record and its journal and tells the radio, and then **restarts instead of
      sleeping**; the boot after it lasts **a few seconds** - the library's start and the
      take-down, no server, no radio - and sleeps **what was left** of the wake's sleep. On the
      load: up for under a minute, and down. Nothing ends this wake from outside. Write down the
      seconds the load was up: ______.

      ```stall unanswered
      stall unanswered | stall unanswered: armed, for one wake: the next that runs with no USB host on the port
      stall unanswered | that wake: its first modem call is not answered, and the modem is reset by its line
      stall unanswered | ended by: nothing from outside: one restart of its own, then a boot that puts the modem down by a call and sleeps
      stall            | stall: `unanswered` is armed, for the next wake that runs with no USB host on the port
      journal          | the modem did not answer `begin` - on purpose, by `stall unanswered`
      journal          | the modem was reset by its line; not asked again that boot
      journal          | its modem had been reset by its line; one boot more to put it down by a call
      journal          | the library started and the take-down asked, in
      journal          | then asleep for the
      reboots          | to put the modem down by a call, before the sleep
      ```

      `journal` has **no** `it was in:` line and no `did not reach sleep`: the wake reached its
      end, and the boot between is no wake - `wake` counts on by one for the stalled wake and by
      one for the wake that reads it back, and `wakesMidway` is not one more. **The wake after
      comes on the beat**: an interval after the stalled wake began.

      **Then the hour**, which is what this item is for (§31's second item): leave the unit
      alone through one whole interval and read the radio's total of its load. **15 to 17 mA,
      and not 25.** I read the totals.

      If the second journal line reads `` `setOpState` was not answered: the line once more, and
      no second restart `` (or `begin`), the modem did not answer in the boot that was to put it
      down: the unit slept all the same, with its modem awake, and that is the thing to bring
      back - with `lte` from the wake after. If the unit **restarts more than once**, that is a
      fault in this firmware and the unit does not go on a mast: `reboots` has every one.

      **What this stall shows of a modem left awake, and what it does not** (task p26-03,
      `docs/cycle.md`, *A modem left awake is remembered*). A stall whose one boot more is
      answered - the block above - leaves nothing to remember: `journal` has **no** `the modem
      is awake through this sleep` line and `reboots` no `the modem was left awake by its reset
      line`, and a wake after it that the band or the backoff keeps from the modem starts
      nothing. That is the reading to expect, and it is worth one look. The other reading - the
      boot that puts the modem down not answered either, which is where the word is written -
      **no recipe at the desk makes**: a stall is one fault for one wake, taken off before it
      stalls, and that boot is no wake. It was tested on the host only. If the paragraph above
      ever happens by itself, these are the lines that follow it, and the hour to read is the
      one after the second of them - **15 to 17 mA again**
      (`host_test/core/cycle/test_a_modem_left_awake.cpp` holds the block to what the firmware
      prints, as `test_stall.cpp` holds the others):

      ```left awake
      journal | the modem is awake through this sleep: reset by its line and not put down by a call
      journal | was not answered and there is no restart to take; remembered: the next sleep starts its library and asks
      reboots | the modem was left awake by its reset line when this unit last slept
      journal | the modem that was left awake by its reset line is down: the take-down was answered
      ```

      The first three are in the reading of the sleep it was left awake through; the fourth is
      written by the first wake whose take-down the modem answers - a wake the band kept from
      the modem too, which then starts the library for that alone (`wake` shows no `M` for it,
      and the load is up for a few seconds more than such a wake's). After it `reboots` has no
      such line.

- [ ] ★ **`stall main`: a main task that blocks outside the modem.** Steps 1 to 5 with
      `stall main`. The wake blocks at the start of step 5, before the modem is touched.
      Expected: **the unit restarts five minutes after the wake began** (`kWakeBoundMs`), ended
      by the second task and not by the main task's own asking, which is the task that is
      blocked; then a short wake that sleeps. Write the seconds down: ______.

      ```stall main
      stall main | stall main: armed, for one wake: the next that runs with no USB host on the port
      stall main | that wake: its main task blocks at step 5, outside any modem call
      stall main | ended by: the second task, at the wake's bound
      journal    | the wake before did not reach sleep (watchdog)
      journal    | it was in: step 5 (band), stalled on purpose by `stall main`
      wake       | this wake: a watchdog: the last wake did not reach sleep
      wake       | it was in: step 5 (band), stalled on purpose by `stall main`
      reboots    | software (the wake did not reach sleep inside its bound)
      ```

      `journal` has **no** `was ended in a modem call` line: no call was out. **Back at six
      minutes and not five** means the second task did not end it and the chip's watchdog did;
      `reboots` then reads `the chip's watchdog` and that is a finding about §32, with the unit
      still safe.

- [ ] ★ **`stall all`: nothing of the firmware answers.** Steps 1 to 5 with `stall all`. The wake
      blocks as above and the second task is stood down with it. Expected: **the unit is reset
      six minutes after the wake began** - the bound and the watchdog's minute, `kChipMarginMs` -
      and not at five; then a short wake that sleeps. Write the seconds down: ______. This is
      §34's third item, and the only way there is to see the chip's watchdog reset a board.

      ```stall all
      stall all | stall all: armed, for one wake: the next that runs with no USB host on the port
      stall all | that wake: its main task blocks at step 5 and the second task is stood down
      stall all | ended by: the chip's watchdog, a minute after the wake's bound
      journal   | was ended by the chip's watchdog
      journal   | nothing of this firmware answered: no task ended it at its bound; in step 5
      journal   | the wake before did not reach sleep (watchdog)
      journal   | it was in: step 5 (band), stalled on purpose by `stall all`
      wake      | this wake: the chip's watchdog: nothing of this firmware answered
      wake      | it was in: step 5 (band), stalled on purpose by `stall all`
      reboots   | the chip's watchdog: nothing of this firmware answered
      ```

      **Also read:** `reboots` still shows the boots before this one and `wake` counts on from
      where it was - the watchdog's first stage resets the system and leaves RTC memory alone. If
      both read as after a power cut, and the journal's `it was in:` line is missing, the second
      stage did it: write that down. **If the unit is not back after seven minutes it will not
      come back by itself**: the chip's watchdog did not fire, press reset, and the unit does not
      go on a mast. `the chip's watchdog: not there` at the boot (§34's first item) would have
      said so beforehand.

- [ ] **It sleeps again after each.** After every one of the four: the radio's reading of the
      unit's load is back at the sleeping figure, about 8 mA, within a minute of the restart, and
      stays there until the next wake. A unit that sits at about 41 mA after a stall was not put
      to sleep by the wake after it - the journal's last line says how that wake ended.

- [ ] **One wake, and no more.** After every one of the four, `stall` in the boot after says
      `stall: none armed`, and the wake after the short one is an ordinary timer's wake with no
      `it was in:` line and `wakesMidway` not one more again.

- [ ] **A stall waits for its wake.** `stall main`, and leave the cable **in**: `cycle now` runs
      all ten steps and sleeps, and after a reset `stall` still says `` `main` is armed ``.
      `stall off` then, and `stall` says `none armed`.

- [ ] **A power cut takes it off.** `stall main`, switch the unit off and on with no cable, and
      the wake that follows is an ordinary one.

- [ ] ★ **A server that swallows a connection.** With the cable in:
      `set server.url https://192.0.2.1` - the documentation range 192.0.2.0/24 is routed
      nowhere, so a dial to it is answered by nobody - then `sleep 60` and the cable out, for one
      wake, and read it back. Expected, as §31's first item has it: every call of the wake dials
      for **about twenty seconds**, not thirty, and fails as `the modem refused the connection`
      (`agent calls`); **the next call is made**; the wake ends in its sleep inside its bound;
      and `journal` has **no** `the modem did not answer` line, because the modem answered. That
      is the modem's own bound on a dial working (`kSocketConnectTimeoutS`, 20), and with it the
      line is **not** pulsed.

      If instead a dial takes thirty seconds: `journal` has ``wake N: the modem did not answer
      `socketDial` `` with *the modem was reset by its line; not asked again that boot* under it,
      the wake's own line ends `nothing sent: a modem call was not answered`, and the wake still
      sleeps - since task p25-03 after one restart, by the boot that puts the modem down. Either
      reading is a unit that slept; bring back which one it was and the seconds.

      **Where the operator refuses the address at once** - the dial fails in a second or two
      with the same words, which proves nothing - use a host that drops the connection silently
      instead: a machine of your own with a firewall rule that drops TCP 443 (`set server.url
      https://<its address>`), which is what a swallowed connection is.

      The step's last line: `set server.url https://meshmaster.dk`, and `get server.url` to see
      it.

- [ ] **The same on a unit that still runs v0.1.17** - *the bench's own choice, and not needed
      for a mast.* It is the reproduction the reading of 27 December still lacks
      (`tasks/phase-24/README.md`, *Why that call never returned*): that firmware's dial and the
      library's time-out are both thirty seconds, and a late answer after the library gave up is
      what was read as hanging the take-down. `set server.url https://192.0.2.1` (or the host
      that drops), `sleep 60`, the cable out, and watch the load. Expected if the reading is
      right: the load comes up and **does not come down** - not after five minutes, not after an
      hour. It may take more than one wake: the late answer has to arrive in the two seconds
      before the take-down. **It ends with the reset button**; then `set server.url
      https://meshmaster.dk`. If the unit sleeps every time, write down how many wakes were
      tried: the reading is then still a reading.

## 36. A wake that loses nothing to one call, at the desk

From tasks p25-01, p25-02 and p25-03, and the walk for all three. The unit in service had shown
that a single read of the modem's cost every wake its last calls, its update's result and a
sleeping modem (`tasks/phase-25/README.md`). A read now asks for what the modem announced, which
did not stop it; a result that is owed goes straight after the heartbeat; and a modem reset by its line is put down
by a call, in one boot more. **All three were tested on the host only, against a modelled modem and
a scripted server. No board has run any of it.** The items in §13, §23, §31 and §35 have the
background; this is the order to walk them in, and the line to read at each step. By cable type
the command; without one, *Fetch now* on meshmaster.dk's Diagnostics tab gives the same lines, in
the section named in brackets.

**Why that read was not answered** (task p26-01). The modem had answered it: the modem library's
parser lost the `OK` behind the payload when a read of the UART ended between the CR and the LF
after it, which with this board's driver is decided by the length alone. A receive of 100, 220,
340, 460, 580, 700, 820 or 940 bytes lost its `OK` every time, and a whole `observations` answer is
820. **v0.1.20 mended it** ([`upstream.md`](upstream.md)); on v0.1.19, the release this section was
written for, the `observations` item below fails at nearly every wake, and is walked on
v0.1.20 or later, with §37.

- [ ] **What the chip's watchdog was armed with, off a unit with no cable** (task p25-04).
      `reboots` [`restarts`]. The line to read, after the list of boots:
      `the chip's watchdog: there; 4260 s (the longest bound and a minute) fits it at <n> Hz (slow
      clock measured <m> Hz, nominal 136000)` - the boot's own sentence, and §34's first item says
      what `<n>` and `<m>` should be. `not there` on a board, or a `WARNING`, is a finding.

- [ ] ★ **The `observations` post is answered** (p25-01; §13, *A read asks for what the modem
      announced*). One ordinary wake with adverts heard, then `agent calls` [`calls`]. The lines to
      read: `0 receives answered "nothing buffered yet"`, and under it each `a receive returned N
      bytes` with the `N` of a ring above it and asked no earlier than that ring. `journal`
      [`journal`] has **no** ``the modem did not answer `socketReceive` ``. If it has: the line under
      the failed receive, `it asked for N bytes, with M announced and not yet read; the library's
      response held ...`, is the thing to bring back, and §13 says how it is read.

- [ ] ★ **A download, before any unit on a mast** (p25-01). `lte up`, then `fetch <base-url>` of a
      release, and the seconds from the first line to `fetch: stored:`. Expected: what it took in
      November, two or three seconds a 64 KB range. **About 45 seconds a range** means the modem
      does not ring for every piece and each waits for the ask a second apart: nothing breaks, and
      no unit is to be offered this release until that is understood. The download that brings
      this release onto a unit is made by the firmware before it, so it says nothing about this.

- [ ] ★ **An apply's result goes third** (p25-02; §23, *An apply's result goes straight after the
      heartbeat*). *Offer and apply* of a Walter image from meshmaster.dk: the job reads
      *succeeded* within minutes of the switch. The lines to read, in the trial boot's `dump`
      [`log`]: `wake: a result is owed, so a first heartbeat goes alone and the result straight
      after it`, then `jobs: the Walter's own apply N: committed, posted after the restart`. And in
      `journal` [`journal`], newest first: `job N, the Walter's own update, ended: committed;
      <version> runs after it`, `... its result was posted: committed; ...`, and, further down,
      `... its result is owed to the server; version <version>`. (Until task p25-04 those three
      read `kind 0x0007, 48 byte(s) - nothing in this build reads it`.) `agent jobs` [`jobs`] has
      no line beginning `owed`. If the server answers the second heartbeat of that wake with
      anything but a 2xx, `agent calls` has it: bring it back.

- [ ] **A rollback says so as fast** (p25-02). A Walter image that fails its trial (§10), applied by
      a job. In the first wake of the old image: `job N, the Walter's own update, ended: rolledBack; <version>
      runs after it` in `journal`, `N s of a wait was laid aside: a result is owed` in `agent
      state` [`agent`] where a wait was owed, and *rolled back* on the job's page.

- [ ] **What the second heartbeat costs** (p25-02). `journal`: the trial wake's `awake N s` against
      an ordinary wake's. Expected: a handshake's worth more, once per apply. Write both down.

- [ ] ★ **The modem put down by a call, and the hour after it** (p25-03; §35, `stall unanswered`).
      Armed at the cable, `sleep 60`, the cable out, and the unit left alone through one whole
      interval. The lines to read in `journal`: `its modem had been reset by its line; one boot more
      to put it down by a call`, and under it `the library started and the take-down asked, in N s;
      then asleep for the N s left of M`; and in `reboots` `to put the modem down by a call, before
      the sleep`, **once**. The figure to bring back is the radio's total of its load over that
      hour: **15 to 17 mA, and not 25**. About 25 with those lines there means the take-down does
      not put a modem to sleep that was reset by its line.

- [ ] **A cable changes nothing in between** (p25-03). The same, with the cable put back while the
      unit sleeps: `reboots` still has that one restart and no second, and `stall` says `stall: none
      armed`.

- [ ] ★ **A clean hour on the unit in service** (p25-01 and p25-03 together). One ordinary wake and
      nothing else in it. The radio's totals over it: 15 to 17 mA. `reboots` for the hour: `wake
      from deep sleep (timer)` and no `to put the modem down by a call` - a unit that takes that
      extra boot at every wake has not been mended by p25-01, only made cheaper by p25-03.

**The list pile 24 left** (`tasks/phase-24/FOLLOWUPS.md`), gone through on 30 December 2026 with
what three hours of v0.1.18 on the unit in service showed, and with what p25-03 changed. *Kept* is
to be walked as it is written where it stands:

| Pile 24's item | Now | Why |
|---|---|---|
| the boot line, `the chip's watchdog: there` (§34), and the second task's stack (§32) | **corrected** | the watchdog's line is read off `reboots` or a report since task p25-04, no cable needed (this section's first item). The stack has been read once on a board: `second task stack: 3072 bytes, static, 2396 never used`, 30 December, against 2 292 in the emulator. The reading after ten minutes with a cable in (§32) is still owed |
| `stall modem` (§35) | **kept** | not walked. It has no boot more after it: that is `stall unanswered`'s |
| `stall main` (§35) | **kept** | not walked |
| `stall all` (§35) | **kept** | not walked; still the only way to see the chip's watchdog reset a board |
| it sleeps again after each (§35) | **corrected** | four stalls now, `stall unanswered` with them, and after that one the unit is asleep only after the one boot more |
| the load after the modem is reset by its line with nobody speaking to it (§31) | **struck: answered** | 25.3 mA over a clean hour on the unit in service, 30 December, against 15.4 and 16.8 mA the same morning on v0.1.16. The pulse leaves the modem awake. What is left to measure is the load after the take-down that now follows it, above |
| a server that swallows a connection (§35, `server.url` at 192.0.2.1) | **corrected** | still to be walked. A dial refused at about twenty seconds is as it was; a dial **unanswered** at thirty now ends in one restart and the boot that puts the modem down, before the sleep |
| the same on v0.1.17 (§35) | **kept** | his choice, and not needed for a mast |
| a unit switched off and on is heard within two minutes (§33) | **kept** | not walked |
| a day of hourly sleeps with no watchdog boot in the journal (§34) | **kept** | three hours on the unit in service is not a day |

## 37. A receive keeps its OK

From task p26-01. On v0.1.19 a receive whose bytes had all come was given up after thirty seconds
whenever its answer was 100, 220, 340, 460, 580, 700, 820 or 940 bytes long: the modem library's
parser lost the `OK` after it (`tasks/phase-26/README.md`; [`upstream.md`](upstream.md), *The modem
library, and the one patch on it*). The library is now built with two changes in that parser.
**They were tested on the host only, on the library's own source, with the modem's answers cut
into reads in every way a UART can. No board has run them, and the host knows the board's reads
only by a model: one byte, then what the driver had, 120 at a time.** By cable type the command;
without one, *Fetch now* on meshmaster.dk's Diagnostics tab gives the same lines, in the section
named in brackets.

- [ ] ★ **The unit at the desk holds its radio's apply** (the unit that was handed job 112143 five
      times on 31 December and held it never). After this release is on it: *Offer and apply* of
      the radio's image. The claim that hands the apply over is held - `agent jobs` [`jobs`] names
      the job, and the job's page on meshmaster.dk leaves *leased* for *running* in the same
      check-in. `agent calls` [`calls`] for that wake has **no** `a receive failed after 30010 ms:
      nothing answered, the library gave up on the command`.

- [ ] ★ **The unit in service runs its own hour** (v0.1.19 lost the first hand-over after the
      slot four times of four). Over three hours: each hour's `status` and `telemetry` of the
      unit's own repeater are *done* by this unit at its first check-in after 25 past, and not by
      the neighbouring exit node at their second attempt. `journal` [`journal`] has no ``the modem
      did not answer `socketReceive` `` and `reboots` [`restarts`] no `to put the modem down by a
      call, before the sleep` in those hours.

- [ ] **`calls` in a report shows no receive unanswered** (both units, a day). Every `a receive
      returned N bytes` has its `N`; where `N` is 100, 220, 340, 460, 580, 700, 820 or 940 - or
      one less - the line after it is the next call and not a failure. Those are the lengths that
      could not be read at all before; write down which of them were seen.

- [ ] **That 120 is the board's number.** It was read off two lengths that failed (220 and 820),
      not off the UART driver, and nothing on this release fails any more to read it from. What
      can still be read is v0.1.19's own record: on meshmaster.dk, every report of a unit on
      v0.1.19 whose `calls` has `it asked for N bytes, with N announced and not yet read; the
      library's response held a receive's answer counting N bytes`. **Every such `N` should be
      one of 99 + 120 k or 100 + 120 k** for an `N` of three digits (219, 220, 339, 340 ...), and
      of 98 + 120 k or 99 + 120 k for four (1058, 1059 ...). The host model loses both of each
      pair - the README of pile 26 lists the second of each only. An `N` outside that list means
      the lumps are not 120, or not always: bring it back with the rings above it.

- [ ] **A line glued to a send's prompt** is the one thing the library's parser still does not
      hold, patched or not (`host_test/modem-library/`, the two cases named *NOT HELD*): an event
      the modem raises in the instant between `> ` and the bytes it waits for, with a read ending
      inside the event's first two bytes, is lost. Nothing to walk; if `agent calls` ever shows a
      send answered and a close or a ring that the next call did not know of, this is where to
      look first.

## 38. One connection for a wake

From task p26-02. A wake used to open a TLS connection for every call it made - five in an
ordinary wake - and now opens one at its first call and closes it before the sleep
([`cycle.md`](cycle.md), *One connection for a wake's calls*). **It was tested on the host only**:
against a scripted server that keeps a connection open, over a modem that is modelled. **No board
has run it**, and three things about it are the modem's and the server's to say and nobody's to
assume: whether meshmaster.dk's front end keeps a connection open when the request does not ask
for the close, what the GM02SP says when the other end closes a connection nothing is being asked
on, and what `AT+SQNSH` costs on a connection the other end has not closed. By cable type the
command; without one, *Fetch now* on meshmaster.dk's Diagnostics tab gives the same lines, in the
section named in brackets.

- [ ] ★ **The handshakes of an ordinary wake, before and after.** On the release before this one:
      three ordinary wakes of the unit at the desk, and for each the seconds awake (`journal`
      [`journal`], `awake N s`) and the calls it made (the unit's page on meshmaster.dk). That
      firmware made a connection a call, so its handshakes are its calls. Then this release, three
      ordinary wakes: `agent calls` [`calls`] after each, the line `this boot: N call(s) to a
      server over N connection(s) opened; ...`. **Expected: `over 1 connection(s) opened`, every
      wake, with `0 made again`**, and fewer seconds awake by about a handshake for every call
      after the first. Write down both threes - calls, connections, seconds awake - side by side.

- [ ] **Whether the server keeps the connection.** If the line says as many connections as calls
      and `0 went over a kept connection`, the server is closing after every answer: `agent calls`
      prints the latest answered call's record, and its last line but one says `and it said
      Connection: close`. Nothing is wrong with the unit then and nothing is gained either; bring
      the line back, because the server's front end is where that is changed, not this firmware.

- [ ] **What the modem says about a connection closed while idle.** A job that takes a while
      between its claim and its result is the case: a `status` of a neighbour a few hops away, or
      a power cycle of the radio with `offSeconds` 60. After such a wake, `agent calls`: **`1
      found theirs closed and opened a new one`** means the server closed the idle connection and
      the modem said so (`+SQNSH`), which is the cheap case. **`1 made again`** means the
      connection had gone and the modem had not said so; the record of a call made again that
      then failed has `made again: on the kept connection no byte of an answer came in N ms
      (...)`, and `N` and the words in the brackets are what to bring back - an `N` near 15000
      with `the deadline passed` is a modem that took the bytes and said nothing, and is 15 s of
      a wake that a shorter wait for a kept connection's first byte would give back. Neither
      count, and one connection: the server's patience is longer than the job; write down how
      long the job took.

- [ ] **The close before the sleep.** `lte` [`modem`] after a wake by cable (`agent wake`, then
      `lte`): the socket block's `waited for` and `timed out` are 0 for the first connection of
      the *next* `agent wake` - a connection closed from this end owes no close, so nothing waits
      250 ms for one. A count there means the modem reports a close for our own `AT+SQNSH` after
      all, or the server's close crossed ours; bring the block back.

- [ ] ★ **A download, before any unit on a mast.** `lte up`, then `fetch <base-url>` of a release
      (§13). The ranges go over one connection to each host - the redirect to the asset host
      opens the second. `agent calls` afterwards: connections opened against calls made, and the
      `fetch` line's milliseconds against the same fetch on the release before. **Expected: two
      or three connections for the whole fetch, and no `made again`.** A range that fails in the
      middle is retried by the download as it always was (`attempt 2`), on a new connection.

- [ ] **An apply and a session, once each.** The radio's *Offer and apply*, and a NoiseScope
      session of two steps. Both close the connection before every step and open one again for
      the calls between, so `agent calls` after each shows a handful of connections and not one -
      and fewer than calls. The lines of a session's steps still all arrive (§19's count), which
      is what the close before a step is for.

- [ ] **Bytes that belong to no call** should never be seen: `agent calls` on any unit, any day,
      with a record that has `bytes that belong to no call`. It means the modem announced bytes
      on a connection after the answer on it had ended. Bring back the whole record and the one
      before it.

## What to bring back

Every named constant this firmware carries that **no measurement has settled** - the ones the
reports listed as *to be set on the bench*, and the ones the source marks `PLACEHOLDER`. 128 of
them, in 22 files. Each has a sentence beside it where it is declared; **change the number and the
sentence together**, and nowhere else - the host tests, the console's help and the documents all
follow the constant.

`tools/check_rails.py` holds this table to the source on every verified commit: a constant marked
for the bench with no row here, or a row naming a constant the source no longer marks, fails the
build. So the list cannot go stale, and a number that has been settled leaves the table by losing
its mark in the source - which is the same edit as writing the measurement down.

Write the measurement in the third column, with the date, and then make the edit.

**`board/radio_pins.h`** (1) - **§6** measures the rail's fall under load and its settle time, on
a scope.

| Constant | Now | Measured |
|---|---:|---|
| `kKillTiming` | `1000, 30000, 200` | |

**`provision/provision.h`** (1) - **§4a** measures how long the Adafruit bootloader takes to come
up after the pin reset before the debug port answers again.

| Constant | Now | Measured |
|---|---:|---|
| `kBootloaderSettleMs` | `1500` | |

**`update/radio_update.h`** (14) - **§9** measures a real repeater from reset to HELLO, and how
long a bad build takes to show itself - and, since task p18-04, how long a scanner's own watchdog
really leaves a repeater the debug port started over it (§2's reset-line item says which kind of
module the board is). Since task p18-05 two more belong to §2's own *a flash made to fail before
its halt* item: how long the chip really needs between the two tries, and how long a flash that
wrote nothing costs before it gives up - which on the wire is the scan, one read of every page the
image covers. Task p19-01's own two bounds on a WAIT
(`core/swd/dp.h`) are **not** here and want no row: they come from the Product Specification's
tERASEALL with a margin and from the arithmetic of these windows, not from a measurement. What the
bench brings back for them is the *line* of §2's *a WAIT waited out* item - how long a real
radio's flash operation really holds the bus - and either number moves only with that line and the
specification's sentence beside it.

| Constant | Now | Measured |
|---|---:|---|
| `kBootWindowMs` | `20000` | |
| `kBootHelloIntervalMs` | `2000` | |
| `kProvingPeriodMs` | `180000` | |
| `kProvingPingIntervalMs` | `3000` | |
| `kScannerWindowMs` | `20000` | |
| `kStartAgainWindowMs` | `kBootWindowMs` | |
| `kScannerWatchdogMs` | `60000` | |
| `kScannerWatchdogWaitMs` | `kScannerWatchdogMs + kScannerWatchdogMs / 4` | |
| `kFlashAgainPauseMs` | `5000` | |
| `kFlashWroteNothingMs` | `180000` | |
| `kBatteryMinMv` | `3700` | |
| `kBatteryFallingMvPerHour` | `-100` | |
| `kStepIdleMs` | `100` | |
| `kEntriesPerRunMax` | `48` | |

**`update/self_update.h`** (4) - **§10** measures the trial, from the boot line to confirmed, with
a real attach in it.

| Constant | Now | Measured |
|---|---:|---|
| `kTrialWindowMs` | `300000` | |
| `kTrialHelloIntervalMs` | `2000` | |
| `kTrialUplinkRetryMs` | `30000` | |
| `kSwitchExpectBackS` | `60` | |

**`supervisor/supervisor.h`** (20) - **§11** measures how long a real RAK takes to answer after
each rung, and what a day can afford.

| Constant | Now | Measured |
|---|---:|---|
| `kHeartbeatIntervalMs` | `60000` | |
| `kAskAgainPauseMs` | `30000` | |
| `kAfterResetMs` | `30000` | |
| `kAfterPowerCycleMs` | `60000` | |
| `kAfterGoldenImageMs` | `120000` | |
| `kKillOffMs` | `5000` | |
| `kResetsPerDay` | `6` | |
| `kPowerCyclesPerDay` | `3` | |
| `kFlashesPerDay` | `1` | |
| `kCapWindowMs` | `86400000` | |
| `kCapWindowS` | `kCapWindowMs / 1000` | |
| `kQuietPeriodMs` | `3u * 24 * 60 * 60 * 1000` | |
| `kBootLoopWindowMs` | `600000` | |
| `kBootLoopBoots` | `3` | |
| `kBootLoopUptimeS` | `120` | |
| `kWalterPowerUpGraceMs` | `20000` | |
| `kPowerCycleMinMv` | `3500` | |
| `kFlashMinMv` | `update::kBatteryMinMv` | |
| `kStepIdleMs` | `update::kStepIdleMs` | |
| `kEntriesPerClimbMax` | `32` | |

**`update/last_good_battery.h`** (1) - **§11** measures the pack's curve: how old a reading may be
and still authorise a reflash.

| Constant | Now | Measured |
|---|---:|---|
| `kBatteryStaleAfterMs` | `6u * 60 * 60 * 1000` | |

**`uplink/failure.h`** (1) - **§12** measures how long a unit with no coverage should wait before
searching again.

| Constant | Now | Measured |
|---|---:|---|
| `kBackoffCapWakes` | `16` | |

**`uplink/policy.h`** (23) - **§12** measures three cold attaches, and the current drawn while
searching.

| Constant | Now | Measured |
|---|---:|---|
| `kPresentDeadlineMs` | `10000` | |
| `kModemResetDeadlineMs` | `32000` | |
| `kOpStateDeadlineMs` | `15000` | |
| `kSimDeadlineMs` | `10000` | |
| `kRatDeadlineMs` | `10000` | |
| `kPdpDeadlineMs` | `10000` | |
| `kPowerSavingDeadlineMs` | `10000` | |
| `kAttachDeadlineMs` | `15000` | |
| `kRegistrationDeadlineMs` | `120000` | |
| `kRegistrationPollMs` | `1000` | |
| `kDataDeadlineMs` | `15000` | |
| `kDataTries` | `5` | |
| `kDataRetryMs` | `2000` | |
| `kTimeDeadlineMs` | `10000` | |
| `kTimeTries` | `3` | |
| `kTimeRetryMs` | `2000` | |
| `kSignalDeadlineMs` | `10000` | |
| `kIdentityDeadlineMs` | `15000` | |
| `kTakeDownDeadlineMs` | `10000` | |
| `kWakeBudgetMs` | `240000` | |
| `kModemCallCeilingMs` | `30000` | |
| `kPsmTauSeconds` | `3600` | |
| `kPsmActiveSeconds` | `60` | |

**`net/announced_reads.h`** (1) - **§13** measures how long an answer takes to begin arriving
(the time of the first ring in a call's record) and whether a ring is ever missing, which is what
a silent connection is asked blind for and how often (task p25-01).

| Constant | Now | Measured |
|---|---:|---|
| `kUnannouncedAskMs` | `1000` | |

**`net/download.h`** (9) - **§13** measures the bytes and the seconds of a real release fetched
over LTE-M.

| Constant | Now | Measured |
|---|---:|---|
| `kRangeBytes` | `64 * 1024` | |
| `kRangeTotalMs` | `120000` | |
| `kRangePieceMs` | `15000` | |
| `kRangeTries` | `3` | |
| `kRetryPauseMs` | `2000` | |
| `kMinRangeSeconds` | `10` | |
| `kDefaultBudgetBytes` | `2u * 1024u * 1024u` | |
| `kDefaultBudgetS` | `600` | |
| `kMaxValidatorLength` | `128` | |

**`net/http_over_tls.h`** (2) - **§13** measures a connect, a handshake and a small page over
LTE-M.

| Constant | Now | Measured |
|---|---:|---|
| `kDefaultTotalMs` | `60000` | |
| `kDefaultPieceMs` | `15000` | |

**`net/socket_rotation.h`** (1) - **§13** measures how long a close an id still owes takes to
arrive, which is what a connection waits for before it goes ahead without it (task p8-03).

| Constant | Now | Measured |
|---|---:|---|
| `kOwedCloseWaitMs` | `250` | |

**`net/trust.h`** (1) - **§13** measures how long the modem takes to take two roots into its
slots.

| Constant | Now | Measured |
|---|---:|---|
| `kTrustWriteDeadlineMs` | `20000` | |

**`update/fetch.h`** (1) - **§13** measures the manifest and its signature over LTE-M.

| Constant | Now | Measured |
|---|---:|---|
| `kManifestRequestMs` | `60000` | |

**`update/uplink_check.h`** (1) - **§14** measures a TLS handshake with the configured server.

| Constant | Now | Measured |
|---|---:|---|
| `kUplinkCondition` | `UplinkCondition::kTlsHandshake` | |

**`cycle/wake_reason.h`** (1) - **§15** measures a chattering line, and how often a real one is
spurious.

| Constant | Now | Measured |
|---|---:|---|
| `kSpuriousPerWindow` | `3` | |

**`power/interval_policy.h`** (15) - **§15** measures the pack's voltage against its state of
charge, and the energy of one wake. Since task p21-01 one of them is not about the pack at all:
`kBeingBuiltMinutes` is how often a unit that has its token and no golden image wakes while it is
being built, and what §18's own items measure is whether five minutes is short enough that nothing
is pressed on the unit between the steps and long enough that the pack lasts the build.

| Constant | Now | Measured |
|---|---:|---|
| `kUpperMv` | `4000` | |
| `kLowerMv` | `3600` | |
| `kFloorMv` | `3400` | |
| `kHysteresisMv` | `60` | |
| `kChargingMa` | `50` | |
| `kPlentyMinutes` | `15` | |
| `kNormalMinutes` | `60` | |
| `kSavingMinutes` | `360` | |
| `kCriticalMinutes` | `1440` | |
| `kUnknownMinutes` | `kNormalMinutes` | |
| `kSavingModemEveryNth` | `4` | |
| `kMaxFaultDoublings` | `4` | |
| `kSamplesKept` | `5` | |
| `kMedianOf` | `3` | |
| `kBeingBuiltMinutes` | `5` | |

**`cycle/telemetry_ring.h`** (1) - **§16** measures how many wakes of readings a quiet day has to
hold.

| Constant | Now | Measured |
|---|---:|---|
| `kReadingsKept` | `10` | |

**`cycle/wake_cycle.h`** (17) - **§16** measures what a wake with an attach costs the pack, and
how long each step really takes.

| Constant | Now | Measured |
|---|---:|---|
| `kWakeBudgetMs` | `150000` | |
| `kLeastMs` | `1000` | |
| `kWhyBoundMs` | `kAttentionWindowMs + 1000` | |
| `kRadioBoundMs` | `40000` | |
| `kLadderBoundMs` | `360000` | |
| `kUpdateBoundMs` | `1200000` | |
| `kTrialBoundMs` | `update::kTrialWindowMs + 60000` | |
| `kSessionBoundMs` | `update::kSessionBoundMs` | |
| `kStateBoundMs` | `15000` | |
| `kUplinkBoundMs` | `kWakeBudgetMs` | |
| `kUplinkLeastMs` | `20000` | |
| `kClockBoundMs` | `10000` | |
| `kBackendBoundMs` | `update::kSessionBoundMs + 60000` | |
| `kBackendLeastMs` | `30000` | |
| `kSleepBoundMs` | `15000` | |
| `kClockSkewS` | `60` | |
| `kDownloadMinutes` | `5` | |
| `kSlicesMax` | `5000` | |

**`cycle/wake_guard.h`** (1) - **§16** measures the longest honest wake: an attach and a download.

| Constant | Now | Measured |
|---|---:|---|
| `kWakeBoundMs` | `5u * 60 * 1000` | |

**`components/agent/include/walter_agent/modem_uplink.h`** (1) - **§17** measures what one call to
meshmaster.dk takes over LTE-M from a cold socket (the first `agent probe`): the least of a wake's
uplink deadline a call is begun with.

| Constant | Now | Measured |
|---|---:|---|
| `kLeastCallMs` | `5000` | |

**`components/agent/include/walter_agent/agent_backend.h`** (1) - **§18** measures what an LTE-M
plan may spend on a firmware download in one wake: the most an offer fetches before it stops at a
resumable range boundary and the next wake continues. A megabyte lets a radio image in one wake;
a tight plan is given less.

| Constant | Now | Measured |
|---|---:|---|
| `kWakeDownloadBytes` | `1048576` | |

**`components/agent/include/walter_agent/identity.h`** (10) - **§17** measures what one wake with
an attach and a job actually costs the pack, which is what the per-band transaction cap promises
the server (`maxTransactionsThisWake`). Each of the first five is written in the copied library's
own arithmetic (the dearest-job figure above them is the library's own and is not a bench number),
so what to bring back is *how many transactions a wake in each band can pay for* and not the
arithmetic. **The second five are how many claims a wake in that band may make** (task p18-02):
plain numbers, because nothing prices a claim, and the measurement is the same one - what a wake
that claims again costs the pack against the work it gets done (§29).

| Constant | Now | Measured |
|---|---:|---|
| `kPlenty` | two claimed jobs at the dearest job's price | |
| `kNormal` | `kPlenty / 2` | |
| `kSaving` | `mm::kDefaultConfigKeyCount + mm::kConfigReadExtraCount + 1 + mm::kTransactionsForLogin + mm::kTransactionsForAclRestore` | |
| `kCritical` | `0` | |
| `kUnknown` | `kNormal` | |
| `kClaimsPlenty` | `8` | |
| `kClaimsNormal` | `4` | |
| `kClaimsSaving` | `1` | |
| `kClaimsCritical` | `0` | |
| `kClaimsUnknown` | `kClaimsNormal` | |
