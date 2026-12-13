"""tests/marks.py SESSION CLEAN TICKS: what tests/marks.c kept: one mark,
"the square is red", at tick 29, its picture the game's own (CLEAN, raw
RGB), and a session that ended whole with TICKS ticks, Tab never among
its inputs."""

import os
import sys

from PIL import Image

sys.dont_write_bytecode = True
session, clean, ticks = sys.argv[1], sys.argv[2], int(sys.argv[3])


def fail(what):
    sys.exit(f"FAIL tests/marks: {what}")


with open(os.path.join(session, "marks.txt"), encoding="cp1252") as f:
    lines = f.read().splitlines()
if len(lines) != 1:
    fail(f"{len(lines)} marks kept, not 1: {lines}")
w = lines[0].split(" ", 4)
if w[0] != "mark" or w[1] != "1" or w[2] != "29" or w[4] != "the square is red":
    fail(f"the mark's line is {lines[0]!r}")
with Image.open(os.path.join(session, "mark-1.png")) as im:
    got = im.convert("RGB").tobytes()
with open(clean, "rb") as f:
    if got != f.read():
        fail("the mark's picture is not the game's")
with open(os.path.join(session, "session.txt")) as f:
    text = f.read().splitlines()
if f"end {ticks}" not in text:
    fail(f"the session did not end with its {ticks} ticks: {text[-1]!r}")
for line in text:
    w = line.split()
    if len(w) == 2 and w[0].isdigit() and int(w[1][10:12], 16) & 8:
        fail(f"Tab reached the game at tick {w[0]}")
if os.path.getsize(os.path.join(session, "hashes.bin")) != 12 * ticks:
    fail("hashes.bin does not hold every tick")
