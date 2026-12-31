#!/usr/bin/env python3
"""The modem library as this firmware builds it: the registry's walter-modem at the pin, and one
patch (task p26-01; docs/upstream.md, *The modem library, and the one patch on it*).

`dptechnics/walter-modem` stays what it was: a managed component the component manager fetches
from the registry at exactly the version `components/modem/idf_component.yml` names, into
`managed_components/`, where nothing edits it. One of its files is not compiled as it comes:
`src/WalterModem.cpp` is compiled from a copy in the build directory with
`components/modem/patches/walter-modem-<version>/*.patch` applied. This script is the only thing
that makes that copy, and the thing that says what was built:

    python tools/modem_patch.py apply --out <file> [--library <dir>] [--touch]
        Write the patched file. Refuses unless the library's file is byte for byte the one the
        patch was made against and the result is byte for byte the one the pin names - so every
        build that gets a file at all gets the same file. Both builds call it: the firmware's
        (tools/cmake/patched_walter_modem.cmake) and the host tests' (host_test/CMakeLists.txt),
        which lift the parser they test out of its output.

    python tools/modem_patch.py check [--library <dir>]
        **What is built is upstream's library at the pin and this patch and nothing else.** Every
        file of the library directory, hashed the way the component manager hashes a component,
        against the hash `dependencies.lock` holds for it and the pin repeats; the one file
        against the pin before and after the patch; the licence's notice beside the patch against
        the library's own. One byte changed anywhere in the library fails it, and it then says
        which file by the library's own CHECKSUMS.json. tools/verify.sh runs it in its `deps`
        step, as soon as the library is there.

    python tools/modem_patch.py built --build-dir <dir>
        The firmware build in <dir> compiled the patched file where the library has
        `src/WalterModem.cpp`, compiled every other source of the library from
        `managed_components/`, and compiled upstream's `WalterModem.cpp` nowhere - read from the
        build's own compile_commands.json. Prints each source with its hash. tools/verify.sh runs
        it in its `build` step.

Exit 0 when it holds, 1 when it does not, 2 when the script was used wrongly.

Dropping the patch is the day the pin moves to a library that has mended the parser (1.6.0 did):
the patch directory, tools/cmake/patched_walter_modem.cmake and this script's two calls in
verify.sh go, and the host test stays, lifting from the library's file as it comes.
"""

import argparse
import hashlib
import json
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
LIBRARY = os.path.join(ROOT, "managed_components", "dptechnics__walter-modem")
PATCHES = os.path.join(ROOT, "components", "modem", "patches")
LOCK = os.path.join(ROOT, "dependencies.lock")
COMPONENT_YML = os.path.join(ROOT, "components", "modem", "idf_component.yml")
# Where the firmware build puts the patched file, under its build directory
# (tools/cmake/patched_walter_modem.cmake names the same two words).
BUILT_AS = ("walter-modem-patched", "WalterModem.cpp")
# The two files the component manager adds to a component's directory and leaves out of its hash
# (idf_component_tools/hash_tools/validate.py, validate_hash_eq_hashdir).
NOT_HASHED = (".component_hash", "CHECKSUMS.json")


class Refused(Exception):
    pass


def sha256_of(data):
    return hashlib.sha256(data).hexdigest()


def read_bytes(path):
    with open(path, "rb") as f:
        return f.read()


def the_pin():
    """The one patch directory and its PIN: the library's name and version, the component hash
    of the registry's files, and the one file before and after."""
    dirs = sorted(d for d in os.listdir(PATCHES) if os.path.isdir(os.path.join(PATCHES, d)))
    if len(dirs) != 1:
        raise Refused("components/modem/patches/ must hold exactly one directory, the pinned "
                      "version's; it holds %s" % (dirs or "none"))
    base = os.path.join(PATCHES, dirs[0])
    pin = {"dir": base}
    for line in read_bytes(os.path.join(base, "PIN")).decode("utf-8").splitlines():
        line = line.split("#", 1)[0].strip()
        if not line:
            continue
        key, _, value = line.partition("=")
        pin[key.strip()] = value.strip()
    for key in ("library", "version", "component_hash", "file", "sha256_upstream", "patch",
                "sha256_patched"):
        if not pin.get(key):
            raise Refused("%s/PIN gives no %s" % (dirs[0], key))
    if dirs[0] != "walter-modem-%s" % pin["version"]:
        raise Refused("the patch directory is %s and its PIN says version %s" % (dirs[0], pin["version"]))
    return pin


