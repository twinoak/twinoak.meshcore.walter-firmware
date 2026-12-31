#!/usr/bin/env python3
"""The rails, in one place (task p3-06).

Every promise this firmware makes - never chip-erase, never drive reset high, never trust an
unsigned image, never skip TLS verification, never print a secret - is a test or a grep that
fails the build. This script is the grep half and the index of both halves: one entry per rail
of `tasks/phase-3/06-the-rails-and-the-bench.md`, each naming the decision it guards, each
either checked here or pointing at the test that holds it (and then checking that the test is
still there, so that a rail cannot be lost by deleting a file).

It is run by `tools/verify.sh` as the first thing in the host-tests step - before anything is
compiled, because a rail that is broken is cheapest to find then - and so by CI, which runs
`tools/verify.ps1`. By hand:

    python tools/check_rails.py            every rail, one line each
    python tools/check_rails.py --list     the table, nothing run
    python tools/check_rails.py --verbose  every rail with what it looked at

Exit 0 when every rail holds, 1 when one does not, 2 when the script was used wrongly.

The four greps that used to sit in `tools/verify.sh` itself - pin ownership, the dual adapter's
selector, core/ and the modem library, the TLS rail - are here now, unchanged in what they
refuse; `verify.sh` calls this instead. Two rails cannot be checked from the source
alone, because they are about a built image: R6 (the test key's bytes, the +TESTKEY stamp and the
signing symbols), R22 (the heap at the moment the main task is created) and R23 (the release's
factory image booted in the pinned image's QEMU before it is signed). The build and release steps
of `verify.sh` do those, and their entries here hold *them* to doing it. R28 is the same kind: the
modem library's files are not in the repository, so `verify.sh` checks them where they land and
checks the build that used them.
"""

import argparse
import os
import re
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

SOURCE_EXT = (".cpp", ".h", ".hpp", ".c", ".inc")

# A line that is only a comment: a rail may be named in a sentence. The same test the greps in
# verify.sh used ("a line whose first non-blank characters are // or * or /*").
COMMENT = re.compile(r"^\s*(//|\*|/\*)")


# ---- the plumbing ------------------------------------------------------------------------------


# The copied trees: another repository's files, at a commit, never edited here (task p4-01,
# docs/upstream.md). They are not this firmware's code, so the rails below are not about them -
# `sources()` leaves them out so that every rail keeps the scope it was written with - and the one
# entry that *is* about them is A, which names them itself.
COPIED = ("components/agent-core/", "host_test/agent-core/")


def sources(*dirs):
    """Every source file of ours under those directories, repository-relative, sorted. The copied
    agent core is not ours and is not here; entry A is what scans it."""
    found = []
    for d in dirs:
        base = os.path.join(ROOT, d)
        for parent, _subdirs, names in os.walk(base):
            for name in sorted(names):
                if name.endswith(SOURCE_EXT):
                    path = os.path.join(parent, name)
                    rel = os.path.relpath(path, ROOT).replace(os.sep, "/")
                    if any(rel.startswith(prefix) for prefix in COPIED):
                        continue
                    found.append(rel)
    return sorted(found)


def copied_sources(*dirs):
    """Every source file under a copied tree, repository-relative, sorted."""
    found = []
    for d in dirs:
        base = os.path.join(ROOT, d)
        for parent, _subdirs, names in os.walk(base):
            for name in sorted(names):
                if name.endswith(SOURCE_EXT):
                    path = os.path.join(parent, name)
                    found.append(os.path.relpath(path, ROOT).replace(os.sep, "/"))
    return sorted(found)


def read(path):
    with open(os.path.join(ROOT, path), "r", encoding="utf-8", errors="replace") as f:
        return f.read()


def without_comments(text):
    """The same text with every // comment and every /* */ block blanked out, so that a signature
    read out of a header is the declaration and not a sentence about it."""
    text = re.sub(r"/\*.*?\*/", "", text, flags=re.S)
    return "\n".join(re.sub(r"//.*$", "", line) for line in text.splitlines())


def grep(pattern, files, code_only=True):
    """Every (file, line number, text) matching, comment lines dropped unless asked for."""
    rx = re.compile(pattern)
    hits = []
    for path in files:
        for number, line in enumerate(read(path).splitlines(), 1):
            if code_only and COMMENT.match(line):
                continue
            if rx.search(line):
                hits.append((path, number, line.strip()))
    return hits


def shown(hits, limit=8):
    out = ["%s:%d: %s" % h for h in hits[:limit]]
    if len(hits) > limit:
        out.append("... and %d more" % (len(hits) - limit))
    return out


def must_exist(*paths):
    """The files a rail held by a test lives in. A rail cannot be lost by deleting one."""
    missing = [p for p in paths if not os.path.exists(os.path.join(ROOT, p))]
    return missing


def must_contain(path, *needles):
    """The markers that say the test still does what the rail says it does."""
    if not os.path.exists(os.path.join(ROOT, path)):
        return ["%s is missing" % path]
    text = read(path)
    return ["%s no longer contains %r" % (path, n) for n in needles if n not in text]


class Result:
    def __init__(self):
        self.ok = True
        self.notes = []
        self.details = []

    def says(self, note):
        self.notes.append(note)
        return self

    def looked_at(self, detail):
        self.details.append(detail)
        return self

    def broken(self, note, lines=()):
        self.ok = False
        self.notes.append(note)
        self.notes.extend("    " + line for line in lines)
        return self

    def problems(self, problems, note):
        if problems:
            self.broken(note, problems)
        return self


# ---- R1: nRESET is never output-high -----------------------------------------------------------


def rail_reset_never_high(r):
    """docs/ARCHITECTURE.md §2 rule 2, INTERCONNECT.md (frozen): open-drain, output-low to assert,
    input to release. The nRF52 has its own pull-up and a reset driven high fights it."""
    board = "components/core/board/radio_pins.cpp"
    text = read(board)

    # The pin has one handle: RadioPins::ResetLine, constructed with kNReset.gpio. Nothing else
    # may pass that pin to the driver.
    hits = grep(r"pins_?\.(setMode|write)\s*\(\s*kNReset", sources("components", "main"))
    if hits:
        r.broken("the nRESET pin is handed to the pin driver outside ResetLine:", shown(hits))
    else:
        r.looked_at("no setMode/write of kNReset outside ResetLine")

    # And that handle can only assert low and release: no push-pull mode, no pull-up, no high
    # level. The two method bodies, read out of the file.
    bodies = re.findall(r"RadioPins::ResetLine::\w+\(\)\s*\{(.*?)\n\}", text, re.S)
    if len(bodies) != 2:
        r.broken("ResetLine's two methods (assertLow, release) were not found in %s" % board)
    else:
        body = "\n".join(bodies)
        for forbidden in ("PinMode::kOutput", "PinMode::kInputPullUp", "write(gpio_, true)"):
            if forbidden in body:
                r.broken("ResetLine names %s: the pin would be driven high" % forbidden)
        r.looked_at("ResetLine: open-drain and input only, the level written is false")

    # The ESP-IDF side: the push-pull GPIO modes are reachable only through the one switch that
    # implements interfaces::Pins, so there is no second way to configure a pad as an output.
    hits = grep(r"GPIO_MODE_(INPUT_)?OUTPUT", sources("components/platform", "main"))
    outside = [h for h in hits if h[0] != "components/platform/pins.cpp"]
    if outside:
        r.broken("a GPIO output mode is configured outside components/platform/pins.cpp:",
                 shown(outside))
    else:
        r.looked_at("the GPIO output modes appear only in platform/pins.cpp: setMode's switch, and "
                    "the pulse of the modem's own reset pad (task p24-01), which is no pin of the "
                    "radio's")

    # The other half: the fake pins check the wire on every transition, in every test of the
    # suite, and host_test/rails/ holds the suite's own tally to zero.
    r.problems(must_contain("host_test/fakes/fake_pins.cpp", "reset-driven-high"),
               "the fake pins no longer check the rule:")
    r.problems(must_contain("host_test/rails/test_rail_pins.cpp", "reset-driven-high"),
               "the suite-wide assertion is gone:")
    r.says("held by the fake pins on every transition (reset-driven-high) and by "
           "host_test/rails/test_rail_pins.cpp over the whole suite")
    return r


# ---- R2: inputs before KILL, and the reset spacing ---------------------------------------------


def rail_kill_and_spacing(r):
    """docs/ARCHITECTURE.md §2 rules 2, 3 and 4: every other radio-facing pin is a plain input
    before the kill line goes high, and two resets are at least a second apart (two inside half a
    second put the Adafruit bootloader into UF2 mode, where it stays)."""
    # Who may touch a pin at all (task p0-03): the GPIO driver is called from platform/ and
    # nowhere else, and the seven radio-facing pins are named by RadioPins and nowhere else.
    hits = grep(r"\b(gpio_[a-z_]+\(|GPIO_NUM_[0-9]+|GPIO_MODE_)", sources("components", "main"))
    outside = [h for h in hits if not h[0].startswith("components/platform/")]
    if outside:
        r.broken("a GPIO call outside components/platform/:", shown(outside))
    else:
        r.looked_at("no GPIO call outside components/platform/")

    allowed_pins = re.compile(r"^components/core/(board/|include/core/board/)")
    hits = grep(r"\bk(NReset|SwdClk|SwdIo|PwrKill|Spare|WalterTx|WalterRx|RadioPins)\b",
                sources("components", "main"))
    outside = [h for h in hits if not allowed_pins.match(h[0])]
    if outside:
        r.broken("one of the seven radio pins is named outside core/board/:", shown(outside))
    else:
        r.looked_at("the seven radio pins are named only in components/core/board/")

    # The dual adapter's selector - the one sanctioned "SWDCLK toggles while nRESET is asserted"
    # (ARCHITECTURE §2 rule 6) - is compiled and constructed nowhere on a one-radio unit.
    selector_files = re.compile(
        r"^components/core/(board/(dual_target|radio_pins)\.cpp"
        r"|include/core/board/(dual_target|radio_pins)\.h)$")
    hits = grep(r"\b(DualTarget|selectorProgram)\b", sources("components", "main"))
    outside = [h for h in hits if not selector_files.match(h[0])]
    if outside:
        r.broken("the dual adapter's selector is named outside the two files that define it:",
                 shown(outside))
    else:
        r.looked_at("the selector is named only where it is defined (SingleTarget is what main "
                    "constructs)")

    # The spacing itself is a constant, and it is a second or more.
    spacing = re.search(r"kResetSpacingMs\s*=\s*(\d+)",
                        read("components/core/include/core/board/radio_pins.h"))
    if spacing is None:
        r.broken("kResetSpacingMs was not found in core/board/radio_pins.h")
    elif int(spacing.group(1)) < 1000:
        r.broken("kResetSpacingMs is %s ms; §2 rule 2 says at least 1000" % spacing.group(1))
    else:
        r.looked_at("kResetSpacingMs = %s ms" % spacing.group(1))

    for rule in ("driven-while-killed", "kill-driven-low", "kill-bounds", "reset-spacing",
                 "reset-pulse-length", "swdclk-while-reset"):
        r.problems(must_contain("host_test/fakes/fake_pins.cpp", rule),
                   "the fake pins no longer check a rule:")
    r.problems(must_contain("host_test/rails/test_rail_pins.cpp", "driven-while-killed",
                            "reset-spacing"),
               "the suite-wide assertion no longer names the rules:")
    r.says("held by the fake pins on every transition (driven-while-killed, reset-spacing, "
           "kill-driven-low, kill-bounds) and by host_test/rails/test_rail_pins.cpp")
    return r


# ---- R3: no ERASEALL, no ERASEUICR, no write to UICR -------------------------------------------

# The names core/nrf52/regs.h gives the registers nothing may write. A reference anywhere else
# under components/ is a hit, whatever it is doing with it: there is no legitimate reader of them
# outside the header, the simulator and the tests - and, since task p5-02 (S-5a), the one door:
# an exact list of two files, not a pattern. The same list as
# host_test/core/nrf52/test_nrf52_forbidden.cpp - which reads the tree at run time; this is the
# grep that fails before a compiler is started.
FORBIDDEN_REGISTERS = ("kEraseAll", "kEraseUicr", "kErasePagePartial", "uicr::", "kEraseAllStatus")
REGS_HEADER = "components/core/include/core/nrf52/regs.h"
DOOR_SOURCE = "components/core/nrf52/provision_door.cpp"
MAY_NAME_FORBIDDEN = (REGS_HEADER, DOOR_SOURCE)
# And since task p18-04 a third file, with a narrower licence than either: the nRF52 layer reads
# UICR.PSELRESET[0] and [1] to find out whether the module has a pin reset at all, and that is the
# whole of what it may name - `uicr::kPselReset...`, in a line that does not write. Anything else
# of the list in that file, or a write beside one of these names, is a hit like any other.
RESET_PIN_READER = "components/core/nrf52/nrf52.cpp"
PSELRESET_NAME = re.compile(r"uicr::kPselReset\w*")


