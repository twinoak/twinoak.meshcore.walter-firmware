# One patch on `walter-modem` 1.5.0

**This directory is not under this repository's licence.** `parser-keeps-the-ok.patch` holds lines
of `dptechnics/walter-modem` (QuickSpot's driver for the Walter's modem), and those lines are
DPTechnics bv's, under the **DPTechnics 5 clause licence** in [`LICENSE`](LICENSE) beside it - the
library's own notice, byte for byte. That licence allows the source to be passed on changed with
its notice kept, for use with a Walter board, which is the only thing this firmware runs on.
Everything else in this repository is MIT ([`../../../../LICENSE`](../../../../LICENSE)).

## What is here

| | |
|---|---|
| `parser-keeps-the-ok.patch` | two changes in `WalterModem::_parseRxData`, as a unified diff of `src/WalterModem.cpp`. Its own first lines say what each is |
| `PIN` | the library and version the patch is for, the component manager's hash of the registry's files (the one `dependencies.lock` holds), and the SHA-256 of the one file before and after |
| `LICENSE` | the library's notice, kept with the lines that are the library's |

Nothing else of the library is in this repository. The component manager fetches it from the
registry at the pin, into `managed_components/`, and nothing edits it there.

## Why

A receive whose bytes had all come was given up after thirty seconds, because the library's parser
handed its command task `\n\r\nOK` where it should have handed it `OK`. That happens when a read of
the UART ends between the CR and the LF that follow a payload, and on a board that was every read
of 100, 220, 340, 460, 580, 700, 820 or 940 bytes (`tasks/phase-26/README.md`; the record is in
`tasks/phase-25/FOLLOWUPS.md`, *Found on the board, 31 December*). Upstream mended it in 1.6.0,
whose receive path is rewritten; this firmware pins 1.5.0, and the patch is the smallest change
that mends 1.5.0.

## How it gets into a build

[`tools/modem_patch.py`](../../../../tools/modem_patch.py) is all of it, and its docstring is the
reference:

- **`apply`** writes the patched `WalterModem.cpp` into the build directory - exactly, no offset
  and no fuzz, refused unless the library's file and the result both have the hashes `PIN` names.
  The firmware build exchanges that one source in the library's own target
  (`tools/cmake/patched_walter_modem.cmake`); the host tests lift the parser they run out of the
  same file (`host_test/modem-library/`).
- **`check`** says that what is built is upstream's 1.5.0 and this patch and nothing else: every
  file of the library against the component hash in `dependencies.lock`, the one file before and
  after. `tools/verify.ps1` runs it before anything is compiled.
- **`built`** reads the firmware build's own `compile_commands.json`: the patched file compiled
  once, in the library's target; every other source from `managed_components/`; upstream's
  `WalterModem.cpp` nowhere. `tools/verify.ps1` runs it after the build.

Rail R28 of `tools/check_rails.py` holds all three to being run.

## Changing it, and dropping it

A change to the patch is a change to `PIN`'s last line, and the host suite
(`ctest -R modem_library`) is what says whether it is right: `modem_library` passes on the patched
file and `modem_library_as_upstream_has_it` is held to **failing** on the registry's.

The day the pin moves to 1.6.0 or later, the patch goes: this directory, the include at the end of
the top-level `CMakeLists.txt`, `tools/cmake/patched_walter_modem.cmake`, the two calls of
`modem_patch.py` in `tools/verify.sh`, rail R28, and the `as_upstream_has_it` binary - which will
have begun to pass, and so to fail the build, on its own. **The test stays**
([`docs/upstream.md`](../../../../docs/upstream.md), *The modem library, and the one patch on
it*).