def apply_patch(original, patch_text, name):
    """A unified diff applied exactly: every hunk at the line it names, every context line and
    every removed line equal to the file's. No offset, no fuzz - a patch that does not fit the
    file it was made for is refused, not helped."""
    lines = original.split("\n")
    out = []
    at = 0  # lines of the original consumed
    hunks = 0
    hunk = re.compile(r"^@@ -(\d+)(?:,(\d+))? \+(\d+)(?:,(\d+))? @@")
    body = patch_text.split("\n")
    i = 0
    while i < len(body) and not body[i].startswith("@@"):
        i += 1
    while i < len(body):
        m = hunk.match(body[i])
        if not m:
            if body[i] == "":
                i += 1
                continue
            raise Refused("%s: line %d is neither a hunk nor a part of one" % (name, i + 1))
        start = int(m.group(1)) - 1
        old_count = int(m.group(2) or "1")
        new_count = int(m.group(4) or "1")
        if start < at:
            raise Refused("%s: hunk at line %d overlaps the one before" % (name, start + 1))
        out.extend(lines[at:start])
        at = start
        i += 1
        seen_old = seen_new = 0
        while i < len(body) and (seen_old < old_count or seen_new < new_count):
            row = body[i]
            mark, text = row[:1], row[1:]
            if row == "":
                mark = " "  # an empty context line whose one space an editor took
            if mark in (" ", "-"):
                if at >= len(lines) or lines[at] != text:
                    raise Refused("%s: line %d of the library's file is not the line the patch "
                                  "was made against" % (name, at + 1))
                at += 1
                seen_old += 1
                if mark == " ":
                    out.append(text)
                    seen_new += 1
            elif mark == "+":
                out.append(text)
                seen_new += 1
            else:
                raise Refused("%s: line %d is not a line of a hunk" % (name, i + 1))
            i += 1
        if seen_old != old_count or seen_new != new_count:
            raise Refused("%s: a hunk is shorter than its header says" % name)
        hunks += 1
    if hunks == 0:
        raise Refused("%s holds no hunk" % name)
    out.extend(lines[at:])
    return "\n".join(out), hunks


def patched_file(pin, library):
    """(upstream's bytes, the patched bytes, hunks), each held to the pin."""
    upstream = read_bytes(os.path.join(library, *pin["file"].split("/")))
    if sha256_of(upstream) != pin["sha256_upstream"]:
        raise Refused("%s in %s is not the file the patch was made against:\n"
                      "  sha256 %s, and the PIN says %s"
                      % (pin["file"], library, sha256_of(upstream), pin["sha256_upstream"]))
    patch = read_bytes(os.path.join(pin["dir"], pin["patch"]))
    if b"\r" in patch:
        raise Refused("%s has a carriage return in it; the library's file has none" % pin["patch"])
    text, hunks = apply_patch(upstream.decode("utf-8"), patch.decode("utf-8"), pin["patch"])
    result = text.encode("utf-8")
    if sha256_of(result) != pin["sha256_patched"]:
        raise Refused("%s applied to %s gives sha256 %s, and the PIN says %s:\n"
                      "  the patch was changed and the PIN was not (or the other way round)"
                      % (pin["patch"], pin["file"], sha256_of(result), pin["sha256_patched"]))
    return upstream, result, hunks


def component_hash(library):
    """The component manager's hash of a component directory (idf_component_tools/hash_tools/
    calculate.py, hash_dir): SHA-256 over every file's path and the hex SHA-256 of its bytes, in
    the order of the paths. Returns (hash, {path: sha256})."""
    files = {}
    for parent, _dirs, names in os.walk(library):
        for name in names:
            path = os.path.join(parent, name)
            rel = os.path.relpath(path, library).replace(os.sep, "/")
            if rel in NOT_HASHED:
                continue
            files[rel] = sha256_of(read_bytes(path))
    total = hashlib.sha256()
    for rel in sorted(files):
        total.update(rel.encode("utf-8"))
        total.update(files[rel].encode("utf-8"))
    return total.hexdigest(), files