def rail_no_chip_erase(r):
    """spec/SYSTEM.md S-5: no chip erase, ever, by anything automatic; S-5a: a person's command is
    the one exception, through one door - typed as `rak provision` on this unit's console, or given
    for this unit on meshmaster.dk and carried by the one job (amended 2026-12-22). The forbidden
    registers are named in exactly two files - regs.h, for the simulator and the reader, and
    provision_door.cpp, the door - and nowhere else under components/ and main/. Rail R3b holds the
    door to those two callers and to nothing else."""
    pattern = "|".join(re.escape(name) for name in FORBIDDEN_REGISTERS)
    files = [p for p in sources("components", "main") if p not in MAY_NAME_FORBIDDEN]
    hits = [h for h in grep(pattern, files, code_only=False) if h[0] != RESET_PIN_READER]
    # The reset pin's reader, by its own rule (task p18-04): PSELRESET's names struck out, nothing
    # else of the list may be left, and no line of it may write.
    reader_hits = grep(pattern, [RESET_PIN_READER], code_only=False)
    reads = 0
    for path, line, text in reader_hits:
        rest = PSELRESET_NAME.sub("", text)
        if re.search(pattern, rest) or "write" in rest:
            hits.append((path, line, text))
        elif "read(" in text:
            reads += 1
    if reads != 2:
        r.broken("%s does not read UICR.PSELRESET[0] and [1] (found %d read(s) of them): the one "
                 "UICR read this firmware has is gone, or it is no longer a read" % (RESET_PIN_READER, reads))
    else:
        r.looked_at("%s names UICR in %d line(s): the two reads of PSELRESET and no write"
                    % (RESET_PIN_READER, len(reader_hits)))
    if hits:
        r.broken("a forbidden register is named outside %s:" % " and ".join(MAY_NAME_FORBIDDEN), shown(hits))
    else:
        r.looked_at("%d files under components/ and main/, none naming one of %s"
                    % (len(files), ", ".join(FORBIDDEN_REGISTERS)))

    # And the header does name them, so that a grep which has stopped matching cannot pass; and
    # the door names the two it exists for (the CTRL-AP's ERASEALL and a UICR address) and never
    # the NVMC's erases, which S-5a does not need.
    in_header = grep(pattern, [REGS_HEADER], code_only=False)
    if len(in_header) < len(FORBIDDEN_REGISTERS):
        r.broken("%s names only %d of the %d forbidden registers: the grep is looking for the "
                 "wrong words" % (REGS_HEADER, len(in_header), len(FORBIDDEN_REGISTERS)))
    else:
        r.looked_at("%d lines of regs.h name them (the grep matches something)" % len(in_header))
    r.problems(must_exist(DOOR_SOURCE), "the door is gone:")
    if os.path.exists(os.path.join(ROOT, DOOR_SOURCE)):
        door_uses = grep(r"ctrl_ap::kEraseAll\b|uicr::", [DOOR_SOURCE])
        door_nvmc = grep(r"nvmc::kEraseAll\b|nvmc::kEraseUicr\b|kErasePagePartial", [DOOR_SOURCE])
        if not door_uses:
            r.broken("%s no longer writes the CTRL-AP's ERASEALL or UICR: the door is not the door" % DOOR_SOURCE)
        else:
            r.looked_at("%d lines of the door name the CTRL-AP's ERASEALL or a UICR address" % len(door_uses))
        if door_nvmc:
            r.broken("%s names an NVMC erase, which S-5a does not need:" % DOOR_SOURCE, shown(door_nvmc))

    r.problems(must_contain("host_test/sim/nrf52_chip.cpp", "NVMC.ERASEALL written",
                            "NVMC.ERASEUICR written", "CTRL-AP ERASEALL written", "a write to UICR",
                            "allowProvisioning"),
               "the simulated chip's tripwire no longer fires on all four, or cannot be disarmed by a door test:")
    r.problems(must_exist("host_test/core/nrf52/test_nrf52_forbidden.cpp",
                          "host_test/core/nrf52/test_provision_door.cpp"),
               "the test that shows the tripwire firing, or the door's, is gone:")
    r.says("held by the simulated chip's tripwire (armed by default: any of the four fails the "
           "running test unless it called allowProvisioning()), by "
           "host_test/core/nrf52/test_nrf52_forbidden.cpp and by the door's own tests")
    return r


# ---- R3b: the door has two callers ------------------------------------------------------------

# Who may include the door and the grant (task p5-02; task p20-03 for the second caller). The
# door's header: the sequence (core/provision/, task p5-03) and the door's own source. The grant's
# header: the sequence, the file where a parsed console verb runs (console.cpp - the parser only
# recognises the words), the file where the one job runs (components/agent/firmware_jobs.cpp - the
# second way S-5a gained on 22 December 2026), and the door's two files, which declare the type the
# door takes. Exact lists, not patterns; the directories that must include neither are named too,
# and one that does not exist yet is a pass, said so in the output.
DOOR_HEADER = "components/core/include/core/nrf52/provision_door.h"
GRANT_HEADER = "components/core/include/core/nrf52/provision_grant.h"
DOOR_INCLUDE = re.compile(r'^\s*#\s*include\s*[<"]core/nrf52/provision_door\.h[>"]')
GRANT_INCLUDE = re.compile(r'^\s*#\s*include\s*[<"]core/nrf52/provision_grant\.h[>"]')
SEQUENCE_DIR = "components/core/provision/"
# The sequence's two homes: its sources, and its headers where every header of core/ lives
# (tasks/phase-5/reports/02.md, deviation 2).
SEQUENCE_DIRS = (SEQUENCE_DIR, "components/core/include/core/provision/")
MAY_INCLUDE_DOOR = (DOOR_SOURCE,)
# **The two callers of the sequence, named** (task p20-03). A grant is made in exactly these two
# files and nowhere else: the console, from a line a person typed on this unit's port, and the one
# job, from the device id a person typed on meshmaster.dk. Everything else of components/agent/ is
# held by MUST_INCLUDE_NEITHER below, which names that directory.
THE_JOB_SOURCE = "components/agent/firmware_jobs.cpp"
MAY_INCLUDE_GRANT = (DOOR_HEADER, DOOR_SOURCE, "components/core/console/console.cpp", THE_JOB_SOURCE)
# And the maker each of the two may call: the typed line's is the console's and the sequence's own
# (which makes a grant of no kind for its check), the job's is the job's. A call to either from
# anywhere else is a third caller, whatever it includes.
GRANT_MAKERS = {
    "grantFromTypedCommand": ("components/core/console/console.cpp", "components/core/provision/provision.cpp"),
    "grantFromJobCommand": (THE_JOB_SOURCE,),
}
MUST_INCLUDE_NEITHER = ("components/core/supervisor", "components/core/update", "components/core/flasher",
                        "components/core/cycle", "components/core/agent", "components/agent",
                        "components/core/link", "components/core/net", "components/core/uplink",
                        "components/core/image", "components/core/board", "components/platform",
                        "components/modem", "main")


def rail_one_door(r):
    """spec/SYSTEM.md S-5a, amended 2026-12-22: the erase is reached from a person's command and
    from nothing else, and the command arrives one of two ways - typed on this unit's console, or
    given for this unit on meshmaster.dk and carried by the one job `twinoak.fw.provision`. Nothing
    automatic leads there: not the supervisor, not an update, not another job. provision_door.h is
    included by core/provision/ (the sequence, task p5-03: its sources there, its headers under
    include/core/provision/) and by nothing else; the grant's header by core/provision/,
    console.cpp (where the typed verb runs) and components/agent/firmware_jobs.cpp (where the one
    job runs) and nothing else; and each maker of a grant is called in the files named for it and
    nowhere else."""
    r.problems(must_exist(DOOR_HEADER, GRANT_HEADER, DOOR_SOURCE), "the door or the grant is gone:")
    if must_exist(DOOR_HEADER, GRANT_HEADER, DOOR_SOURCE):
        return r
    files = sources("components", "main")

    def includes_of(rx):
        return [p for p in files if any(rx.match(line) for line in read(p).splitlines())]

    door_users = includes_of(DOOR_INCLUDE)
    grant_users = includes_of(GRANT_INCLUDE)

    def allowed(path, may):
        return path in may or any(path.startswith(d) for d in SEQUENCE_DIRS)

    bad_door = [p for p in door_users if not allowed(p, MAY_INCLUDE_DOOR)]
    bad_grant = [p for p in grant_users if not allowed(p, MAY_INCLUDE_GRANT)]
    if bad_door:
        r.broken("the door's header is included outside %s and %s:" % (SEQUENCE_DIR, ", ".join(MAY_INCLUDE_DOOR)),
                 bad_door)
    else:
        r.looked_at("provision_door.h is included by: %s" % ", ".join(door_users))
    if bad_grant:
        r.broken("the grant's header is included outside %s and %s:" % (SEQUENCE_DIR, ", ".join(MAY_INCLUDE_GRANT)),
                 bad_grant)
    else:
        r.looked_at("provision_grant.h is included by: %s" % ", ".join(grant_users))

    # The grep must still match something: the door's own source includes both.
    if DOOR_SOURCE not in door_users or DOOR_SOURCE not in grant_users:
        r.broken("%s does not include the door's and the grant's headers: the grep is looking for "
                 "the wrong lines" % DOOR_SOURCE)

    # The directories that must include neither, each by name, whether it exists yet or not.
    for d in MUST_INCLUDE_NEITHER:
        if not os.path.isdir(os.path.join(ROOT, d)):
            r.looked_at("%s/: does not exist yet, so includes neither (pass)" % d)
            continue
        prefix = d + "/"
        offenders = [p for p in door_users + grant_users if p.startswith(prefix) and not allowed(p, MAY_INCLUDE_GRANT)]
        if offenders:
            r.broken("%s/ reaches the door:" % d, offenders)
        else:
            r.looked_at("%s/: includes neither" % d)
    # -- and the makers of a grant, each held to the files named for it (task p20-03)
    for maker, may_call in GRANT_MAKERS.items():
        callers = sorted({h[0] for h in grep(maker + r"\s*\(", files)
                          if h[0] not in (GRANT_HEADER, DOOR_SOURCE)})
        strangers = [p for p in callers if p not in may_call]
        if strangers:
            r.broken("%s() is called outside %s:" % (maker, ", ".join(may_call)), strangers)
        elif not callers:
            r.broken("%s() is called by nothing under components/ and main/: the grep is looking "
                     "for the wrong name, or the caller is gone" % maker)
        else:
            r.looked_at("%s() is called by: %s" % (maker, ", ".join(callers)))

    sequence_exists = os.path.isdir(os.path.join(ROOT, SEQUENCE_DIR))
    r.says("%s %s; the door's header is included by %d file(s), the grant's by %d, and the two "
           "makers of a grant by %d file(s) between them"
           % (SEQUENCE_DIR, "exists" if sequence_exists else "does not exist yet (task p5-03)",
              len(door_users), len(grant_users),
              sum(len(v) for v in GRANT_MAKERS.values())))
    return r


# ---- R4: the flasher writes inside the region and the settings page ----------------------------


def rail_flash_region(r):
    """docs/ARCHITECTURE.md §5: the region is this firmware's own table per board, a manifest's
    app_region must lie inside it, and the settings page is reached through one function whose
    region is that page alone. It never touches the file system, the SoftDevice, the bootloader or
    UICR."""
    # By construction: there is no erasePage or writeWords without a FlashRegion.
    nrf = without_comments(read("components/core/include/core/nrf52/nrf52.h"))
    for call in ("erasePage", "writeWords"):
        declarations = re.findall(r"\b%s\s*\(([^)]*)\)" % call, nrf, re.S)
        if not declarations:
            r.broken("%s is not declared in core/nrf52/nrf52.h" % call)
        for args in declarations:
            if "FlashRegion" not in args:
                r.broken("%s(%s) takes no FlashRegion: a write with no region guard" % (call, args))
    r.looked_at("core/nrf52/nrf52.h: every erase and write takes a FlashRegion")

    # And the simulated chip refuses to be flashed by a test that has not said which region may
    # be touched, so "asserted at the end of every test that flashes" is a property of the
    # simulator and not of everybody's care.
    r.problems(must_contain("host_test/sim/nrf52_chip.cpp", "no test may flash a chip without"),
               "the simulated chip no longer insists on a declared region:")
    r.problems(must_contain("host_test/core/flasher/flasher_bench.h", "onlyTouch", "alsoTouch"),
               "the flasher's bench no longer declares the region:")
    r.problems(must_contain("host_test/core/update/update_bench.h", "onlyTouch", "alsoTouch"),
               "the update's bench no longer declares the region:")
    r.says("held by the simulated chip: an erase or a write outside the declared window fails the "
           "running test, and a test that flashes without declaring one fails at the chip's "
           "destructor")
    return r


# ---- R5: nothing reaches the store or a radio without the six checks ---------------------------


def rail_six_checks(r):
    """spec/FIRMWARE-MANIFEST.md §5 and docs/ARCHITECTURE.md §6: the two tokens have no public
    constructor and are the only arguments the store's write doors take, so nothing can make the
    store erase a sector without a signed manifest naming that file for that slot."""
    verdict = without_comments(read("components/core/include/core/image/verdict.h"))
    for token in ("ExpectedFile", "AcceptedImage"):
        block = re.search(r"class %s\b.*?\n\};" % token, verdict, re.S)
        if block is None:
            r.broken("class %s was not found in core/image/verdict.h" % token)
            continue
        body = block.group(0)
        friends = re.findall(r"friend\s+class\s+(\w+)", body)
        if friends != ["ImageVerdict"]:
            r.broken("%s's friends are %s; only ImageVerdict may make one"
                     % (token, friends or "none"))
        if not re.search(r"private:.*?\b%s\(\)" % token, body, re.S):
            r.broken("%s's default constructor is not private: a token could be forged" % token)
        r.looked_at("%s: one friend (ImageVerdict), its constructor private" % token)

    # Nothing else in the firmware befriends them.
    hits = [h for h in grep(r"friend\s+class\s+ImageVerdict", sources("components"))
            if h[0] != "components/core/include/core/image/verdict.h"]
    if hits:
        r.broken("ImageVerdict is befriended outside verdict.h:", shown(hits))

    store = without_comments(read("components/core/include/core/image/store.h"))
    for door, token in (("beginWrite", "ExpectedFile"), ("commit", "AcceptedImage")):
        signature = re.search(r"StoreError\s+%s\s*\(([^;{]*)\)" % door, store, re.S)
        if signature is None:
            r.broken("the store's %s() was not found in core/image/store.h" % door)
        elif token not in signature.group(1):
            r.broken("the store's %s() does not take an %s: %s"
                     % (door, token, signature.group(1).strip()))
        else:
            r.looked_at("store::%s() takes an %s and nothing else will do" % (door, token))

    r.problems(must_exist("host_test/core/image/test_verdict.cpp",
                          "host_test/rails/test_rail_tokens.cpp"),
               "the tests that hold the token are gone:")
    r.says("held by the type: host_test/rails/test_rail_tokens.cpp fails to compile the forgeries "
           "and test_verdict.cpp walks the six checks over the spec's fixtures")
    return r


# ---- R6: a normal build trusts no test key and has no signing code -----------------------------

# The one source file that may read the build switch: core/image/trust.cpp, where two
# static_asserts hold the generated table and the switch to each other - a table with the test key
# can only come from a build that asked for it, and a build that asked for it must have got it. It
# is the opposite of a path that trusts a key quietly, and it is why it is allowed.
TEST_KEY_READER = "components/core/image/trust.cpp"


