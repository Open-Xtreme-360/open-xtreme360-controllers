#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Turns SDL_GameControllerDB (Zlib) into src/pad/database.inc: database.py <gamecontrollerdb.txt> > src/pad/database.inc

Its lines for Windows number the buttons and the axes as a controller's own descriptor does, which is how we read them.
"""
import collections
import re
import sys

OUTPUTS = ["dpup", "dpdown", "dpleft", "dpright", "start", "back", "leftstick", "rightstick", "leftshoulder", "rightshoulder", "guide",
           "a", "b", "x", "y", "lefttrigger", "righttrigger", "leftx", "lefty", "rightx", "righty"]
NOTHING, BUTTON, HAT, AXIS, AXIS_BACK, AXIS_UPPER, AXIS_LOWER = range(7)
# Those this project describes itself (pad_special_layout), by their places there.
OURS = {
    (0x054C, 0x0268): "back:b0,leftstick:b1,rightstick:b2,start:b3,dpup:b4,dpright:b5,dpdown:b6,dpleft:b7,leftshoulder:b10,rightshoulder:b11,"
                      "y:b12,b:b13,a:b14,x:b15,guide:b16,leftx:a0,lefty:a1,rightx:a2,righty:a3,lefttrigger:a4,righttrigger:a5",
    # Its sticks go up with the number, unlike everyone else's.
    (0x057E, 0x2009): "x:b0,y:b1,a:b2,b:b3,rightshoulder:b6,righttrigger:b7,back:b8,start:b9,rightstick:b10,leftstick:b11,guide:b12,"
                      "dpdown:b16,dpup:b17,dpright:b18,dpleft:b19,leftshoulder:b22,lefttrigger:b23,leftx:a0,lefty:a1~,rightx:a2,righty:a3~",
}
# An Xbox One controller's own, as src/pad/gip.h gives it.
XBOX = ("start:b2,back:b3,a:b4,b:b5,x:b6,y:b7,dpup:b8,dpdown:b9,dpleft:b10,dpright:b11,leftshoulder:b12,rightshoulder:b13,"
        "leftstick:b14,rightstick:b15,guide:b16,leftx:a0,lefty:a1~,rightx:a2,righty:a3~,lefttrigger:a4,righttrigger:a5")


def source(text, output):
    """A place such as b3, h0.1, a2, +a2 or a3~."""
    found = re.fullmatch(r"([+-]?)(?:b(\d+)|h0\.(\d+)|a(\d+)(~?))", text)
    if not found:
        return None
    half, button, hat, axis, back = found.groups()
    if button is not None:
        return (BUTTON, int(button)) if int(button) < 32 else None
    if hat is not None:
        return HAT, int(hat)
    if int(axis) >= 8:
        return None
    if half:
        return (AXIS_UPPER if (half == "+") != bool(back) else AXIS_LOWER), int(axis)
    # The console's sticks go up with the number, and these go down.
    return (AXIS_BACK if (output in ("lefty", "righty")) != bool(back) else AXIS), int(axis)


def way(mapping):
    places = dict(part.split(":", 1) for part in mapping.split(",") if ":" in part)
    found = [source(places.get(output, ""), output) or (NOTHING, 0) for output in OUTPUTS]
    # Enough to play with.
    return tuple(found) if all(found[OUTPUTS.index(one)][0] for one in ("a", "b", "start", "leftx", "lefty")) else None


def main():
    models = {}
    for line in open(sys.argv[1], encoding="utf-8"):
        guid, _, rest = line.strip().partition(",")
        if line.startswith("#") or "platform:Windows" not in rest or len(guid) != 32:
            continue
        # By where the buttons are, and not by the letters on them.
        if re.search(r"hint:SDL_GAMECONTROLLER_USE_BUTTON_LABELS", rest):
            continue
        number = bytes.fromhex(guid)
        model = int.from_bytes(number[4:6], "little"), int.from_bytes(number[8:10], "little")
        found = way(rest.partition(",")[2])
        if model[0] and found and number[6:8] == b"\0\0":
            models[model] = found
    usual = collections.Counter(models.values()).most_common(1)[0][0]
    for model, mapping in OURS.items():
        models[model] = way(mapping)
    ways = sorted({*models.values(), way(XBOX)})
    print("// SPDX-License-Identifier: Zlib\n// Origin: https://github.com/mdqinc/SDL_GameControllerDB (Zlib)")
    print("// Made by tools/database.py. Don't edit it.")
    print(f"enum {{ KNOWN_COUNT = {len(models)}, WAYS_COUNT = {len(ways)}, USUAL_WAY = {ways.index(usual)}, XBOX_WAY = {ways.index(way(XBOX))} }};")
    print("static const uint8_t WAYS[WAYS_COUNT][PAD_OUTPUTS][2] = {")
    for one in ways:
        print("\t{ " + ", ".join(f"{{ {kind}, {index} }}" for kind, index in one) + " },")
    print("};\nstatic const Known KNOWN[KNOWN_COUNT] = {")
    for (vendor, product), found in sorted(models.items()):
        print(f"\t{{ 0x{vendor:04X}, 0x{product:04X}, {ways.index(found)} }},")
    print("};")


if __name__ == "__main__":
    main()
