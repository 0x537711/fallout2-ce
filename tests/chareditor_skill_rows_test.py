#!/usr/bin/env python3
"""Gamepad query editor.skill_rows_adj / _info: when the level-up editor's skill rows adjust.

The rows adjust while points are unspent or this visit put points into a skill, so the pad keeps
the - (refund) the mouse has once every point is spent. B5: on a level-up visit the points are
granted after characterEditorSavePlayer(), so the unspent-points backup is the pre-grant count
and cannot tell "spent them all" from "had none".

Run: python3 tests/chareditor_skill_rows_test.py
No game assets or SDL required; uses AddressSanitizer and UndefinedBehaviorSanitizer.
"""
import os
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]


def function_body(path, signature):
    text = (ROOT / path).read_text()
    start = text.index(signature + "\n{")
    opening = text.index("{", start)
    depth = 1
    end = opening + 1
    while depth:
        depth += (text[end] == "{") - (text[end] == "}")
        end += 1
    return text[start:end] + "\n"


PREAMBLE = r'''
#include <cassert>
#include <cstdio>
constexpr int SKILL_COUNT = 18;
enum { PC_STAT_UNSPENT_SKILL_POINTS };
struct CritterProtoData { int skills[SKILL_COUNT]; };
struct Proto { struct { CritterProtoData data; } critter; };
struct Object {};
static Object dude;
Object* gDude = &dude;
static Proto dudeProto;
static bool protoMissing;
int protoGetProto(Object*, Proto** out) { *out = &dudeProto; return protoMissing ? -1 : 0; }
static int unspent;
int pcGetStat(int) { return unspent; }
static bool gCharacterEditorIsCreationMode;
static int gCharacterEditorWindow = 5;
static CritterProtoData gCharacterEditorDudeDataBackup;
'''

CHECKS = r'''
int main()
{
    for (int i = 0; i < SKILL_COUNT; i++)
        dudeProto.critter.data.skills[i] = gCharacterEditorDudeDataBackup.skills[i] = i % 3;

    // Level-up visit: 20 points granted after the backup, none spent yet.
    unspent = 20;
    assert(characterEditorSkillRowsAdjustable());
    // Every point spent into Small Guns (B5): still adjustable, the - refunds.
    unspent = 0;
    dudeProto.critter.data.skills[0] += 20;
    assert(characterEditorSkillRowsAdjustable());
    // Refunded back to the visit start: points are unspent again.
    dudeProto.critter.data.skills[0] -= 20;
    unspent = 20;
    assert(characterEditorSkillRowsAdjustable());
    // A visit with no points and nothing spent: info rows.
    unspent = 0;
    assert(!characterEditorSkillRowsAdjustable());
    // A point in the last skill counts too.
    dudeProto.critter.data.skills[SKILL_COUNT - 1] += 1;
    assert(characterEditorSkillRowsAdjustable());
    // Creation mode and a closed editor never adjust here.
    gCharacterEditorIsCreationMode = true;
    assert(!characterEditorSkillRowsAdjustable());
    gCharacterEditorIsCreationMode = false;
    gCharacterEditorWindow = -1;
    assert(!characterEditorSkillRowsAdjustable());
    gCharacterEditorWindow = 5;
    // No proto: only the unspent points decide.
    protoMissing = true;
    assert(!characterEditorSkillRowsAdjustable());
    unspent = 3;
    assert(characterEditorSkillRowsAdjustable());
    puts("chareditor skill rows: all checks passed");
}
'''


def main():
    source = PREAMBLE
    source += function_body("src/character_editor.cc", "static bool characterEditorSkillRowsAdjustable()")
    source += CHECKS
    with tempfile.TemporaryDirectory(prefix="chareditor-skill-rows-test-") as directory:
        cpp = Path(directory) / "test.cc"
        binary = Path(directory) / "test"
        cpp.write_text(source)
        subprocess.run([os.environ.get("CXX", "clang++"), "-std=c++17", "-fsanitize=address,undefined", "-fno-omit-frame-pointer", str(cpp), "-o", str(binary)], check=True)
        subprocess.run([str(binary)], check=True)


if __name__ == "__main__":
    main()