def rail_no_test_key(r):
    """spec/FIRMWARE-MANIFEST.md §3 and §5, task p2-01: a normal build carries the keys of
    keys/release-keys.txt and nothing else, and no build of any kind can sign anything."""
    # The source side: the build-time switch is read in one place, and only to hold the generated
    # table to it.
    hits = [h for h in grep(r"TWINOAK_TRUST_TEST_KEY", sources("components", "main"))
            if h[0] != TEST_KEY_READER]
    if hits:
        r.broken("the test-key switch is read outside %s:" % TEST_KEY_READER, shown(hits))
    else:
        r.looked_at("the switch is read only in %s, by two static_asserts" % TEST_KEY_READER)
    r.problems(must_contain(TEST_KEY_READER, "static_assert(generated::kTrustsTestKey",
                            "static_assert(!generated::kTrustsTestKey"),
               "the build switch and the generated table are no longer held to each other:")

    # The image side cannot be checked from the source: verify.sh's build step searches the two
    # built images for the key's bytes and the +TESTKEY stamp and the linker map for a signing
    # symbol, and its release step expects the tooling to refuse a test-key build. This rail
    # holds *those* to existing.
    r.problems(must_contain("tools/verify.sh", "check_trust_in_image",
                            "crypto_sign_ed25519_tweet", "test key bytes",
                            "build_release.py accepted a test-key build"),
               "verify.sh no longer searches the built image and the map:")
    r.looked_at("verify.sh: the built images are searched for the key's bytes and the stamp, the "
                "map for a signing symbol, and build_release.py is made to refuse a test-key build "
                "twice")
    r.problems(must_exist("tools/release/test_release.py"),
               "the release tooling's own tests are gone:")
    r.says("held by tools/verify.sh over the built image (the key's bytes, the +TESTKEY stamp, the "
           "linker map) and by the release tooling's refusal - neither reachable from the source "
           "alone")
    return r


# ---- R7: TLS is always verified, and no http:// ------------------------------------------------

TLS_FILE = "components/modem/walter_tls.cpp"


def rail_tls_verified(r):
    """spec/SYSTEM.md S-12 and docs/ARCHITECTURE.md §9: the modem's TLS validation levels other
    than "the chain and the host name" are named nowhere, the one that is appears in one file,
    tlsConfigProfile is called from exactly one code line, and no http:// literal is in the code.
    Task p3-02's checks, which lived in verify.sh; the rail is the same."""
    files = sources("components", "main")

    hits = [h for h in grep(r"WALTER_MODEM_TLS_VALIDATION_", files)
            if "WALTER_MODEM_TLS_VALIDATION_URL_AND_CA" not in h[2]]
    if hits:
        r.broken("a TLS validation level other than URL_AND_CA is named:", shown(hits))
    else:
        r.looked_at("no validation level but URL_AND_CA (the chain and the host name) is named")

    hits = [h for h in grep(r"WALTER_MODEM_TLS_VALIDATION_URL_AND_CA", files) if h[0] != TLS_FILE]
    if hits:
        r.broken("the TLS validation level is named outside %s:" % TLS_FILE, shown(hits))
    else:
        r.looked_at("URL_AND_CA appears only in %s" % TLS_FILE)

    # The call, by the library's own name for it. Since task p24-01 the door is handed the call's
    # name on the line before (rail R26), so the bare word is on two lines and the call on one.
    calls = grep(r"WalterModem::tlsConfigProfile", files)
    if len(calls) != 1 or calls[0][0] != TLS_FILE:
        r.broken("tlsConfigProfile appears in %d code lines; it must be exactly one, in %s:"
                 % (len(calls), TLS_FILE), shown(calls))
    else:
        r.looked_at("tlsConfigProfile is called once, at %s:%d" % (calls[0][0], calls[0][1]))

    hits = grep(r'"http://', files)
    if hits:
        r.broken("an http:// literal in the firmware's code:", shown(hits))
    else:
        r.looked_at("no http:// literal")

    # The copied library and its test support (task p4-01) are not ours, but the rail is about this
    # unit: a way of not verifying a certificate anywhere in the tree would be one. Entry A refuses
    # the same list over the same trees; R7 does it too, because this is the rail that says so and
    # a rail with one holder is a rail that can be lost by editing one entry.
    copied = copied_sources(AGENT_CORE, AGENT_CORE_HOST)
    bypasses = []
    for pattern in TLS_BYPASSES:
        bypasses.extend(grep(re.escape(pattern), copied, code_only=False))
    if bypasses:
        r.broken("a way of skipping certificate verification in the copied trees:", shown(bypasses))
    else:
        r.looked_at("%d copied files of the agent core, none of the %d ways of skipping "
                    "certificate verification" % (len(copied), len(TLS_BYPASSES)))
    hits = grep(r'"http://', copied, code_only=False)
    if hits:
        r.broken("an http:// literal in the copied agent core:", shown(hits))
    else:
        r.looked_at("no http:// literal in the copied trees either")
    # And the one thing the library asks of this end: the URL it is given must be https. The
    # uplink refuses anything else (task p4-03) and the settings refuse to store it (S-12).
    r.problems(must_contain("components/core/settings/keys.cpp",
                            "the scheme must be https:// (S-12: TLS is verified)"),
               "the settings no longer refuse a server.url that is not https:")
    r.problems(must_exist("host_test/core/net/test_trust_rail.cpp"),
               "the test half of the TLS rail is gone:")
    r.says("held here over components/, main/ and both copied trees, and by "
           "host_test/core/net/test_trust_rail.cpp, which names the file and line")
    return r


# ---- R8, R9: nothing identifying, and nothing the mesh said, is written down --------------------


def rail_no_secrets(r):
    """spec/SYSTEM.md S-12: a password is in RAM for the length of the exchange and nowhere else;
    the IMEI, ICCID and IMSI identify a subscription and `lte id` is the only thing that prints
    them."""
    r.problems(must_contain("host_test/rails/test_rail_secrets.cpp",
                            "every command of the table", "the journal", "the wake record",
                            "the retained records"),
               "the capture test no longer covers all of it:")
    r.problems(must_exist("host_test/core/console/test_console_secrets.cpp",
                          "host_test/core/uplink/test_uplink_privacy.cpp"),
               "the tests this rail was built on are gone:")
    # The settings table is where a key becomes a secret; a secret that stopped being one would
    # make the capture test pass by printing something nobody minds. The `secret` field is the
    # fifth of a KeyDef row (core/settings/keys.h), after the kind.
    table = without_comments(read("components/core/settings/keys.cpp"))
    for key in ("kLtePin", "kServerToken"):
        row = re.search(r"\{Key::%s,[^}]*?Kind::\w+,\s*(true|false)" % key, table, re.S)
        if row is None:
            r.broken("%s has no row in core/settings/keys.cpp: the capture test provisions it" % key)
        elif row.group(1) != "true":
            r.broken("%s is no longer marked secret in core/settings/keys.cpp" % key)
    r.looked_at("core/settings/keys.cpp marks lte.pin and server.token secret")
    # The one place in this firmware where both values really do go out on a wire, and so the one
    # new way a printed line could carry one: the modem library's TX/RX trace (task p10-06), which
    # since v0.1.3 the release build can switch on. Its lines do not pass through the console, so
    # the capture above cannot see them; they pass through core/trace/redact.h instead, and that
    # test puts a real request head with a known token through the whole of the hook.
    r.problems(must_exist("components/core/trace/redact.cpp",
                          "host_test/core/trace/test_redact.cpp"),
               "the trace's redaction, which the modem's TX/RX lines go through, is gone:")
    r.problems(must_contain("host_test/core/trace/test_redact.cpp",
                            "a request with a known token through the hook",
                            "AT+CPIN=********"),
               "the trace's own secret test no longer covers both secrets:")
    r.problems(must_contain("components/modem/modem_trace.cpp", "formatAndRedact"),
               "the log hook no longer redacts the line it prints:")
    r.looked_at("the modem's trace prints through core/trace/redact.h and nothing else")
    r.says("held by host_test/rails/test_rail_secrets.cpp: two secrets provisioned, a simulated "
           "day of wakes, every command of the table, and the console, the log ring, `status`, the "
           "journal's bytes, the retained records and the wake records all searched; and, for the "
           "modem's trace, by host_test/core/trace/test_redact.cpp")
    return r


def rail_nothing_the_mesh_said(r):
    """spec/SYSTEM.md S-12: nothing the mesh says is logged as text. The scanner's lines and a
    mesh reply's payload are offered to whoever asked for them and written down nowhere."""
    r.problems(must_contain("host_test/rails/test_rail_secrets.cpp", "what the mesh said"),
               "the capture test no longer searches for the radio's payloads:")
    # Since phase 4 the mesh says more than a scanner's line: a neighbour answers a job, and a
    # stranger's advert carries a name. Both are searched for over a month of wakes as an exit
    # node, in the console's ring, the library's own log, the journal and the retained records -
    # and **not** in a job's result or an observation batch, which are what the server asked for
    # (task p4-06; the rail is never written down, not never sent).
    r.problems(must_contain(AGENT_MONTH_RAIL, "R9   nothing the mesh said is logged as text",
                            "what a neighbour's config.read answered",
                            "the name a stranger put in an advert"),
               "the agent's month no longer searches for what the mesh said:")
    r.says("held by the same capture (the scripted radio's payloads) and by %s: a month as an "
           "exit node, with a neighbour's own setting and a stranger's advert name searched for "
           "in everything this unit wrote down" % AGENT_MONTH_RAIL)
    return r


# ---- R10: never both updates in one wake -------------------------------------------------------


def rail_one_update(r):
    """spec/SYSTEM.md S-7: one wake updates the radio or the Walter, not both; and a Walter image
    on trial or unconfirmed refuses to start either."""
    r.problems(must_contain("components/core/cycle/wake_cycle.cpp", "one update step a wake (S-7)"),
               "the wake cycle no longer refuses the second update step:")
    r.problems(must_contain("host_test/rails/test_rail_updates.cpp", "S-7", "journal"),
               "the month that asserts S-7 on the journal is gone:")
    r.problems(must_exist("host_test/core/cycle/test_wake_backend.cpp"),
               "the test of a backend asking for both is gone:")
    r.says("held by host_test/rails/test_rail_updates.cpp: a month of wakes in which both updates "
           "are asked for at every one, asserted on the journal")
    return r


# ---- R11: the supervisor's daily caps ----------------------------------------------------------


def rail_daily_caps(r):
    """docs/ARCHITECTURE.md §8: the caps are per day, they survive a restart, and a cap is
    forgiven only when a whole day can be shown to have passed."""
    r.problems(must_exist("host_test/core/supervisor/test_supervisor_property.cpp",
                          "host_test/rails/test_rail_caps.cpp"),
               "the property test or its longer horizon is gone:")
    r.says("held by host_test/rails/test_rail_caps.cpp: phase 2 task 05's property test over a "
           "longer horizon, with the clock re-anchored and the power cut")
    return r


# ---- R12: core/ knows nothing of ESP-IDF or the modem library ----------------------------------

# The ESP-IDF tree's own prefixes plus the two neighbours core/ must not know about. The same list
# as tools/cmake/no_idf_include.cmake, which runs as a build step; this is the same check before
# anything is configured, so a bad include is a sentence and not a compiler error.
IDF_INCLUDE_PREFIXES = (
    "esp_", "esp32", "esp-idf", "freertos/", "driver/", "soc/", "hal/", "rom/", "xtensa",
    "riscv/", "sdkconfig", "nvs", "spi_flash", "bootloader", "lwip/", "mbedtls/", "esp_log",
    "Arduino", "fatfs", "WalterModem", "platform/", "modem/",
)
INCLUDE = re.compile(r'^\s*#\s*include\s*[<"]([^>"]*)[>"]')


def rail_core_is_portable(r):
    """docs/ARCHITECTURE.md §1: the logic lives in components/core/ with no ESP-IDF include and no
    modem symbol, so that everything which can go wrong in the field has a host test that makes it
    go wrong. components/agent/ (task p4-02, the agent's half of the library's seams) is logic
    too and is held to the same."""
    files = sources("components/core", "components/agent")
    bad = []
    for path in files:
        for number, line in enumerate(read(path).splitlines(), 1):
            m = INCLUDE.match(line)
            if m and any(m.group(1).startswith(p) for p in IDF_INCLUDE_PREFIXES):
                bad.append((path, number, line.strip()))
    if bad:
        r.broken("components/core/ or components/agent/ includes something of the board:", shown(bad))
    else:
        r.looked_at("%d files under components/core/ and components/agent/, no ESP-IDF or modem "
                    "include" % len(files))

    hits = grep(r"\b(WalterModem|WALTER_MODEM_[A-Z_]+)\b", files)
    if hits:
        r.broken("a WalterModem symbol in components/core/ or components/agent/:", shown(hits))
    else:
        r.looked_at("no WalterModem symbol in components/core/ or components/agent/")

    r.problems(must_exist("tools/cmake/no_idf_include.cmake"),
               "the build step that checks the same thing is gone:")
    r.says("held here and by tools/cmake/no_idf_include.cmake, a build step of both the firmware "
           "build and host_test/")
    return r


# ---- R13: spec/ is the copy it claims to be ----------------------------------------------------


def rail_spec_is_a_copy(r):
    """spec/README.md and tasks/README.md: spec/ is copied from the design repository, never
    edited here, and held byte for byte against spec/MANIFEST.txt."""
    try:
        done = subprocess.run([sys.executable, "spec/tools/specsync.py", "verify", "spec"],
                              cwd=ROOT, capture_output=True, text=True, timeout=300)
    except (OSError, subprocess.SubprocessError) as e:
        return r.broken("specsync.py could not be run: %s" % e)
    last = [line for line in (done.stdout + done.stderr).splitlines() if line.strip()]
    if done.returncode != 0:
        return r.broken("specsync.py verify spec failed:", last[-8:])
    r.looked_at(last[-1] if last else "specsync.py verify spec: ok")
    r.says("held by spec/tools/specsync.py against spec/MANIFEST.txt (verify.sh's first step runs "
           "it too)")
    return r


# ---- R14: no mesh request is sent by this firmware outside the agent ---------------------------

# The request types of LINK-PROTOCOL.md §6 and §7 - everything that needs the MESH_CLIENT or
# OBSERVATIONS capability. The codec encodes them and the client has a call for each (phase 1's
# work), and since task p4-02 one place above the link uses them: components/agent/, the agent's
# LinkMesh (spec/SYSTEM.md S-4), reached by the agent's runner (task p4-05) and, for the bench, by
# the console's `rak mesh status` through the seam of core/console/mesh_probe.h. Nothing else may
# name one, and no wake sends one until the agent is behind the backend seam (the simulated month
# counts them).
MESH_REQUESTS = ("kJobBegin", "kJobEnd", "kPathSet", "kPathGet", "kSendLogin", "kSendRequest",
                 "kSendCli", "kSendDiscovery", "kSendTrace", "kReplyGet", "kObsPull",
                 "kMeshCounters")