def what_differs(library, files):
    """Which files are not the registry's, by the CHECKSUMS.json the registry sent with them."""
    try:
        listed = json.loads(read_bytes(os.path.join(library, "CHECKSUMS.json")).decode("utf-8"))["files"]
    except (OSError, ValueError, KeyError):
        return ["(CHECKSUMS.json is missing or unreadable, so the file cannot be named)"]
    expected = {entry["path"]: entry["hash"] for entry in listed}
    out = []
    for rel in sorted(set(expected) | set(files)):
        if rel not in files:
            out.append("%s is missing" % rel)
        elif rel not in expected:
            out.append("%s is not a file of the library" % rel)
        elif files[rel] != expected[rel]:
            out.append("%s is changed: sha256 %s, the registry's is %s" % (rel, files[rel], expected[rel]))
    return out or ["(every file agrees with CHECKSUMS.json, which is then itself not the registry's)"]


def locked(name):
    """(version, component_hash) of one dependency in dependencies.lock."""
    text = read_bytes(LOCK).decode("utf-8")
    block = re.search(r"^  %s:\n((?:    .*\n|      .*\n)+)" % re.escape(name), text, re.M)
    if not block:
        raise Refused("dependencies.lock has no entry for %s" % name)
    version = re.search(r"^    version: (\S+)$", block.group(1), re.M)
    digest = re.search(r"^    component_hash: ([0-9a-f]{64})$", block.group(1), re.M)
    if not version or not digest:
        raise Refused("dependencies.lock's entry for %s has no version or no component_hash" % name)
    return version.group(1), digest.group(1)


def cmd_apply(args):
    pin = the_pin()
    _upstream, result, _hunks = patched_file(pin, args.library)
    out_dir = os.path.dirname(os.path.abspath(args.out))
    os.makedirs(out_dir, exist_ok=True)
    try:
        same = read_bytes(args.out) == result
    except OSError:
        same = False
    if not same:
        with open(args.out, "wb") as f:
            f.write(result)
    elif args.touch:
        os.utime(args.out, None)
    print("walter-modem %s: %s with %s applied -> %s (sha256 %s)"
          % (pin["version"], pin["file"], pin["patch"], args.out, pin["sha256_patched"]))
    return 0


def cmd_check(args):
    pin = the_pin()
    problems = []

    # The pin, said three times: the component's manifest, the lock, the PIN beside the patch.
    yml = read_bytes(COMPONENT_YML).decode("utf-8")
    if not re.search(r'^  %s:\n    version: "==%s"$' % (re.escape(pin["library"]), re.escape(pin["version"])),
                     yml, re.M):
        problems.append("components/modem/idf_component.yml does not pin %s to ==%s"
                        % (pin["library"], pin["version"]))
    version, digest = locked(pin["library"])
    if version != pin["version"]:
        problems.append("dependencies.lock resolves %s to %s and the patch is for %s"
                        % (pin["library"], version, pin["version"]))
    if digest != pin["component_hash"]:
        problems.append("dependencies.lock holds component_hash %s for %s and the PIN says %s"
                        % (digest, pin["library"], pin["component_hash"]))

    # Every file of the library, as the registry has it.
    if not os.path.isdir(args.library):
        raise Refused("%s is not there: the component manager has not fetched the library "
                      "(tools/verify.ps1 -Only deps)" % args.library)
    found, files = component_hash(args.library)
    if found != pin["component_hash"]:
        problems.append("the library in %s is not the registry's %s %s: its %d files hash to\n"
                        "      %s, and dependencies.lock and the PIN say\n      %s"
                        % (args.library, pin["library"], pin["version"], len(files), found,
                           pin["component_hash"]))
        problems.extend("    " + line for line in what_differs(args.library, files))

    # The one file, before and after.
    hunks = 0
    try:
        _upstream, _result, hunks = patched_file(pin, args.library)
    except Refused as refused:
        problems.append(str(refused))

    # The notice stays with the lines that are the library's (its licence, clause 1).
    try:
        if read_bytes(os.path.join(pin["dir"], "LICENSE")) != read_bytes(os.path.join(args.library, "LICENSE")):
            problems.append("the LICENSE beside the patch is not the library's own")
    except OSError as error:
        problems.append("the library's notice is not beside the patch: %s" % error)

    if problems:
        print("walter-modem: what would be built is NOT upstream's %s and the patch and nothing else:"
              % pin["version"])
        for problem in problems:
            print("  " + problem)
        return 1
    print("walter-modem: the registry's %s %s, %d files, component hash %s (dependencies.lock's)"
          % (pin["library"], pin["version"], len(files), found))
    print("walter-modem: and one patch, %s: %d hunks in %s, sha256 %s -> %s"
          % (pin["patch"], hunks, pin["file"], pin["sha256_upstream"], pin["sha256_patched"]))
    print("walter-modem: what is built is upstream's %s and the patch and nothing else" % pin["version"])
    return 0


