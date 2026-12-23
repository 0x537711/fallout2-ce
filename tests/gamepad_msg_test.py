#!/usr/bin/env python3
"""Static check of the gamepad glue's message file (files/ce.dat/.../game/gamepad.msg).

Run: python3 tests/gamepad_msg_test.py
No game assets, compiler or SDL required.

1. Every gamepadAdapterText(<id>, "<english>") in src/ has <id> in the English gamepad.msg with
   byte-equal text, so the compiled-in fallback and the file can't drift apart.
2. Ids in each gamepad.msg are unique.
3. Every translated gamepad.msg has the same printf conversions per id as English.
4. The glue shows no bare literal through displayMonitorAddMessage(" / showDialogBox(": all of
   src/gamepad/*.cc, the gamepad part of src/combat.cc and, when the upstream base is in the
   git history, every line the fork adds to engine files.
"""
from pathlib import Path
import re
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
TEXT = ROOT / "files" / "ce.dat" / "text"
ENGLISH = TEXT / "english" / "game" / "gamepad.msg"
UPSTREAM_BASE = "18f44fa2"

CALL = re.compile(r'gamepadAdapterText\(\s*(\d+)\s*,\s*"((?:[^"\\]|\\.)*)"\s*\)')
ENTRY = re.compile(r"\{(\d+)\}\{[^}]*\}\{([^}]*)\}")
CONVERSION = re.compile(r"%[-+ #0]*(?:\d+|\*)?(?:\.(?:\d+|\*))?(?:hh|h|ll|l|z|j|t|L)?[diouxXeEfFgGaAcspn%]")
BARE = re.compile(r'(displayMonitorAddMessage|showDialogBox)\(\s*"')

failures = []


def fail(message):
    failures.append(message)


def parse_msg(path):
    entries = {}
    for line in path.read_bytes().decode("latin-1").splitlines():
        if line.lstrip().startswith("#"):
            continue
        for match in ENTRY.finditer(line):
            num = int(match.group(1))
            if num in entries:
                fail(f"{path.relative_to(ROOT)}: id {num} appears twice")
            entries[num] = match.group(2)
    return entries


def c_unescape(literal):
    return bytes(literal, "latin-1").decode("unicode_escape")


def conversions(text):
    return sorted(c for c in CONVERSION.findall(text) if c != "%%")


def combat_gamepad_lines():
    """Lines of src/combat.cc that belong to the gamepad glue: the combatGamepad* functions
    and combatAttackThis's forceAim block."""
    lines = (ROOT / "src" / "combat.cc").read_text().splitlines()
    picked = []
    index = 0
    while index < len(lines):
        line = lines[index]
        if re.match(r"^\w[\w\s\*]*\bcombatGamepad\w*\(", line):
            depth = 0
            started = False
            while index < len(lines):
                picked.append((index + 1, lines[index]))
                depth += lines[index].count("{") - lines[index].count("}")
                started = started or "{" in lines[index]
                index += 1
                if started and depth == 0:
                    break
            continue
        if "if (forceAim" in line:
            depth = 0
            while index < len(lines):
                picked.append((index + 1, lines[index]))
                depth += lines[index].count("{") - lines[index].count("}")
                index += 1
                if depth == 0:
                    break
            continue
        index += 1
    if not any("forceAim" in text for _, text in picked):
        fail("src/combat.cc: the forceAim block was not found (check 4 needs updating)")
    return picked


def fork_added_lines():
    """Lines the fork adds to engine files outside src/gamepad, or None without the base."""
    try:
        subprocess.run(["git", "-C", str(ROOT), "cat-file", "-e", UPSTREAM_BASE + "^{commit}"],
                       check=True, capture_output=True)
        diff = subprocess.run(["git", "-C", str(ROOT), "diff", "-U0", UPSTREAM_BASE, "--", "src",
                               ":!src/gamepad"], check=True, capture_output=True, text=True).stdout
    except (OSError, subprocess.CalledProcessError):
        return None
    added = []
    current = None
    for line in diff.splitlines():
        if line.startswith("+++ "):
            current = line[6:] if line.startswith("+++ b/") else None
        elif line.startswith("+") and current is not None:
            added.append((current, line[1:]))
    return added


def main():
    if not ENGLISH.is_file():
        print(f"FAIL: {ENGLISH.relative_to(ROOT)} is missing")
        return 1
    english = parse_msg(ENGLISH)
    if not english:
        fail(f"{ENGLISH.relative_to(ROOT)}: no entries")

    # 1. Call sites against the English file.
    calls = 0
    for path in sorted((ROOT / "src").rglob("*.cc")):
        source = path.read_text()
        for match in CALL.finditer(source):
            calls += 1
            num = int(match.group(1))
            text = c_unescape(match.group(2))
            where = f"{path.relative_to(ROOT)}: gamepadAdapterText({num}, ...)"
            if num not in english:
                fail(f"{where}: id missing from gamepad.msg")
            elif english[num] != text:
                fail(f"{where}: code has {text!r}, gamepad.msg has {english[num]!r}")
    if calls == 0:
        fail("no gamepadAdapterText call found in src/")

    # 2 + 3. Every language file: unique ids (parse_msg), same conversions as English.
    for path in sorted(TEXT.glob("*/game/gamepad.msg")):
        entries = parse_msg(path)
        if path == ENGLISH:
            continue
        for num, text in entries.items():
            if num not in english:
                fail(f"{path.relative_to(ROOT)}: id {num} is not in the English file")
            elif conversions(text) != conversions(english[num]):
                fail(f"{path.relative_to(ROOT)}: id {num} has conversions {conversions(text)}, "
                     f"English has {conversions(english[num])}")

    # 4. No bare literal in the glue's messages and dialog boxes.
    for path in sorted((ROOT / "src" / "gamepad").glob("*.cc")):
        for number, line in enumerate(path.read_text().splitlines(), 1):
            if BARE.search(line):
                fail(f"{path.relative_to(ROOT)}:{number}: bare literal: {line.strip()}")
    for number, line in combat_gamepad_lines():
        if BARE.search(line):
            fail(f"src/combat.cc:{number}: bare literal: {line.strip()}")
    added = fork_added_lines()
    if added is None:
        print(f"note: upstream base {UPSTREAM_BASE} not in history, fork-diff part of check 4 skipped")
    else:
        for path, line in added:
            if BARE.search(line):
                fail(f"{path}: fork adds a bare literal: {line.strip()}")

    if failures:
        for message in failures:
            print("FAIL:", message)
        return 1
    print(f"ok: {calls} call sites, {len(english)} English entries")
    return 0


if __name__ == "__main__":
    sys.exit(main())