def rail_no_mesh_request(r):
    """spec/SYSTEM.md §8: the mesh is spoken by the agent and by nobody else. Phase 3's wording was
    "none at all" because that pile ended at a seam; since task p4-05 a wake *with* the agent sends
    what a claimed job asked for and not a packet more (rail R16), and a wake **without** one -
    which is what `WALTER_AGENT=0` and phase 3's own month are - still sends none at all."""
    pattern = r"\b(%s)\b" % "|".join(MESH_REQUESTS)
    allowed = re.compile(r"^components/(core/(link/|include/core/link/)|agent/)")
    hits = [h for h in grep(pattern, sources("components", "main")) if not allowed.match(h[0])]
    if hits:
        r.broken("a mesh request type is named above the link and outside the agent:", shown(hits))
    else:
        r.looked_at("the %d mesh request types are named only under components/core/link/ and "
                    "components/agent/" % len(MESH_REQUESTS))

    r.problems(must_contain("host_test/core/cycle/test_wake_month.cpp", "No mesh request"),
               "the month's assertion is gone:")
    r.problems(must_contain("host_test/rails/test_rail_updates.cpp", "mesh"),
               "the rails' own month no longer counts mesh requests:")
    r.says("held here and by the simulated month, which counts what the radio was asked over "
           "every wake of it")
    return r


# ---- R15 ... R21: the rails phase 4 inherited (task p4-06) -------------------------------------
# The agent library arrives with rails of its own, each held by a test in the repository it comes
# from (its docs/library.md, *the rails the consumer inherits and must keep*). What those tests
# cannot see is this end of the seams: the link, the modem, the console, the journal. These seven
# entries are that half, and the test that holds most of them is one month of wakes as an exit
# node with everything that could leak planted in it
# (host_test/rails/test_rail_agent_month.cpp).

AGENT_MONTH_RAIL = "host_test/rails/test_rail_agent_month.cpp"
LINK_MESH_TEST = "host_test/agent-link/test_link_mesh.cpp"


def rail_password_in_ram(r):
    """spec/SYSTEM.md S-12 and S-13: a password is in RAM for the length of the exchange and
    nowhere else. The library wipes its own `mm::Credentials`; this end's half is the link - the
    request and frame buffers after a `SEND_LOGIN` or a sensitive `SEND_CLI`, and the receive side
    too, because a repeater answers `password now: <new>` (task p4-02) - and the one place a
    password could be written down on purpose, a frame log, which this firmware does not have."""
    r.problems(must_contain("components/core/include/core/link/client/client.h",
                            "wiped after the exchange"),
               "the link client no longer promises to wipe:")
    r.problems(must_contain("components/core/link/client/client.cpp",
                            "void Client::wipeBuffers()", "receiver_.wipe()"),
               "the link client no longer wipes both sides:")
    r.problems(must_contain("components/core/link/codec/frame.cpp", "void FrameReceiver::wipe()"),
               "the receiver's own wipe is gone:")
    r.problems(must_contain("components/agent/link_mesh.cpp",
                            "the one buffer of this object that ever holds a password"),
               "the mesh client no longer says which buffer holds a password:")

    # A frame log is the one thing that would write a login's payload down on purpose. The library
    # has the redaction for a consumer that keeps one (agent/Credentials.h); nothing here calls it,
    # which is how this firmware keeps the rail: there is no frame log to redact.
    hits = grep(r"redact(Login)?PayloadHex", sources("components", "main"), code_only=False)
    if hits:
        r.broken("something here formats a frame's payload into a line (a frame log): the "
                 "redaction is the library's for a consumer that has one, and this rail is that "
                 "this firmware has none:", shown(hits))
    else:
        r.looked_at("no frame log anywhere: nothing calls the library's payload redaction")

    r.problems(must_contain(LINK_MESH_TEST, "APasswordIsZeroInEveryBufferItCrossedAndOnTheWireOnce",
                            "APasswordSetRecordsNoValueAnywhereThroughTheLink"),
               "task p4-02's read-back tests are gone:")
    r.problems(must_contain(AGENT_MONTH_RAIL, "APasswordIsZeroInEveryBufferItCrossedAfterAWholeWake",
                            "the neighbour's admin password"),
               "the read-back inside a whole wake is gone:")
    r.says("held by %s (the password read back out of LinkMesh, the link client and the RAK after "
           "a whole wake, on the wire once, and in no log) and by task p4-02's two cases at the "
           "library's seam" % AGENT_MONTH_RAIL)
    return r


# The link client's five sends: one request of LINK-PROTOCOL.md §6.2 each, and one packet on the
# air each. Only the agent's mesh client may call them - that is what makes `client_tx` countable.
LINK_SENDS = ("sendLogin", "sendRequest", "sendCli", "sendDiscovery", "sendTrace")
MESH_CLIENT = "components/agent/link_mesh.cpp"


def rail_one_packet_per_command(r):
    """spec/SYSTEM.md S-12: one packet per command. Every `SEND_*` of §6.2 is one packet on the
    air, the radio counts them as `client_tx` (§6.4), and the figure a wake reports is the radio's
    own - so a second send, a retry that re-sends or a send nobody asked for is visible as a
    difference. The link client's five sends have exactly one caller."""
    # Two kinds of call wear the same five names: the **link client's** (one §6.2 request, one
    # packet) and the **mesh client's** (mm::IMesh, which makes exactly one of the first). They are
    # told apart by what they are called on, so that the console's probe - which goes through the
    # mesh client and is counted - is not mistaken for a second way onto the air.
    call = re.compile(r"(\w+)\s*(?:\.|->)\s*(%s)\s*\(" % "|".join(LINK_SENDS))
    on_the_client = {}
    on_a_mesh = {}
    for path in sources("components", "main"):
        if path.endswith("/client.cpp") or path.endswith("client/client.h"):
            continue  # the link client's own definition
        for number, line in enumerate(read(path).splitlines(), 1):
            if COMMENT.match(line):
                continue
            for receiver, name in call.findall(line):
                where = on_the_client if "client" in receiver.lower() else on_a_mesh
                where.setdefault(path, []).append(name)
    outside = sorted(p for p in on_the_client if p != MESH_CLIENT)
    if outside:
        r.broken("the link client's sends are called outside %s, so client_tx is no longer one "
                 "packet per command:" % MESH_CLIENT,
                 ["%s: %s" % (p, ", ".join(on_the_client[p])) for p in outside])
    elif not on_the_client:
        r.broken("no call of the link client's sends was found at all: the grep has stopped "
                 "matching")
    else:
        r.looked_at("the five §6.2 sends of the link client are called only from %s (%d calls)"
                    % (MESH_CLIENT, len(on_the_client[MESH_CLIENT])))
    above = sorted(p for p in on_a_mesh if not p.startswith("components/agent/"))
    if above:
        r.broken("something outside components/agent/ sends on a mesh:",
                 ["%s: %s" % (p, ", ".join(on_a_mesh[p])) for p in above])
    else:
        r.looked_at("the mesh client's own sends are reached from %d file(s) of components/agent/, "
                    "each one request of the link client" % len(on_a_mesh))

    r.problems(must_contain(MESH_CLIENT, "link_counters_.sends"),
               "the mesh client no longer counts the packets it was told went out:")
    r.problems(must_contain(AGENT_MONTH_RAIL, "client_tx moved by"),
               "the month no longer holds client_tx to the runner's sends:")
    r.problems(must_contain("host_test/agent-backend/test_agent_month.cpp",
                            "client_tx equals the runner's transactions"),
               "task p4-05's month no longer holds the equality:")
    r.problems(must_contain(LINK_MESH_TEST, "ClientTxIsTheRunnersTransactionsAcrossAMixOfJobs"),
               "task p4-02's own count of the packets is gone:")
    r.says("held by %s: every wake of a month, the radio's client_tx moved by exactly the number "
           "of sends the runner was told went out" % AGENT_MONTH_RAIL)
    return r


# Where the token may be read. The console's one line prints the *word* `set` or `unset` and never
# the value, which is why it is allowed to name the getter at all.
TOKEN_READERS = ("components/agent/modem_uplink.cpp",
                 "components/agent/firmware_jobs.cpp",
                 "components/core/include/core/settings/settings.h",
                 "components/core/console/console.cpp")


def rail_token_one_host(r):
    """spec/SYSTEM.md S-12 and the agent API: the server's token is printed by nothing, is sent as
    one `Authorization: Bearer` header to the configured host, and is never carried past the first
    host of a redirect (core/net/client.h). Task p4-03's rail, held here over a month."""
    hits = grep(r"serverToken\s*\(", sources("components", "main"))
    outside = sorted({h[0] for h in hits} - set(TOKEN_READERS))
    if outside:
        r.broken("the token is read outside the four places that may:", shown(hits))
    else:
        r.looked_at("the token is read in %d places: the two agent calls, the getter and the "
                    "console's `set`/`unset` line" % len({h[0] for h in hits}))
    # The console's line, exactly: the word and never the value.
    r.problems(must_contain("components/core/console/console.cpp",
                            'printf("server.token %s\\n", settings_->serverToken()[0] != 0 ? "set" : "unset")'),
               "the console's token line is no longer the word `set` or `unset`:")
    # And it goes out as a header, never in a path: the HTTPS client takes it as one option and
    # drops it at a redirect to another host.
    r.problems(must_contain("components/core/include/core/net/client.h",
                            "never carried to a different host"),
               "the HTTPS client no longer promises to drop the header at a redirect:")
    r.problems(must_contain("components/agent/modem_uplink.cpp", "options.authorization = secret_"),
               "the uplink no longer sends the token as the Authorization header:")
    r.problems(must_contain("host_test/agent/test_modem_uplink.cpp",
                            "in no log line, in no error text, in no URL and in no trace"),
               "task p4-03's token test is gone:")
    r.problems(must_contain(AGENT_MONTH_RAIL, "the token's one route"),
               "the month no longer searches for the token:")
    r.says("held by %s (every request's path, body and headers over a month, every call's error "
           "text, the console, the log, the journal and the kept image searched) and by task "
           "p4-03's own case" % AGENT_MONTH_RAIL)
    return r


# What components/agent/ may ask the image store for: reading, and the bad list. Everything that
# writes - a sector erased, a record committed - takes a token of the verdict (R5), and the only
# thing that makes one is the six checks of spec/FIRMWARE-MANIFEST.md §5, inside core/update/Fetch.
#
# `verify` is on this list from task p16-02, and it is a read: `Store::verify` is a const method
# that reads an area back and compares its SHA-256 with the record's (core/image/store.h). It
# cannot erase, write or commit anything, and it cannot make an image out of bytes - it can only
# say that bytes which already passed the six checks still hash to what the record promised. The
# offer asks it before answering `stored` to a release it already holds, so that a slot whose
# bytes have rotted is downloaded again rather than promised to the server.
STORE_READS = ("read", "isBad", "begin", "records", "badCount", "verify")


def rail_server_chooses_nothing(r):
    """spec/SYSTEM.md S-6 and FIRMWARE-MANIFEST.md §5: the server offers, this firmware decides.
    An offer is a URL and a hash, and the six checks are run here over the bytes as they land; an
    apply is a hash the unit must already hold, and whether the flashed image is good is the
    update machine's health check and nothing the server says."""
    calls = re.findall(r"parts_\.store->(\w+)\s*\(", read("components/agent/firmware_jobs.cpp"))
    writes = sorted({c for c in calls if c not in STORE_READS})
    if writes:
        r.broken("the agent's firmware jobs call the store's %s: an image must reach it only "
                 "through core/update/Fetch, which runs the six checks"
                 % ", ".join(writes))
    else:
        r.looked_at("the agent's firmware jobs only read the store (%s)" % ", ".join(sorted(set(calls))))

    tokens = grep(r"\b(ExpectedFile|AcceptedImage)\b", sources("components/agent"))
    if tokens:
        r.broken("components/agent/ names a verdict token: only the six checks may make one:",
                 shown(tokens))
    else:
        r.looked_at("components/agent/ names neither verdict token")

    r.problems(must_contain("components/agent/firmware_jobs.cpp", "Fetch", "runInto"),
               "the offer no longer goes through core/update/Fetch:")
    r.problems(must_contain("host_test/agent/test_firmware_jobs.cpp",
                            "no image for the slot at check 3",
                            "rolled back with the journal in the result"),
               "the two cases that hold the decision here are gone:")
    r.problems(must_contain(AGENT_MONTH_RAIL, "however firmly the server offered it",
                            "health check fails it and the golden"),
               "the month no longer refuses an offer and rolls an apply back:")
    r.says("held by host_test/agent/test_firmware_jobs.cpp (an offer refused at check 3 although "
           "the server offered it; an apply the server called good rolled back by our own health "
           "check) and again inside the month of %s" % AGENT_MONTH_RAIL)
    return r


def rail_no_job_left_leased(r):
    """unit-protocol.md §3 and docs/library.md §7: a wake either posts a job's result or keeps it
    to post later - it never ends with a job claimed, finished and silent, because a lease the
    server is still holding is a job nobody will run again until it expires. A result the server
    would not take is kept in the flash window across the sleep (the kept image, agent/IRetained.h)
    and posted by the next wake that reaches a server."""
    r.problems(must_contain("components/agent/agent_backend.cpp", "kept"),
               "the backend no longer keeps what it could not post:")
    r.problems(must_exist("components/agent/region_store.cpp",
                          "components/agent/include/walter_agent/region_store.h",
                          "host_test/agent/test_region_store.cpp"),
               "the flash window a result waits in is gone:")
    r.problems(must_contain("host_test/agent-backend/test_agent_month.cpp",
                            "No job left leased by a finished wake"),
               "task p4-05's month no longer asserts it:")
    r.problems(must_contain(AGENT_MONTH_RAIL, "R19, no job left leased"),
               "the rails' own month no longer asserts it:")
    r.says("held by both months: every wake that reached the server ended with the runner's "
           "queue empty, and a wake whose server was away kept its result in the flash window")
    return r


# Who may start an update. Three files, and each is a person or a claimed job: the wake cycle (the
# backend's ask, which with the agent built is a `twinoak.fw.apply` the server leased to this
# unit), the console (a line somebody typed), and the agent's firmware jobs (the claim itself).
# Nothing else - no supervisor rung, no boot path, no timer.
UPDATE_STARTERS = ("components/core/cycle/wake_cycle.cpp",
                   "components/core/console/console.cpp",
                   "components/agent/firmware_jobs.cpp",
                   "components/core/supervisor/supervisor.cpp")
