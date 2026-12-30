#!/usr/bin/env python3
"""Tile the main screens, as the simulator renders them, into the README's overview picture.

    tools/build_sim.sh
    python3 tools/screens_sheet.py docs/screens.png

One lifesim run against tools/mock_server.py (on port 18080, which must be
free: the address is on screen) goes from first setup to the results of a game, with a voice print on the way.
The names, lives, hotspot password and pairing code are all made up. Stdlib only.
"""
import itertools
import math
import os
import re
import sys
import tempfile
import time

from contact_sheet import read_png, write_png
from simdriver import ROOT, Sim, fields
from test_tools import Mock

CAPTIONS = ("Wi-Fi setup", "Pairing", "Game list", "New game",
            "4-player game", "Local game", "Settings", "Results",
            "Listening", "Heard", "Check it", "Sent")
COLS, SIZE, GAP, CAPTION_H, SCALE = 4, 360, 24, 56, 4
BG, FG = (40, 40, 48), (236, 236, 240)


def shoot(folder):
    """Render every screen into `folder`; returns the files in CAPTIONS order."""
    files, numbers = [], itertools.count()
    mock = Mock("--port", "18080", "--voice")
    sim = Sim(mock.url, os.path.join(folder, "state.json"), args=("--wifi", "portal"))

    def shot(screen):
        sim.cmd("expect-screen " + screen)
        files.append(os.path.join(folder, f"{next(numbers)}.png"))
        sim.cmd("render " + files[-1])

    def game(name, seats):
        st = mock.srv.state
        with st.lock:
            gid = st.new_game(len(seats), 40, name, "Commander", [{"name": n} for n in seats])
            for p, life in zip(st.games[gid]["players"], seats.values()):
                p["life"] = life
        return gid

    try:
        game("Lunch break", {"Kim": 31, "Robin": 24, "Max": 38})
        friday = game("Friday night", {"Alex": 34, "Sam": 21, "Robin": 40, "Kim": 17})
        game("Sunday duel", {"Sam": 28, "Alex": 36})
        sim.cmd("battery 3950")
        shot("wifi-setup")
        sim.cmd("wifi up")
        code = fields(sim.next_line("PAIR "))["code"]
        shot("pairing")
        mock.post("/mock/approve", {"code": code, "name": "Kitchen table"})
        sim.cmd("wait GAMES")
        time.sleep(5)  # the "paired" message goes away
        sim.cmd("knob 1")
        shot("picker")
        sim.cmd("select new")
        shot("new-game")
        sim.cmd("back")
        sim.cmd(f"select {friday}")
        sim.next_line("GAME ")
        sim.cmd("turn 1 -3")
        shot("game")
        sim.cmd("wait WRITE")
        # A voice print, shown in the last row.
        mock.post("/mock/voice", {
            "delay": 1.5, "text": "Two human tokens and a treasure, please.",
            "message": "Two Humans, and the newest Treasure.",
            "printers": [{"id": 1, "name": "Kitchen", "online": True}, {"id": 2, "name": "Attic", "online": False}],
            "proposals": [{"title": "Human", "detail": "Token Creature \u2014 Human 1/1 (TMOM 1)", "copies": 2},
                          {"title": "Treasure", "detail": "Token Artifact \u2014 Treasure (TOTJ 17)", "copies": 1}]})
        first = len(files)
        sim.cmd("tap 180 200")
        sim.cmd("sleep 2600")
        shot("voice-listening")
        sim.cmd("voice-stop")
        sim.cmd("wait VOICE_HEARD")
        shot("voice-working")
        sim.cmd("wait VOICE_PROPOSALS")
        shot("voice-review")
        sim.cmd("voice-button right")
        sim.cmd("voice-button right")
        sim.cmd("wait VOICE_DONE")
        shot("voice-result")
        voice, files[first:] = files[first:], []
        sim.cmd("wait VOICE_CLOSED")
        sim.cmd("back")
        sim.cmd("offline-new 3 20")
        for turn in ("0 -6", "1 -2", "2 -9"):
            sim.cmd("turn " + turn)
        sim.cmd("sleep 3000")  # the last change's "-9" goes away
        shot("offline-game")
        sim.cmd("back")
        sim.cmd("back")
        sim.cmd("long")
        shot("settings")
        sim.cmd("back")
        sim.cmd(f"select {friday}")
        players = mock.game(friday)["players"]
        for p, life in zip(players, (12, 0, -3, 0)):
            mock.post(f"/mock/games/{friday}/life", {"player_id": p["id"], "delta": life - p["life"]})
        mock.post(f"/mock/games/{friday}/finish", {"winner_player_id": players[0]["id"]})
        sim.cmd("wait FINISHED")
        shot("finished")
    finally:
        sim.close()
        mock.stop()
    return files + voice


def paste_round(sheet, rows, x0, y0):
    """Copy a screen, blending its rim into the background: the panel is a circle."""
    r = SIZE / 2
    for y, row in enumerate(rows):
        dst = sheet[y0 + y]
        for x in range(SIZE):
            a = min(1.0, max(0.0, r + 0.5 - math.hypot(x + 0.5 - r, y + 0.5 - r)))
            if a:
                dst[3 * (x0 + x):3 * (x0 + x + 1)] = bytes(
                    round(a * s + (1 - a) * b) for s, b in zip(row[3 * x:3 * x + 3], BG))


def draw_text(sheet, font, s, cx, y0):
    x0 = cx - (6 * len(s) - 1) * SCALE // 2
    for i, ch in enumerate(s):
        for r, bits in enumerate(font[ord(ch) - 0x20]):
            for col in range(5):
                if bits >> (4 - col) & 1:
                    x = 3 * (x0 + (6 * i + col) * SCALE)
                    for y in range(y0 + r * SCALE, y0 + (r + 1) * SCALE):
                        sheet[y][x:x + 3 * SCALE] = bytes(FG) * SCALE


def main():
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    dst = sys.argv[1]
    with open(os.path.join(ROOT, "lib/tcgd_core/src/font5x8.h")) as f:
        font = [[int(b, 16) for b in g.split(",")] for g in re.findall(r"^    \{(0x.*?)\}", f.read(), re.M)]
    nrows = len(CAPTIONS) // COLS
    w, h = COLS * (SIZE + GAP) + GAP, nrows * (SIZE + CAPTION_H + GAP) + GAP
    sheet = [bytearray(bytes(BG) * w) for _ in range(h)]
    with tempfile.TemporaryDirectory(prefix="screens-") as folder:
        for i, (caption, path) in enumerate(zip(CAPTIONS, shoot(folder))):
            x, y = GAP + i % COLS * (SIZE + GAP), GAP + i // COLS * (SIZE + CAPTION_H + GAP)
            paste_round(sheet, read_png(path)[2], x, y)
            draw_text(sheet, font, caption, x + SIZE // 2, y + SIZE + 16)
    write_png(dst, w, h, [bytes(r) for r in sheet])
    print(f"{dst}: {len(CAPTIONS)} screens, {w}x{h}, {os.path.getsize(dst)} bytes")


if __name__ == "__main__":
    main()
