"""tests/marks.py SESSION CLEAN TICKS PADTICK: what tests/marks.c kept:
a mark, "the square is red", at tick 29, its picture the game's own
(CLEAN, raw RGB); a second, made from the pad, "(pad mark)" at tick
PADTICK; a third of 4,000 letters, none lost; and a session that ended whole with TICKS ticks, Tab never
among its inputs."""

import os
import sys

from PIL import Image

sys.dont_write_bytecode = True
session, clean, ticks, padtick = sys.argv[1], sys.argv[2], int(sys.argv[3]), int(sys.argv[4])


def fail(what):
    sys.exit(f"FAIL tests/marks: {what}")


with open(os.path.join(session, "marks.txt"), encoding="cp1252") as f:
    lines = f.read().splitlines()
if len(lines) != 3:
    fail(f"{len(lines)} marks kept, not 3: {lines}")
if lines[2].split(" ", 4)[4] != "far words " * 400:
    fail("the long mark's words were cut short")
w = lines[0].split(" ", 4)
if w[0] != "mark" or w[1] != "1" or w[2] != "29" or w[4] != "the square is red":
    fail(f"the mark's line is {lines[0]!r}")
w = lines[1].split(" ", 4)
if w[0] != "mark" or w[1] != "2" or w[2] != str(padtick) or w[4] != "(pad mark)":
    fail(f"the pad's mark's line is {lines[1]!r}")
if not os.path.getsize(os.path.join(session, "mark-2.png")):
    fail("the pad's mark kept no picture")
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