SUPERVISOR = "components/core/supervisor/supervisor.cpp"
# A session of the radio as a scanner (task p16-03): **two** doors and not four. A typed
# `rak session` and the server's `twinoak.noisescope.session` job are the only things that may
# begin one; the wake cycle may only *end* an open one, and that is the rail that gets the
# repeater back after a reset, a crash or a power cut. So wake_cycle.cpp is deliberately absent
# from this list and present in the one above.
SESSION_STARTERS = ("components/core/console/console.cpp",
                    "components/agent/firmware_jobs.cpp")
SESSION_ENDER = "components/core/cycle/wake_cycle.cpp"


def rail_update_has_three_doors(r):
    """spec/SYSTEM.md S-7 and S-6, docs/supervisor.md: an update of the radio or of this board
    begins in one of three ways and no other - a person typed a command, the server leased this
    unit a `twinoak.fw.apply` job, or the supervisor's own golden-image rung found that the chip
    no longer holds the golden image. The third is the unit looking after itself: the task's table
    names only the first two, and *Deviations* says why the third is there. What makes it safe is
    that it can only put **the golden image** back (`Kind::kRoleRepeater`), under the daily caps
    and the battery rule, and that nothing a server sends can reach it."""
    for door, what in ((r"->start\s*\(", "RadioUpdate::start"), (r"->switchNow\s*\(", "SelfUpdate::switchNow")):
        hits = [h for h in grep(door, sources("components", "main"))
                if "update_->" in h[2] or "update->" in h[2] or "self_->" in h[2] or "self->" in h[2]]
        outside = sorted({h[0] for h in hits} - set(UPDATE_STARTERS))
        if outside:
            r.broken("%s is called outside the wake cycle, the console and the agent's jobs:" % what,
                     shown([h for h in hits if h[0] in outside]))
        elif not hits:
            r.broken("no call site of %s was found at all: the grep has stopped matching" % what)
        else:
            r.looked_at("%s: %d call sites, all in %s"
                        % (what, len(hits), ", ".join(sorted({h[0] for h in hits}))))
    r.problems(must_contain("components/agent/firmware_jobs.cpp", "kApplyType"),
               "the agent's apply job is gone:")
    # The supervisor's rung, held to the golden image: it names no candidate and no other kind.
    kinds = set(re.findall(r"update::Kind::(\w+)", without_comments(read(SUPERVISOR))))
    if kinds - {"kRoleRepeater", "kFirstInstall"}:
        r.broken("the supervisor's rung starts an update of another kind than the golden image's: "
                 "%s" % ", ".join(sorted(kinds)))
    else:
        r.looked_at("the supervisor names only %s: its rung puts the golden image back and "
                    "nothing else" % ", ".join(sorted(kinds)))
    hits = grep(r"Which::kCandidate", [SUPERVISOR])
    if hits:
        r.broken("the supervisor names the candidate slot: a server's image could reach the "
                 "ladder:", shown(hits))
    # -- and the session's own door (task p16-03) ------------------------------------------------
    hits = [h for h in grep(r"->start\s*\(", sources("components", "main"))
            if "session_->" in h[2] or "session->" in h[2]]
    outside = sorted({h[0] for h in hits} - set(SESSION_STARTERS))
    if outside:
        r.broken("ScannerSession::start is called outside the console's verb and the agent's "
                 "jobs:", shown([h for h in hits if h[0] in outside]))
    elif not hits:
        r.broken("no call site of ScannerSession::start was found at all: the grep has stopped "
                 "matching, or the console's `rak session` is gone")
    else:
        r.looked_at("ScannerSession::start: %d call site(s), all in %s"
                    % (len(hits), ", ".join(sorted({h[0] for h in hits}))))
    # The wake cycle ends sessions and never begins one: it may name resume(), not start().
    began = [h for h in grep(r"session_->start\s*\(", [SESSION_ENDER])]
    if began:
        r.broken("the wake cycle begins a session: a session is a person's or a server's choice "
                 "and never this firmware's (task p16-03, rail 6):", shown(began))
    else:
        ends = grep(r"session_->resume\s*\(", [SESSION_ENDER])
        if not ends:
            r.broken("the wake cycle no longer takes up an open session: nothing would get the "
                     "repeater back after a reset (task p16-03, rail 2)")
        else:
            r.looked_at("the wake cycle only ever ends a session (resume(), %d call site)"
                        % len(ends))
    r.problems(must_contain("components/core/update/scanner_session.cpp",
                            "Open, before the first flash"),
               "the entry that opens a session before the scanner is flashed is gone:")
    r.problems(must_exist("host_test/core/update/test_scanner_session.cpp",
                          "host_test/core/update/test_scanner_session_power_loss.cpp"),
               "the session's own tests are gone:")
    r.says("held here: four call sites for an update - the wake cycle's ask (a claimed job), a "
           "typed console command, the agent's own apply job, and the supervisor's golden-image "
           "rung, which can only put back what the store already calls golden - and two for a "
           "session, the typed verb and the agent's job, with the wake cycle able only to end one")
    return r


def rail_path_hashes(r):
    """spec/SYSTEM.md S-12's last clause (meshmaster.dk D-33): path hashes this firmware chooses
    are two bytes or more. It chooses none - the only multi-hop path it ever holds is the one the
    claim gave it, hash size and all, passed through to `PATH_SET` unchanged (§6.1), and a path it
    cannot hold becomes a flood rather than a narrower path. So the clause is the server's to keep
    and this end cannot break it; the grep is that nothing of ours writes a hash size."""
    hits = grep(r"path_mode::kHops", sources("components", "main"))
    builders = sorted({h[0] for h in hits if "=" in h[2] and "==" not in h[2] and "!=" not in h[2]})
    if builders != [MESH_CLIENT]:
        r.broken("a multi-hop path is built outside %s: %s" % (MESH_CLIENT, builders or "nowhere"),
                 shown(hits))
    else:
        r.looked_at("the one place a multi-hop path is built is %s, from the claim's own hash size"
                    % MESH_CLIENT)
    # A zero is "no path yet" (every declaration starts there and `forgetPath` goes back to it);
    # a number from one upwards would be a size this firmware chose.
    sizes = [h for h in grep(r"hash_size\s*=\s*[1-9]", sources("components", "main"))]
    if sizes:
        r.broken("a hash size is written as a number by this firmware (S-12: two bytes or more, "
                 "and this end chooses none):", shown(sizes))
    else:
        r.looked_at("no hash size is ever a literal here: every one comes from the claim, the "
                    "library or §6.3's record")
    r.problems(must_contain(LINK_MESH_TEST, "ThePathTheClaimCarriedIsTheJobsAndADirectNeighbourIsZeroHops"),
               "the test that the claim's path is what is sent is gone:")
    r.says("held here: this firmware chooses no path hash, so the clause is meshmaster.dk's D-33 "
           "to keep; what this end does is pass the claim's through or flood")
    return r


# ---- R22: an image whose main task would not fit is never built (task p11-02) ------------------

# The model, the recording it replays, and the margin the rail enforces. The margin is written
# down in one place - tools/verify.sh - and this is the only other file that names the number, so
# that lowering it quietly is a failed rail and not a quieter build.
HEAP_MODEL = "tools/heap_at_start.py"
HEAP_PROGRAMME = "tools/heap_at_start.programme"
HEAP_MIN_SPARE = "HEAP_MIN_SPARE=8192"


def rail_main_task_fits(r):
    """docs/ARCHITECTURE.md §14 and tasks/phase-11/reports/01.md: an image that cannot create its
    main task is never built here. v0.1.3 passed every check this repository had - it fitted its
    slot, its DIRAM fitted its segment, the host tests do not run ESP-IDF's start-up - and ended
    every boot in `assert failed: esp_startup_start_app app_startup.c:86`, because no heap region
    had a free block of CONFIG_ESP_MAIN_TASK_STACK_SIZE bytes left after the static initialisers.
    Like R6, this one cannot be checked from the source: it needs the built image's map, DWARF and
    sdkconfig. So tools/verify.sh's build step runs the model over every build it makes, before
    anything is copied to out/images/ or released, and this entry holds *it* to doing that."""
    r.problems(must_exist(HEAP_MODEL, HEAP_PROGRAMME, "tools/heap_programme.gdb"),
               "the model of the heap at the main task's creation is gone:")
    r.looked_at("the model is %s, replaying %s - recorded from the firmware in QEMU by "
                "tools/heap_programme.gdb" % (HEAP_MODEL, HEAP_PROGRAMME))
    # The call site, the margin and the message, in the one script that defines "verified".
    r.problems(must_contain("tools/verify.sh", "check_heap_at_start", 'check_heap_at_start "$dir"',
                            "heap_at_start.py --build-dir", "--min-spare", HEAP_MIN_SPARE,
                            "esp_startup_start_app"),
               "tools/verify.sh no longer runs the model over the build it just made, or no "
               "longer runs it at the margin task p11-01 measured:")
    r.looked_at("tools/verify.sh: the build step calls check_heap_at_start over $BUILD/fw with "
                "--min-spare %s, and fails before the images are copied anywhere"
                % HEAP_MIN_SPARE.split("=")[1])
    # And the model must still be able to refuse: its exit code is the rail, so a version of it
    # that only printed would pass the greps above and hold nothing.
    r.problems(must_contain(HEAP_MODEL, "DOES NOT FIT", "return 1", "--min-spare"),
               "%s no longer refuses a build whose main task would not fit:" % HEAP_MODEL)
    r.looked_at("%s exits 1 on DOES NOT FIT and on a margin below --min-spare" % HEAP_MODEL)
    # The board's own account of the same thing, so that the model can be held to a real start
    # (task p11-02's `heap` and the boot line; docs/bench.md §1).
    r.problems(must_contain("main/main.cpp", "g_heap_report", 'std::printf("heap: '),
               "app_main no longer prints what the heap had when it got the processor:")
    r.problems(must_exist("components/core/include/core/console/heap_report.h",
                          "host_test/core/console/test_console_heap.cpp"),
               "the console's heap seam or its tests are gone:")
    r.says("held by tools/verify.sh over the built image (the map, the DWARF and the sdkconfig of "
           "the build just made, through tools/heap_at_start.py at --min-spare 8192) - not "
           "reachable from the source alone - and read back on the board by app_main's `heap:` "
           "line and the `heap` command")
    return r


# ---- R23: nothing is signed that has not started (task p11-04) ---------------------------------

# The gate, the two places it runs, and the step it must run before. The seconds are written down
# in one place - tools/verify.sh - and this is the only other file that names the number.
BOOT_GATE = "tools/release/boot_gate.py"
RELEASE_WORKFLOW = ".github/workflows/release.yml"
BOOT_GATE_SECONDS = "BOOT_GATE_SECONDS=90"
# The call site, not the function: a verify.sh that still defines check_boot_gate and never
# calls it would pass a grep for the name (R22 learned the same lesson).
GATE_CALL_SITE = 'check_boot_gate "$RELEASE/'
GATE_CALL = "python tools/release/boot_gate.py"
SIGN_CALL = "python tools/release/sign_manifest.py"


def rail_a_release_starts(r):
    """Task p11-04: no release is signed whose factory image has not started. v0.1.3 passed
    build_release.py, sign_manifest.py and every check of spec/FIRMWARE-MANIFEST.md §5, and could
    not create its main task on any board - the one thing nothing had asked it to do was start.
    Like R6 and R22 this cannot be checked from the source: it needs the built file, booted in the
    QEMU the pinned image ships. So tools/verify.sh's release step and release.yml's publish job
    both run tools/release/boot_gate.py over the file that would be published, before anything is
    signed, and this entry holds *them* to doing it."""
    r.problems(must_exist(BOOT_GATE, RELEASE_WORKFLOW),
               "the boot gate or the release workflow is gone:")
    # The local half (S-10: local first), in the one script that defines "verified".
    r.problems(must_contain("tools/verify.sh", GATE_CALL_SITE, "boot_gate.py --factory",
                            "-factory.bin", BOOT_GATE_SECONDS),
               "tools/verify.sh no longer boots the release's factory image before it signs it:")
    r.looked_at("tools/verify.sh: the release step runs the gate over "
                "out/release/<project>-<tag>-factory.bin with the build's ELF, at most %s s"
                % BOOT_GATE_SECONDS.split("=")[1])
    # The workflow half, and - the part a grep for the call alone would miss - that it is before
    # the signature. A gate after the signature is not a gate.
    r.problems(must_contain(RELEASE_WORKFLOW, GATE_CALL, SIGN_CALL, "--factory"),
               "%s no longer boots the release before it publishes it:" % RELEASE_WORKFLOW)
    if os.path.exists(os.path.join(ROOT, RELEASE_WORKFLOW)):
        # The calls themselves, not the names: both are named in that file's own prose as well.
        workflow = read(RELEASE_WORKFLOW)
        gate_at = workflow.find(GATE_CALL)
        sign_at = workflow.find(SIGN_CALL)
        if gate_at < 0 or sign_at < 0 or gate_at > sign_at:
            r.broken("%s signs the manifest before it boots the image, or does not boot it at "
                     "all: the gate has to come first, or it is not a gate" % RELEASE_WORKFLOW, [])
        else:
            r.looked_at("%s: the boot gate is run before sign_manifest.py" % RELEASE_WORKFLOW)
    # And the gate must still be able to refuse, with its three criteria. A version of it that
    # only printed would pass every grep above and hold nothing.
    r.problems(must_contain(BOOT_GATE, "REFUSED", "reached app_main", "the banner",
                            "HEAP_LINE", "return 0 if ok else 1"),
               "%s no longer refuses an image that did not start:" % BOOT_GATE)
    r.looked_at("%s exits 1 unless the image reached app_main, printed the banner with the "
                "version being released in it and printed app_main's `heap:` line" % BOOT_GATE)
    r.problems(must_contain("tools/release/test_release.py", "TheBootGateReads", "boot_gate"),
               "the boot gate's own tests are gone:")
    r.says("held by tools/verify.sh and by .github/workflows/release.yml, each booting the "
           "factory image in the pinned image's QEMU before anything is signed - not reachable "
           "from the source alone - and by the two transcripts in tools/release/test_release.py")
    return r


# ---- the rails, in one table -------------------------------------------------------------------

# ---- R24: nothing but the room of a session asks for external memory (task p16-05) -------------