def cmd_built(args):
    pin = the_pin()
    build = os.path.abspath(args.build_dir)
    commands = json.loads(read_bytes(os.path.join(build, "compile_commands.json")).decode("utf-8"))
    patched = os.path.join(build, *BUILT_AS)
    library = os.path.abspath(args.library)
    upstream_file = os.path.join(library, *pin["file"].split("/"))
    problems = []

    compiled = [os.path.abspath(entry["file"]) for entry in commands]
    of_library = sorted(f for f in compiled if f.startswith(library + os.sep) or f == patched)
    print("walter-modem, as %s compiled it:" % build)
    for path in of_library:
        print("  %s  %s" % (sha256_of(read_bytes(path)), path))

    if compiled.count(patched) != 1:
        problems.append("the patched file %s is compiled %d times; it must be once"
                        % (patched, compiled.count(patched)))
    elif sha256_of(read_bytes(patched)) != pin["sha256_patched"]:
        problems.append("%s is not the patched file the PIN names" % patched)
    if upstream_file in compiled:
        problems.append("upstream's %s is compiled as it comes: the patch is not in the build" % upstream_file)
    named = [f for f in compiled if os.path.basename(f) == os.path.basename(upstream_file)]
    if len(named) != 1:
        problems.append("%d files named %s are compiled: %s"
                        % (len(named), os.path.basename(upstream_file), named))
    others = [f for f in of_library if f != patched]
    if not others:
        problems.append("no other source of the library is compiled from %s" % library)
    # The patched file's object must be the library's own: in its archive's rule and nowhere else.
    for entry in commands:
        if os.path.abspath(entry["file"]) == patched and "dptechnics__walter-modem" not in entry.get("output", entry.get("command", "")):
            problems.append("the patched file is not compiled as part of dptechnics__walter-modem")

    if problems:
        print("walter-modem: the build did not compile upstream's %s and the patch:" % pin["version"])
        for problem in problems:
            print("  " + problem)
        return 1
    print("walter-modem: %s is built from %s (%s applied), every other source of the library from "
          "managed_components/, and upstream's own %s is compiled nowhere"
          % (pin["file"], patched, pin["patch"], pin["file"]))
    return 0


def main(argv=None):
    parser = argparse.ArgumentParser(description="walter-modem at the pin, and one patch")
    sub = parser.add_subparsers(dest="command")
    for name in ("apply", "check", "built"):
        p = sub.add_parser(name)
        p.add_argument("--library", default=LIBRARY, help="the library's directory (managed_components/...)")
        if name == "apply":
            p.add_argument("--out", required=True)
            p.add_argument("--touch", action="store_true",
                           help="set the file's time even when its bytes did not change (a build rule's output)")
        if name == "built":
            p.add_argument("--build-dir", required=True)
    args = parser.parse_args(argv)
    if not args.command:
        parser.print_usage()
        return 2
    try:
        return {"apply": cmd_apply, "check": cmd_check, "built": cmd_built}[args.command](args)
    except Refused as refused:
        print("walter-modem: %s" % refused)
        return 1


if __name__ == "__main__":
    sys.exit(main())