# The one file that may name ESP-IDF's external memory at all, and the one that may ask for a
# block of it. Everything else of this firmware - every `malloc`, every `new`, every task stack,
# `.data`, `.bss`, and everything the copied library allocates - stays internal, because nothing
# this board needs in order to boot, to keep its radio, to update or to reach the server may come
# to depend on a PSRAM chip answering.
PSRAM_PLATFORM = "components/platform/heap.cpp"
PSRAM_SEAM = "components/interfaces/include/interfaces/scratch.h"
PSRAM_ONE_CALLER = "components/core/update/scanner_session.cpp"
# ESP-IDF's names for external memory. `MALLOC_CAP_SPIRAM` is how a block of it is asked for;
# `esp_psram` is the component that brings it up; the two attributes put static storage there.
PSRAM_NAMES = r"MALLOC_CAP_SPIRAM|esp_psram|EXT_RAM_BSS_ATTR|EXT_RAM_NOINIT_ATTR|heap_caps_malloc_extmem_enable"
# The lines of sdkconfig.defaults that keep the configuration what the rail says it is.
PSRAM_CONFIG = (
    "CONFIG_SPIRAM_BOOT_INIT=n",            # brought up by the room and at no other moment
    "CONFIG_SPIRAM_USE_CAPS_ALLOC=y",       # malloc() stays internal
    "CONFIG_SPIRAM_IGNORE_NOTFOUND=y",      # a board with none, or the other kind, still boots
)
PSRAM_CONFIG_FORBIDDEN = (
    "CONFIG_SPIRAM_USE_MALLOC=y",
    "CONFIG_SPIRAM_ALLOW_BSS_SEG_EXTERNAL_MEMORY=y",
    "CONFIG_SPIRAM_ALLOW_NOINIT_SEG_EXTERNAL_MEMORY=y",
    "CONFIG_SPIRAM_FETCH_INSTRUCTIONS=y",
    "CONFIG_SPIRAM_RODATA=y",
)


def rail_only_the_room_is_external(r):
    """Task p16-05: the module's PSRAM has one job, the room a step of a session lays a scanner's
    lines down in, and nothing else of this firmware may ask for external memory. Three things
    hold it: ESP-IDF's names for external memory appear in one file (platform/heap.cpp, the
    implementation of the seam); `takeExternal` is called from one file (the room of a session);
    and `sdkconfig.defaults` keeps malloc() internal, keeps `.bss` and `.noinit` out of it, and
    brings none of it up at boot."""
    # -- the names: one file, and the seam that declares what it is for
    allowed = (PSRAM_PLATFORM, PSRAM_SEAM)
    hits = [h for h in grep(PSRAM_NAMES, sources("components", "main")) if h[0] not in allowed]
    r.problems(shown(hits),
               "external memory is named outside %s: the PSRAM has one job and this is not it:"
               % PSRAM_PLATFORM)
    r.looked_at("%s and %s are the only files of components/ and main/ whose code names "
                "MALLOC_CAP_SPIRAM, esp_psram or an EXT_RAM_* attribute"
                % (PSRAM_PLATFORM, PSRAM_SEAM))

    # -- the one caller: the seam declares takeExternal, the room of a session calls it
    callers = sorted({h[0] for h in grep(r"takeExternal", sources("components", "main"))})
    expected = sorted({PSRAM_SEAM, PSRAM_PLATFORM, PSRAM_ONE_CALLER,
                       "components/platform/include/platform/heap.h"})
    if callers != expected:
        r.broken("takeExternal() is named by other files than the seam, its implementation and "
                 "the room of a session:", ["found: " + ", ".join(callers)])
    r.looked_at("takeExternal() is declared in %s, implemented in %s and called from %s - the "
                "room of a session, through takeStepRoom()" % (PSRAM_SEAM, PSRAM_PLATFORM,
                                                               PSRAM_ONE_CALLER))

    # -- the configuration
    r.problems(must_contain("sdkconfig.defaults", *PSRAM_CONFIG),
               "sdkconfig.defaults no longer keeps the PSRAM to the one job:")
    config = read("sdkconfig.defaults")
    bad = ["sdkconfig.defaults sets %s" % line for line in PSRAM_CONFIG_FORBIDDEN
           if any(l.strip() == line for l in config.splitlines())]
    r.problems(bad, "sdkconfig.defaults would put something other than the room in the PSRAM:")
    r.looked_at("sdkconfig.defaults: BOOT_INIT off, CAPS_ALLOC (malloc() internal), "
                "IGNORE_NOTFOUND on, and no .bss, .noinit, instructions or rodata in it")

    # -- and the tests that hold what a grep cannot: the pattern, the fall-back, the three states
    r.problems(must_exist("host_test/core/update/test_scanner_session_room.cpp"),
               "the tests of the room and its pattern are gone:")
    r.problems(must_contain("host_test/core/update/test_scanner_session_room.cpp",
                            "externalHasADeadAddressLine", "externalWillNotComeUp",
                            "kStepBytesExternal", "noExternal"),
               "the tests no longer script an external memory that is absent, that will not come "
               "up and that does not hold what is written to it:")
    r.says("the PSRAM is named in %s alone, asked for by %s alone, and the four states of a board "
           "- none, asleep, up, failed - are held by "
           "host_test/core/update/test_scanner_session_room.cpp" % (PSRAM_PLATFORM,
                                                                    PSRAM_ONE_CALLER))
    return r


# ---- R25: nothing reaches the server between a step's command and its end (task p18-03) --------

# The three methods of components/agent/firmware_jobs.cpp that reach meshmaster.dk while a session
# of the radio as a scanner is running. Each must ask `quietInAStep()` before it calls anything,
# and `quietInAStep()` must ask the **machine** - not a flag this end cached - because a step's
# lines are handed over from inside step() and a cached flag would still say *in a step* at the one
# moment they are meant to go out.
#
# Why a grep and not only the tests: the tests of task p18-03 hold the behaviour, and a grep cannot
# follow control flow. What it can do is refuse the one change that would bring 21 November back -
# a guard taken out of one of the three - and that is a shape that does not cry wolf, because the
# three are named here and a fourth way to the server during a session would be a new method.
SESSION_SERVER_CALLERS = "components/agent/firmware_jobs.cpp"
SESSION_QUIET_GUARD = "quietInAStep()"
SESSION_QUIET_METHODS = ("void FirmwareJobs::extendLease(",
                         "void FirmwareJobs::postApplyProgress(",
                         "std::size_t FirmwareJobs::postSomeLines(")


def body_after(text, signature):
    """The body of the function whose definition begins with `signature`, to its closing brace at
    column 0. Empty when the signature is not there."""
    at = text.find(signature)
    if at < 0:
        return ""
    open_brace = text.find("{", at)
    if open_brace < 0:
        return ""
    end = text.find("\n}", open_brace)
    return text[open_brace:end if end > 0 else len(text)]


def rail_quiet_in_a_step(r):
    """Task p18-03: from the moment a step's command is said until the step has ended, nothing of
    this end goes to meshmaster.dk - no progress post, no lease, no lines. On 21 November the unit
    at Bellevue lost nine of the sixteen lines of one `hist` step to a progress call that fell on
    the wrong side of the command, and the loop that made it was doing nothing wrong at the time.
    So the rule is held in two places: the loop's shape (the lease and the progress post are both
    outside a step now) and a guard at each of the three methods that can reach the server while a
    session runs, which refuses the call and counts it rather than making it."""
    text = read(SESSION_SERVER_CALLERS)
    missing = []
    for signature in SESSION_QUIET_METHODS:
        body = body_after(text, signature)
        if not body:
            missing.append("%s is no longer in %s" % (signature, SESSION_SERVER_CALLERS))
        elif SESSION_QUIET_GUARD not in body:
            missing.append("%s does not ask %s" % (signature, SESSION_QUIET_GUARD))
    r.problems(missing, "a call to the server during a session is no longer guarded:")
    r.looked_at("the three methods that reach the server while a session runs each ask %s: %s"
                % (SESSION_QUIET_GUARD, ", ".join(s.split("::")[-1] for s in SESSION_QUIET_METHODS)))

    # The guard asks the machine, and the machine's answer is the one definition of the moment.
    guard = body_after(text, "bool FirmwareJobs::quietInAStep(")
    if "parts_.session" not in guard or "listening()" not in guard:
        r.broken("quietInAStep() no longer asks the session machine whether it is listening:",
                 ["a flag cached by the loop would still say *in a step* when a step's lines are "
                  "handed over, which happens from inside step()"])
    r.problems(must_contain("components/core/include/core/update/scanner_session.h",
                            "bool listening() const", "stepPending()"),
               "the machine no longer answers whether a step is being listened to:")
    r.looked_at("quietInAStep() reads parts_.session->listening(), which is the machine's own "
                "answer and not a copy")

    # And the tests: the fixture's hook, which fails any case in which a request of the API
    # arrives while the machine is listening, and the case of 21 November itself.
    r.problems(must_exist("host_test/agent/session_job.h",
                          "host_test/agent/test_a_step_is_listened_to.cpp",
                          "host_test/core/update/test_a_step_is_listened_to.cpp"),
               "the tests of task p18-03 are gone:")
    r.problems(must_contain("host_test/agent/session_job.h", "watchForCallsInAStep",
                            "listening()", "a call to the server between a step's command"),
               "the fixture no longer watches every call of the API:")
    r.problems(must_contain("host_test/agent/test_a_step_is_listened_to.cpp",
                            "calls_in_step == 0", "seq unbroken"),
               "the case of 21 November no longer holds it:")
    r.says("the three ways to the server during a session each ask the machine first, and every "
           "case that runs a step fails on a request that arrives inside one")
    return r


# ---- R26: no call into the modem library outside the one door (task p24-01) --------------------

# On 27 December a dial the library gave up on at its own 30 s was answered by the modem a moment
# later, the late answer finished a command that had no caller, and every call into the library
# after it waited for ever - the take-down among them, so the unit never slept. The rule that came
# of it (a call that was not answered is the last of its boot) is logic in core/uplink/modem_calls
# and is held by tests; what a test cannot hold is that **every** call goes through it. That is
# this rail: a `WalterModem::name(` in the firmware is inside the argument of the door's `ask(` or
# `askWithout(`, in components/modem and nowhere else, and the name the door is given is the name
# of the call.
MODEM_DOOR = "components/modem/include/modem/walter_door.h"
MODEM_DOOR_CALLERS = "components/modem/"
MODEM_CALL = re.compile(r"\bWalterModem::(\w+)\s*\(")
MODEM_DOOR_WORDS = ("ask", "askWithout")


def enclosing_door(text, at):
    """The name handed to the door whose argument list the position `at` is inside, or None.
    Walks back over the parentheses that are still open at `at`."""
    depth = 0
    i = at - 1
    while i >= 0:
        c = text[i]
        if c == ")":
            depth += 1
        elif c == "(":
            if depth > 0:
                depth -= 1
            else:
                word = re.search(r"(\w+)\s*$", text[:i])
                if word and word.group(1) in MODEM_DOOR_WORDS:
                    name = re.match(r'\s*"(\w+)"', text[i + 1:])
                    return name.group(1) if name else ""
        i -= 1
    return None


def rail_one_door_to_the_modem(r):
    """Task p24-01: every call into the modem library is made through modem::WalterDoor, which
    knows the call's name, reads how it ended, and makes none once one was not answered."""
    outside = []
    misnamed = []
    through = 0
    for path in sources("components", "main"):
        if path == MODEM_DOOR:
            continue
        text = without_comments(read(path))
        for hit in MODEM_CALL.finditer(text):
            line = text.count("\n", 0, hit.start()) + 1
            where = "%s:%d: WalterModem::%s(" % (path, line, hit.group(1))
            if not path.startswith(MODEM_DOOR_CALLERS):
                outside.append(where + " - outside components/modem")
                continue
            name = enclosing_door(text, hit.start())
            if name is None:
                outside.append(where + " - not inside the door's ask() or askWithout()")
            elif name != hit.group(1):
                misnamed.append(where + " - the door was told it is %r" % name)
            else:
                through += 1
    r.problems(outside, "a call into the modem library is written outside the door:")
    r.problems(misnamed, "the door is given a name that is not the call's:")
    if through == 0:
        r.broken("no call into the modem library was found at all: the rail is looking at nothing")
    r.looked_at("%d calls of WalterModem:: in components/modem, each inside the argument of the "
                "door's ask() or askWithout() and each named for what it calls; none anywhere "
                "else in components/ or main/" % through)

    # The door itself: it hands the response, reads the library's time-out, and asks the rule.
    r.problems(must_contain(MODEM_DOOR, "kLibraryStateTimeout", "calls_.begin(", "calls_.end(") +
               must_contain("components/modem/walter_uplink.cpp",
                            "WALTER_MODEM_STATE_TIMEOUT) == modem::kLibraryStateTimeout"),
               "the door no longer reads how a call ended:")
    r.problems(must_contain("components/core/uplink/modem_calls.cpp", "pulseOnce()"),
               "the rule no longer resets the modem by its line:")
    r.problems(must_exist("host_test/core/uplink/test_modem_calls.cpp",
                          "host_test/core/cycle/test_a_call_that_timed_out.cpp"),
               "the tests of task p24-01 are gone:")
    r.says("every call into the modem library goes through the one door, and a call that was not "
           "answered is the last of its boot (host_test/core/cycle/test_a_call_that_timed_out.cpp)")
    return r


# ---- R27: a stall is armed at the console and by nothing else (task p24-05) --------------------

# `stall modem`, `stall main` and `stall all` are faults on purpose in the firmware that ships: a
# modem call that does not return, a main task that blocks, and the second task stood down so that
# only the chip's watchdog is left. They exist so that the three layers of phase 24 can be seen to
# work on a board, and they are safe to ship only while **nothing but a person at a cable reaches
# them** - no job type, no answer of the server's, no setting, no line over the radio's link. That
# sentence has two halves and this rail holds both: each of the stall's own doors is written in
# the files named here and in no other, and the console that arms one is fed by the USB port in
# main/ and by nothing else.
STALL_SOURCE = "components/core/cycle/stall.cpp"
STALL_HEADER = "components/core/include/core/cycle/stall.h"
CONSOLE_SOURCE = "components/core/console/console.cpp"
CONSOLE_HEADER = "components/core/include/core/console/console.h"
# A word of the stall's, and the only files whose code may hold it.
STALL_DOORS = (
    (r"\barmAtTheConsole\s*\(", (STALL_HEADER, STALL_SOURCE, CONSOLE_SOURCE)),
    (r"\barmStall\s*\(", ("components/core/include/core/cycle/wake_progress.h",
                          "components/core/cycle/wake_progress.cpp", STALL_SOURCE)),
    (r"\bstandTheSecondAskerDown\s*\(", ("components/core/include/core/cycle/wake_guard.h",
                                         STALL_SOURCE)),
    (r"\bstandDown\s*\(", ("components/core/include/core/cycle/wake_watch.h",
                           "components/core/include/core/cycle/wake_guard.h")),
    (r"\bstallWith\s*\(", ("components/core/include/core/uplink/modem_calls.h", "main/main.cpp")),
    (r"\bVerb::kStall\b", ("components/core/console/parser.cpp", CONSOLE_SOURCE)),
)
# Everything of this firmware that hears from somewhere else - the server, the mesh, the radio's
# link, the settings - and the machines they drive. None of it may name the stall at all.
STALL_NOT_HERE = ("components/agent", "components/core/link", "components/core/net",
                  "components/core/settings", "components/core/update", "components/core/supervisor",
                  "components/core/image", "components/core/provision", "components/core/health",
                  "components/modem", "components/platform")
STALL_WORD = re.compile(r"\bStall(Kind)?\b|\bstall\s*\(\)|\barmStall\b|\barmAtTheConsole\b|\bkStall\b")
# A line handed to a console: `runLine(` and a `feed(` on something called a console.
CONSOLE_FED = re.compile(r"\brunLine\s*\(|\bconsole\w*\s*(\.|->)\s*feed\s*\(")


def rail_a_stall_is_armed_at_the_console(r):
    """Task p24-05: the bench's stalls are armed by the console's `stall` command and by nothing
    else, and the console is fed by the USB port and by nothing else."""
    ours = sources("components", "main")
    code = dict((path, without_comments(read(path))) for path in ours)

    # 1. Each door of the stall, in its own files only - and really there.
    elsewhere = []
    for pattern, allowed in STALL_DOORS:
        rx = re.compile(pattern)
        seen = set()
        for path in ours:
            for hit in rx.finditer(code[path]):
                seen.add(path)
                if path not in allowed:
                    line = code[path].count("\n", 0, hit.start()) + 1
                    elsewhere.append("%s:%d: %s" % (path, line, hit.group(0).strip()))
        for path in allowed:
            if path not in seen:
                r.broken("%s no longer holds %s: the rail is looking at nothing" % (path, pattern))
    r.problems(elsewhere, "a door of the stall is written outside the files it belongs to:")

    # 2. One call arms, and it is the console's.
    arms = len(re.findall(r"\barmAtTheConsole\s*\(", code[CONSOLE_SOURCE]))
    if arms != 1:
        r.broken("%s calls armAtTheConsole( %d times; the `stall` command is the one caller"
                 % (CONSOLE_SOURCE, arms))

    # 3. Nothing that hears from outside names the stall.
    named = []
    for path in ours:
        if not any(path.startswith(d + "/") for d in STALL_NOT_HERE):
            continue
        for hit in STALL_WORD.finditer(code[path]):
            line = code[path].count("\n", 0, hit.start()) + 1
            named.append("%s:%d: %s" % (path, line, hit.group(0)))
    r.problems(named, "the stall is named where a job, the server, the link or a setting is heard:")

    # 4. The console is handed a line by the USB loop in main/ and by nothing else.
    fed = []
    usb = 0
    for path in ours:
        if path in (CONSOLE_SOURCE, CONSOLE_HEADER):
            continue
        for hit in CONSOLE_FED.finditer(code[path]):
            line = code[path].count("\n", 0, hit.start()) + 1
            if path == "main/main.cpp" and "feed" in hit.group(0):
                usb += 1
                continue
            fed.append("%s:%d: %s" % (path, line, hit.group(0)))
    r.problems(fed, "something other than the USB port hands the console a line:")
    if usb != 1:
        r.broken("main/main.cpp feeds the console from %d places; the USB loop is the one" % usb)
    r.problems(must_contain("main/main.cpp", "g_usb.readByte(100)", "console.feed(static_cast<char>(c))"),
               "main/ no longer feeds the console from the USB port:")

    r.problems(must_exist("host_test/core/cycle/test_stall.cpp"), "the tests of task p24-05 are gone:")
    r.looked_at("%d doors of the stall, each in its own files; one armAtTheConsole( in the console; "
                "no word of it under %d directories that hear from outside; the console fed from "
                "main/'s USB loop alone" % (len(STALL_DOORS), len(STALL_NOT_HERE)))
    r.says("a stall is armed by a person at the console and by nothing else "
           "(host_test/core/cycle/test_stall.cpp)")
    return r


# ---- R28: the modem library built is the registry's at the pin, and one patch (task p26-01) ----

# Until 31 December 2026 the modem library was compiled exactly as the registry has it, and what
# held that was the component manager and the hash in dependencies.lock. Since task p26-01 one
# file of it is compiled from a patched copy - two changes in its receive parser, without which a
# receive of 100, 220, 340 ... bytes lost its OK on a board - and "a patched library" is the kind
# of thing that quietly becomes "our own library". This rail is what keeps it one patch: the
# check that every other byte is the registry's runs before anything is compiled, the check that
# the build compiled the patched file runs after, the patch is exchanged in one place, and the
# test that needs the patch is still held to failing without it.
MODEM_PATCH_TOOL = "tools/modem_patch.py"
MODEM_PATCH_CMAKE = "tools/cmake/patched_walter_modem.cmake"
MODEM_PATCH_DIR = "components/modem/patches"
MODEM_LIBRARY_TESTS = "host_test/modem-library"
# A function of the library's receive parser, defined: what a second copy of it would contain.
MODEM_PARSER_DEFINED = re.compile(r"\bWalterModem::_(parseRxData|expectingPayload|checkPayloadComplete)\s*\(")


def rail_the_modem_library_is_the_pin_and_one_patch(r):
    """Task p26-01, docs/upstream.md: `dptechnics/walter-modem` is fetched at the pin and never
    edited where it lands; `src/WalterModem.cpp` alone is compiled from a copy with
    components/modem/patches/ applied; what is built is upstream's version and that patch and
    nothing else, checked over the library's files before the build and over the build after."""
    # The patch, its pin and the library's notice, in one directory for one version.
    base = os.path.join(ROOT, MODEM_PATCH_DIR)
    versions = sorted(d for d in os.listdir(base) if os.path.isdir(os.path.join(base, d))) \
        if os.path.isdir(base) else []
    if len(versions) != 1:
        r.broken("%s holds %d directories; one version of the library is patched, by one directory"
                 % (MODEM_PATCH_DIR, len(versions)))
        return r
    here = "%s/%s" % (MODEM_PATCH_DIR, versions[0])
    names = sorted(os.listdir(os.path.join(ROOT, here)))
    patches = [n for n in names if n.endswith(".patch")]
    r.problems(must_exist(here + "/PIN", here + "/LICENSE", here + "/README.md"),
               "the patch's pin, the library's notice or the page that explains both is gone:")
    if len(patches) != 1:
        r.broken("%s holds %d patches (%s); the task's is one, and a second is a decision, not an "
                 "addition" % (here, len(patches), ", ".join(patches) or "none"))
    extra = [n for n in names if n not in ("PIN", "LICENSE", "README.md") and not n.endswith(".patch")]
    r.problems(["%s/%s" % (here, n) for n in extra],
               "something other than the patch, its pin, the notice and the page is beside them:")
    r.looked_at("%s: %s, PIN, LICENSE, README.md" % (here, ", ".join(patches)))

    # The pin is still exact, in the component's manifest; the tool holds the lock to it.
    r.problems(must_contain("components/modem/idf_component.yml", 'version: "==%s"'
                            % versions[0].replace("walter-modem-", "")),
               "components/modem/idf_component.yml no longer pins the version the patch is for:")

    # The tool can refuse, and is run on both sides of the build by the script that defines
    # "verified" - the call sites, not the functions' names (R22 learned that).
    r.problems(must_contain(MODEM_PATCH_TOOL, "def cmd_check", "def cmd_built", "def cmd_apply",
                            "component_hash", "sha256_upstream", "sha256_patched", "return 1",
                            "No offset, no fuzz"),
               "%s no longer checks the library, the build or the patch's fit:" % MODEM_PATCH_TOOL)
    r.problems(must_contain("tools/verify.sh", "python tools/modem_patch.py check",
                            "check_modem_library || return 1",
                            'python tools/modem_patch.py built --build-dir "$dir"',
                            'check_modem_library_built "$dir" || return 1'),
               "tools/verify.sh no longer checks the modem library before the build, or the build "
               "after it:")
    r.looked_at("tools/verify.sh: modem_patch.py check in the deps step, modem_patch.py built "
                "over $BUILD/fw in the build step")

    # One place exchanges the source, and it is included by the project.
    r.problems(must_contain(MODEM_PATCH_CMAKE, "modem_patch.py apply", "PROPERTY SOURCES",
                            "src/WalterModem.cpp", "FATAL_ERROR"),
               "%s no longer exchanges the one source, or no longer stops when it cannot:"
               % MODEM_PATCH_CMAKE)
    r.problems(must_contain("CMakeLists.txt", "tools/cmake/patched_walter_modem.cmake"),
               "the project no longer includes the file that puts the patch in the build:")
    elsewhere = [(p, n, line) for p, n, line in
                 grep(r"modem_patch\.py\s+apply|patched_walter_modem", ["CMakeLists.txt",
                      "components/modem/CMakeLists.txt", "main/CMakeLists.txt"], code_only=True)
                 if p != "CMakeLists.txt"]
    r.problems(shown(elsewhere), "the patch is applied from a second place:")

    # The host test runs the library's own lines, from the file the firmware compiles, and is
    # still held to failing on the file as the registry has it.
    r.problems(must_exist(MODEM_LIBRARY_TESTS + "/lift.py", MODEM_LIBRARY_TESTS + "/library.cpp",
                          MODEM_LIBRARY_TESTS + "/library_stand_in.h",
                          MODEM_LIBRARY_TESTS + "/test_the_parser_keeps_the_ok.cpp"),
               "the host test of the library's parser is gone:")
    r.problems(must_contain("host_test/CMakeLists.txt", "tools/modem_patch.py apply",
                            "${MODEM_LIBRARY}/lift.py",
                            "add_test(NAME modem_library COMMAND modem_library_tests",
                            "modem_library_as_upstream_has_it PROPERTIES WILL_FAIL TRUE"),
               "the host build no longer tests the patched file, or no longer holds the same "
               "cases to failing on upstream's:")
    r.problems(must_contain(MODEM_LIBRARY_TESTS + "/test_the_parser_keeps_the_ok.cpp",
                            "the record of 31 December", "a read of every length from 1 to 1500",
                            "one forced cut at every position", "cuts by a seeded generator",
                            "A_READ_IN_THE_BOARDS_RHYTHM(220)", "NOT HELD by 1.5.0"),
               "the parser's test no longer holds what task p26-01 wrote it for:")
    # No second copy of the parser: its functions are defined in the library and nowhere here.
    copies = []
    for path in sources("components", "main", "host_test"):
        text = without_comments(read(path))
        for hit in MODEM_PARSER_DEFINED.finditer(text):
            line = text.count("\n", 0, hit.start()) + 1
            if path == MODEM_LIBRARY_TESTS + "/library.cpp" and "::_parseRxData(incoming" in text.splitlines()[line - 1]:
                continue  # the one call of it, in the test's own hands
            copies.append("%s:%d: WalterModem::_%s(" % (path, line, hit.group(1)))
    r.problems(copies, "the library's receive parser is written down in this repository:")
    r.looked_at("no definition of the library's parser under components/, main/ or host_test/; "
                "the test lifts it from the build's own file")
    r.says("held by tools/verify.sh over the library's files before the build (every file against "
           "the component hash in dependencies.lock, the one file before and after the patch) and "
           "over the build after it (compile_commands.json) - not reachable from the source alone "
           "- and by ctest's modem_library and modem_library_as_upstream_has_it")
    return r


RAILS = [
    ("R1", "nRESET is never output-high", rail_reset_never_high),
    ("R2", "radio-facing pins are inputs before KILL; two resets a second apart", rail_kill_and_spacing),
    ("R3", "no ERASEALL, no ERASEUICR, no write to UICR - outside regs.h and the one door", rail_no_chip_erase),
    ("R3b", "the door has two callers: a typed console command and the one job twinoak.fw.provision", rail_one_door),
    ("R4", "the flasher writes only inside the region and the settings page", rail_flash_region),
    ("R5", "nothing reaches the store or a radio without the six checks", rail_six_checks),
    ("R6", "a normal build trusts no test key and has no signing code", rail_no_test_key),
    ("R7", "TLS is always verified; no http://", rail_tls_verified),
    ("R8", "no secret, token, PIN, IMEI or ICCID is written down", rail_no_secrets),
    ("R9", "nothing the mesh or a scanner said is logged as text", rail_nothing_the_mesh_said),
    ("R10", "never both updates in one wake, never on an unconfirmed image", rail_one_update),
    ("R11", "the supervisor's daily caps", rail_daily_caps),
    ("R12", "core/ includes nothing of ESP-IDF or the modem library", rail_core_is_portable),
    ("R13", "spec/ is the copy it claims to be", rail_spec_is_a_copy),
    ("R14", "no mesh request is sent outside the agent, and none in a wake without one", rail_no_mesh_request),
    ("R15", "a password is in RAM for the exchange and nowhere else", rail_password_in_ram),
    ("R16", "one packet per command: client_tx is the runner's sends", rail_one_packet_per_command),
    ("R17", "the token is printed by nothing and goes to one host, in one header", rail_token_one_host),
    ("R18", "the server never chooses an image and never decides one is good", rail_server_chooses_nothing),
    ("R19", "no job a finished wake claimed is left leased", rail_no_job_left_leased),
    ("R20", "an update starts by a claimed job, a typed command or the golden-image rung; a session by a command or a job, and is ended by the next wake", rail_update_has_three_doors),
    ("R21", "a path hash is the claim's; this firmware chooses none (S-12)", rail_path_hashes),
    ("R22", "an image whose main task would not fit is never built", rail_main_task_fits),
    ("R23", "nothing is signed that has not started in QEMU", rail_a_release_starts),
    ("R24", "nothing but the room of a session asks for external memory",
     rail_only_the_room_is_external),
    ("R25", "nothing reaches the server between a step's command and its end", rail_quiet_in_a_step),
    ("R26", "no call into the modem library outside the one door", rail_one_door_to_the_modem),
    ("R27", "a stall is armed at the console and by nothing else", rail_a_stall_is_armed_at_the_console),
    ("R28", "the modem library built is the registry's at the pin, and one patch",
     rail_the_modem_library_is_the_pin_and_one_patch),
]


# ---- the bench's own table ----------------------------------------------------------------------

# The two phrases the tasks used for a number that only a bench can set. A section header
# containing one makes every constant under it, up to the next header, a bench constant; so does a
# comment block immediately above one constant.
BENCH_PHRASES = ("TO BE SET ON THE BENCH", "PLACEHOLDER")
SECTION = re.compile(r"^\s*//\s*--+\s*(.*?)\s*--+\s*$")
CONSTANT = re.compile(r"^\s*(?:inline\s+)?constexpr\s+[\w:<>, ]+?\s(k\w+)\s*(?:=|\{)")
COMMENT_LINE = re.compile(r"^\s*//")
BENCH_TABLE = "docs/bench.md"
# Where a bench phrase is about something that is not a constant of this kind.
BENCH_PHRASE_EXEMPT = {
    "components/core/link/codec/cobs.cpp",          # "a placeholder: the next block's code byte"
    "components/core/include/core/console/commands.h",  # "the words alone, no placeholder"
    "components/core/console/commands.cpp",         # the help text of `power`
    "components/core/console/console.cpp",          # the line `power` prints
}


def says_bench(text):
    return any(p.lower() in text.lower() for p in BENCH_PHRASES)


def file_header(lines):
    """The comment block at the very top of a file, before the first #pragma or #include."""
    block = []
    for line in lines:
        if COMMENT_LINE.match(line) or not line.strip():
            block.append(line)
            continue
        if line.lstrip().startswith("#"):
            break
        break
    return "\n".join(block)


def bench_constants():
    """Every named constant any task marked as one for the bench, with its file and its value.

    Three ways a constant is marked, strongest first, because that is how the tasks wrote them:
    the **file's** own header says every number in it is a placeholder (core/power/interval_policy.h
    does, in those words); a **section** header says so (`// -- the numbers ... TO BE SET ON THE
    BENCH --`), and then every constant until the next section header is one; or the **comment
    block** above a constant says so, and it carries until another comment block replaces it - so
    a sentence about three thresholds marks all three, and one about a struct marks the constant
    declared after it (core/board/radio_pins.h's kKillTiming).
    """
    found = []
    for path in sources("components"):
        if path in BENCH_PHRASE_EXEMPT:
            continue
        lines = read(path).splitlines()
        whole_file = says_bench(file_header(lines))
        section_is_bench = False
        block = []
        in_block = False
        i = 0
        while i < len(lines):
            line = lines[i]
            section = SECTION.match(line)
            if section:
                # The header, and the paragraph of comment under it: the tasks wrote the sentence
                # either on the dashes or in the lines below them.
                intro = [section.group(1)]
                j = i + 1
                while j < len(lines) and (COMMENT_LINE.match(lines[j]) or not lines[j].strip()):
                    intro.append(lines[j])
                    j += 1
                section_is_bench = says_bench("\n".join(intro))
                block = []
                in_block = False
                i += 1
                continue
            if COMMENT_LINE.match(line):
                if not in_block:
                    block = []
                    in_block = True
                block.append(line)
                i += 1
                continue
            in_block = False
            constant = CONSTANT.match(line)
            if constant:
                marked = whole_file or section_is_bench or says_bench("\n".join(block))
                if marked:
                    body = re.sub(r"//.*$", "", line)
                    value = body.split("=", 1)[1] if "=" in body else body.split("{", 1)[1].split("}")[0]
                    found.append((constant.group(1), path, value.strip().rstrip(";").strip()))
            i += 1
    return found


def check_bench_table(r):
    """Every bench constant has a row in docs/bench.md's *What to bring back* (the task's fourth
    acceptance criterion: a grep for the phrase the tasks used finds nothing that is not in it)."""
    constants = bench_constants()
    if not constants:
        return r.broken("no bench constant was found at all: the extraction is broken")
    if not os.path.exists(os.path.join(ROOT, BENCH_TABLE)):
        return r.broken("%s is missing" % BENCH_TABLE)
    table = read(BENCH_TABLE)
    heading = "## What to bring back"
    if heading not in table:
        return r.broken("%s has no *%s* section" % (BENCH_TABLE, heading.strip("# ")))
    section = table.split(heading, 1)[1]
    missing = sorted({name for name, _p, _v in constants if ("`%s`" % name) not in section})
    if missing:
        r.broken("%d of %d bench constants have no row in %s's *What to bring back*:"
                 % (len(missing), len(constants), BENCH_TABLE),
                 ["%s (%s)" % (name, path) for name, path, _v in constants if name in missing][:12])
    else:
        r.looked_at("%d bench constants, every one with a row" % len(constants))
    # The other direction: a row for a constant that no longer exists is a table that lies.
    named = set(re.findall(r"`(k[A-Za-z0-9_]+)`", section))
    known = {name for name, _p, _v in constants}
    stale = sorted(named - known)
    if stale:
        r.broken("the table names constants that are not marked for the bench in the source:",
                 stale[:12])
    return r


# ---- A: the copied agent core keeps its own boundary, and the copy is a copy ------------------

AGENT_CORE = "components/agent-core"
AGENT_CORE_HOST = "host_test/agent-core"

# What a file of the library may include, as an allow list and not a deny list, which is how
# upstream's own test/test_library states it: a header of Arduino's, the ESP-IDF's, FreeRTOS's or
# MeshCore's that nobody thought to forbid is forbidden anyway. The deny list is kept beside it so
# that a failure says which rule was broken rather than merely that a name was unexpected.
AGENT_CORE_FORBIDDEN_HEADERS = (
    ("Arduino.h", "Arduino"), ("Stream.h", "Arduino"), ("Print.h", "Arduino"),
    ("SPIFFS.h", "Arduino"), ("Preferences.h", "NVS (Preferences)"),
    ("HTTPClient.h", "the Arduino HTTP client"), ("WiFiClientSecure.h", "the Arduino TLS client"),
    ("MeshCore.h", "MeshCore"), ("Mesh.h", "MeshCore"),
)
AGENT_CORE_FORBIDDEN_PREFIXES = (
    ("esp_", "the ESP-IDF"), ("freertos/", "FreeRTOS"), ("helpers/", "MeshCore"),
)
# Names of the board that may not appear in the library's code (comments stripped: a comment may
# name one to say what the library's own constant stands for). MeshCore's three buffer constants
# are here because the library has constants of its own for them (docs/library.md §3.1).
AGENT_CORE_FORBIDDEN_NAMES = (
    "Serial", "ESP.", "esp_", "freertos", "MAX_PACKET_PAYLOAD", "MAX_PATH_SIZE", "PUB_KEY_SIZE",
    "delay(",
)

# Every way of not verifying a certificate, as upstream's test_tls_policy writes them - split so
# that a grep of this tree for one of them finds only the file that forbids it.
TLS_BYPASSES = (
    "set" + "Insecure", "INSE" + "CURE", "verify" + "=false", "VERIFY" + "_NONE",
    "VERIFY" + "_OPTIONAL", "skip_cert_" + "common_name_check", "setFinger" + "print",
    "setCACert(" + "NULL", "setCACert(" + "nullptr", "esp_tls_" + "insecure",
)
# A store or a file system: the library reads no setting and writes no file, and a password that
# passed through it must have nowhere to land (docs/library.md §8, upstream's
# Credential.NoModuleThePasswordPassesThroughNamesTheStoreOrAFileSystem).
STORAGE_APIS = ("nvs_", "Preferences", "fopen(", "ofstream", "SPIFFS", "LittleFS", "FatFs")


def is_standard_header(name):
    """A C++ standard header: no dot and no slash. Every header of a platform has one or the
    other, which makes this exact enough (upstream's test_library says the same)."""
    return "." not in name and "/" not in name


def rail_agent_core(r):
    """docs/ARCHITECTURE.md §13 and docs/upstream.md: the agent core is another repository's
    library at one commit, copied and never edited here. It keeps its own boundary - nothing of
    Arduino, the ESP-IDF, WiFi, NVS or MeshCore, and nothing but <agent/...>, ArduinoJson and the
    standard library - it skips no certificate verification and it names no store; and the copy is
    held to its manifests by tools/sync-agent-core.ps1 -Verify, which tools/verify.ps1 runs."""
    if not os.path.isdir(os.path.join(ROOT, AGENT_CORE)):
        return r.broken("%s is not there: the agent core has not been copied "
                        "(tools/sync-agent-core.ps1 -Ref <tag>)" % AGENT_CORE)
    files = copied_sources(AGENT_CORE)

    # -- the boundary, as an allow list
    bad = []
    for path in files:
        for number, line in enumerate(read(path).splitlines(), 1):
            m = INCLUDE.match(line)
            if not m:
                continue
            name = m.group(1)
            rule = None
            for header, why in AGENT_CORE_FORBIDDEN_HEADERS:
                if name == header:
                    rule = why
            for prefix, why in AGENT_CORE_FORBIDDEN_PREFIXES:
                if name.startswith(prefix):
                    rule = why
            if "WiFi" in name or "MeshCore" in name:
                rule = "WiFi" if "WiFi" in name else "MeshCore"
            if rule is not None:
                bad.append((path, number, "%s - that is %s" % (line.strip(), rule)))
                continue
            allowed = name.startswith("agent/") or name == "ArduinoJson.h" or is_standard_header(name)
            if not allowed:
                bad.append((path, number, "%s - neither <agent/...>, nor ArduinoJson, nor the "
                                          "standard library" % line.strip()))
    if bad:
        r.broken("the agent core includes something that is not its own:", shown(bad))
    else:
        r.looked_at("%d files under %s, every include <agent/...>, ArduinoJson or the standard "
                    "library" % (len(files), AGENT_CORE))

    # Inside the library a header is reached as <agent/X.h> too, so that a consumer's include path
    # is the only one that has to be right.
    quoted = [h for h in grep(r'#\s*include\s*"', files, code_only=False)]
    if quoted:
        r.broken("the agent core includes a header with quotes:", shown(quoted))
    else:
        r.looked_at("no quoted include inside the library")

    # -- the names of the board
    named = []
    for path in files:
        code = without_comments(read(path))
        for name in AGENT_CORE_FORBIDDEN_NAMES:
            if name in code:
                named.append((path, 0, "names %s" % name))
    if named:
        r.broken("the agent core names something of the board:", shown(named))
    else:
        r.looked_at("none of %d forbidden names of the board in the library's code"
                    % len(AGENT_CORE_FORBIDDEN_NAMES))

    # -- TLS, over the library and the copied test support alike
    copied = files + copied_sources(AGENT_CORE_HOST)
    bypasses = []
    for pattern in TLS_BYPASSES:
        bypasses.extend(grep(re.escape(pattern), copied, code_only=False))
    if bypasses:
        r.broken("a way of skipping certificate verification in the copied trees:", shown(bypasses))
    else:
        r.looked_at("%d copied files, none of the %d ways of skipping certificate verification"
                    % (len(copied), len(TLS_BYPASSES)))

    # -- a store or a file system the library could leave a password in
    storage = []
    for api in STORAGE_APIS:
        storage.extend(grep(re.escape(api), files))
    if storage:
        r.broken("the agent core names a store or a file system (a password passes through it):",
                 shown(storage))
    else:
        r.looked_at("the library names no store and no file system")

    # -- the copy is a copy, and something checks that it is
    r.problems(must_exist("tools/sync-agent-core.ps1",
                          AGENT_CORE + "/MANIFEST.txt",
                          AGENT_CORE_HOST + "/MANIFEST.txt",
                          AGENT_CORE + "/CMakeLists.txt",
                          AGENT_CORE + "/idf_component.yml"),
               "the copy or its copier is gone:")
    r.problems(must_contain("tools/verify.ps1", "sync-agent-core.ps1", "-Verify"),
               "tools/verify.ps1 no longer holds the copy against its manifests:")
    r.problems(must_contain("host_test/rails/test_rail_agent_core.cpp",
                            "the agent core's commit is in two places"),
               "the test that holds the two manifests' commits equal is gone:")
    r.problems(must_contain("host_test/CMakeLists.txt", "agent_core", "GTest::gtest",
                            "test_${suite}.cpp"),
               "the host build no longer compiles the library and its two suites:")
    r.says("held here, by tools/sync-agent-core.ps1 -Verify (every file of both trees against its "
           "manifest, before the container starts) and by "
           "host_test/rails/test_rail_agent_core.cpp (the pin in two places, held equal)")
    return r


EXTRA = [
    ("A", "the copied agent core keeps its boundary, and the copy is a copy", rail_agent_core),
    ("B", "docs/bench.md's *What to bring back* is complete", check_bench_table),
]


# ---- the run -----------------------------------------------------------------------------------


def main(argv=None):
    parser = argparse.ArgumentParser(description="the rails, in one place")
    parser.add_argument("--list", action="store_true", help="the table, nothing run")
    parser.add_argument("--verbose", "-v", action="store_true", help="what each rail looked at")
    parser.add_argument("--only", metavar="ID", help="one entry (R1 ... R28, R3b, A, B)")
    args = parser.parse_args(argv)

    entries = RAILS + EXTRA
    if args.only:
        entries = [e for e in entries if e[0] == args.only]
        if not entries:
            print("unknown entry %r; one of: %s"
                  % (args.only, " ".join(i for i, _n, _f in RAILS + EXTRA)))
            return 2

    if args.list:
        for ident, name, fn in entries:
            print("%-4s %s" % (ident, name))
            for line in (fn.__doc__ or "").strip().splitlines():
                print("       " + line.strip())
        return 0

    print("rails: %d entries - one per rail of tasks/phase-3/06-the-rails-and-the-bench.md, plus what later piles added"
          % len(entries))
    failed = []
    for ident, name, fn in entries:
        r = fn(Result())
        print("%-5s %-4s %s" % ("ok" if r.ok else "FAIL", ident, name))
        for note in r.notes:
            print("           " + note)
        if args.verbose:
            for detail in r.details:
                print("           . " + detail)
        if not r.ok:
            failed.append(ident)
    print()
    if failed:
        print("rails: %d of %d broken: %s" % (len(failed), len(entries), " ".join(failed)))
        return 1
    print("rails: all %d hold" % len(entries))
    return 0


if __name__ == "__main__":
    sys.exit(main())
