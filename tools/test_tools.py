#!/usr/bin/env python3
"""End-to-end tests: the simulator (lib/tcgd_core on the host) against tools/mock_server.py.

    python3 -m unittest tools/test_tools.py -v      (stdlib only; builds .pio/sim/lifesim)
"""
import json
import os
import sys
import tempfile
import threading
import time
import unittest
import urllib.request

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)

import mock_server  # noqa: E402
import simdriver  # noqa: E402
from simdriver import fields  # noqa: E402


def setUpModule():
    simdriver.build_sim()


class Mock:
    def __init__(self, *extra):
        self.args = mock_server.parse_args(["--port", "0", "--quiet", "--interval", "1", *extra])
        self.srv = mock_server.make_server(self.args)
        self.url = f"http://127.0.0.1:{self.srv.server_address[1]}"
        threading.Thread(target=self.srv.serve_forever, daemon=True).start()

    def post(self, path, body=None):
        req = urllib.request.Request(self.url + path, data=json.dumps(body or {}).encode(), method="POST",
                                     headers={"Content-Type": "application/json"})
        with urllib.request.urlopen(req) as r:
            return json.loads(r.read() or b"null")

    def state(self):
        with urllib.request.urlopen(self.url + "/mock/state") as r:
            return json.loads(r.read())

    def game(self, gid):
        return next(g for g in self.state()["games"] if g["id"] == gid)

    def stop(self):
        self.srv.shutdown()
        self.srv.server_close()


class EndToEnd(unittest.TestCase):
    def setUp(self):
        self._td = tempfile.TemporaryDirectory(prefix="lifesim-")
        self.addCleanup(self._td.cleanup)
        self.state_file = os.path.join(self._td.name, "state.json")

    def start(self, *mock_args):
        self.mock = Mock(*mock_args)
        self.addCleanup(self.mock.stop)
        self.sim = simdriver.Sim(self.mock.url, self.state_file, echo=bool(os.environ.get("SIM_ECHO")))
        self.addCleanup(self.sim.close)
        return self.mock, self.sim

    def paired_in_game(self, players=4, life=40):
        m, s = self.start("--auto-approve", "0.3")
        s.cmd("wait APPROVED 20")
        s.cmd("wait GAMES 10")
        s.cmd(f"new-game {players} {life} Commander")
        started = fields(s.next_line("STARTED", 10))
        return m, s, int(started["game"])

    def test_pair_start_turn_and_write(self):
        m, s, gid = self.paired_in_game()
        pair = fields(s.has("PAIR ")[0])
        self.assertRegex(pair["code"], r"^[A-Z2-9]{4}-[A-Z2-9]{4}$")
        self.assertTrue(pair["url"].endswith("/life-devices/pair?code=" + pair["code"]))
        self.assertEqual(os.stat(self.state_file).st_mode & 0o777, 0o600)
        s.cmd("expect-screen game")
        s.cmd("turn 2 -3")
        s.cmd("expect-life 2 37")  # optimistic, before anything is sent
        w = fields(s.next_line("WRITE", 10))
        self.assertEqual((w["delta"], w["http"], w["result"], w["duplicate"]), ("-3", "200", "applied", "false"))
        g = m.game(gid)
        self.assertEqual([p["life"] for p in g["players"]], [40, 40, 37, 40])
        self.assertEqual(len([e for e in m.state()["events"] if e["game_id"] == gid]), 1)  # one coalesced run
        self.assertEqual(g["format"], "Commander")
        s.cmd("expect-unsent 0")

    def test_long_poll_sees_app_change_and_writes_compose(self):
        m, s, gid = self.paired_in_game()
        pid = m.game(gid)["players"][0]["id"]
        time.sleep(0.5)  # the poll is parked on the current version
        m.post(f"/mock/games/{gid}/life", {"player_id": pid, "delta": -10})
        line = s.next_line("GAME ", 10)
        while "src=poll" not in line:
            line = s.next_line("GAME ", 10)
        self.assertIn("lives=30,40,40,40", line)
        s.cmd("turn 0 -2")
        s.next_line("WRITE", 10)
        self.assertEqual(m.game(gid)["players"][0]["life"], 28)

    def test_lost_response_is_retried_identically_and_deduplicated(self):
        m, s, gid = self.paired_in_game()
        m.post("/mock/lose-response", {"count": 1})
        s.cmd("turn 1 5")
        first = fields(s.next_line("WRITE", 10))
        self.assertEqual(first["result"], "retry")  # transport error: kept
        second = fields(s.next_line("WRITE", 15))  # resent after the backoff
        self.assertEqual(second["change_id"], first["change_id"])
        self.assertEqual((second["result"], second["duplicate"]), ("applied", "true"))
        evs = [e for e in m.state()["events"] if e["game_id"] == gid]
        self.assertEqual(len(evs), 1)  # applied exactly once
        self.assertEqual(m.game(gid)["players"][1]["life"], 45)
        s.cmd("expect-life 1 45")

    def test_server_errors_back_off_then_apply(self):
        m, s, gid = self.paired_in_game()
        m.post("/mock/fail", {"route": "life", "status": 503, "count": 2})
        s.cmd("turn 0 1")
        self.assertIn("http=503", s.next_line("WRITE", 10))
        s.next_line("RETRY op=write http=503", 5)
        self.assertIn("http=503", s.next_line("WRITE", 15))
        self.assertIn("result=applied", s.next_line("WRITE", 20))
        self.assertEqual(m.game(gid)["players"][0]["life"], 41)

    def test_finish_in_app_drops_buffered_and_shows_result(self):
        m, s, gid = self.paired_in_game(players=2, life=20)
        players = [p["id"] for p in m.game(gid)["players"]]
        s.cmd("seat 1")
        m.post(f"/mock/games/{gid}/finish", {"winner_player_id": players[1]})
        s.cmd("knob -4")  # races the finish: either refused locally or 409 on send
        s.next_line("FINISHED", 15)
        s.cmd("expect-screen finished")
        self.assertEqual([p["life"] for p in m.game(gid)["players"]], [20, 20])
        s.cmd("rematch")
        rem = fields(s.next_line("STARTED", 10))
        self.assertNotEqual(int(rem["game"]), gid)
        s.cmd("expect-screen game")

    def test_409_on_a_buffered_change(self):
        m, s, gid = self.paired_in_game(players=3)
        players = [p["id"] for p in m.game(gid)["players"]]
        m.post("/mock/fail", {"route": "life", "status": 503, "count": 1})
        s.cmd("turn 0 -1")
        s.next_line("RETRY op=write", 10)
        m.post(f"/mock/games/{gid}/finish", {"winner_player_id": None, "hide_from_poll": 8})
        self.assertIn("http=409", s.next_line("WRITE", 15))
        self.assertIn("code=game_finished", s.next_line("DROPPED", 5))
        s.next_line("FINISHED", 10)
        self.assertEqual([p["life"] for p in m.game(gid)["players"]], [40, 40, 40])
        self.assertEqual(len(players), 3)

    def test_deleted_game_returns_to_list(self):
        m, s, gid = self.paired_in_game()
        m.post(f"/mock/games/{gid}/delete")
        s.next_line(f"GAME_GONE game={gid}", 10)
        s.cmd("expect-screen picker")

    def test_revoked_device_wipes_and_repairs(self):
        m, s, gid = self.paired_in_game()
        m.post("/mock/revoke")
        s.next_line("UNAUTHORIZED", 30)
        self.assertFalse(os.path.exists(self.state_file))
        s.next_line("PAIR ", 10)
        s.next_line("APPROVED", 20)  # auto-approved again
        self.assertTrue(os.path.exists(self.state_file))

    def test_led_brightness_survives_restart_and_unpairing(self):
        m, s, gid = self.paired_in_game()
        for c in ("back", "expect-screen picker", "long", "expect-screen settings", "knob 4", "tap 180 180", "knob -2"):
            s.cmd(c)
        self.assertNotIn("led_brightness", open(self.state_file).read())  # only when done
        s.cmd("tap 180 180")
        s.next_line("LED brightness=5", 5)
        s.cmd("back")
        m.post("/mock/revoke")
        s.next_line("UNAUTHORIZED", 30)
        s.next_line("APPROVED", 20)
        s.close()
        self.assertEqual(os.stat(self.state_file).st_mode & 0o777, 0o600)
        s2 = simdriver.Sim(m.url, self.state_file)
        self.addCleanup(s2.close)
        s2.next_line("GAMES", 15)
        s2.cmd("state")
        self.assertEqual(fields(s2.next_line("STATE", 5))["led"], "5")

    def test_screen_settings_survive_restart_and_unpairing(self):
        m, s, gid = self.paired_in_game()
        for c in ("back", "expect-screen picker", "long", "expect-screen settings", "knob 1", "tap 180 180", "knob -99"):
            s.cmd(c)
        self.assertNotIn("screen_brightness", open(self.state_file).read())  # only when done
        s.cmd("tap 180 180")
        s.next_line("SCREEN brightness=10", 5)
        for c in ("knob 1", "tap 180 180", "knob 9", "tap 180 180"):
            s.cmd(c)
        s.next_line("DIM after=0", 5)
        for c in ("knob 1", "tap 180 180", "knob 1", "tap 180 180"):
            s.cmd(c)
        s.next_line("SCREEN off=1800", 5)
        s.cmd("back")
        m.post("/mock/revoke")
        s.next_line("UNAUTHORIZED", 30)
        s.close()
        s2 = simdriver.Sim(m.url, self.state_file)
        self.addCleanup(s2.close)
        s2.cmd("state")
        st = fields(s2.next_line("STATE", 5))
        self.assertEqual((st["brightness"], st["dim_after"], st["screen_off"], st["led"]), ("10", "0", "1800", "15"))

    def test_led_brightness_and_offline_game_survive_together(self):
        def kept():
            with open(self.state_file) as f:
                return json.load(f)

        m, s, gid = self.paired_in_game()
        s.cmd("back")
        s.cmd("offline-new 2 20")
        s.cmd("turn 1 -5")
        s.cmd("back")
        s.next_line("OFFLINE_SAVED lives=20,15", 5)
        for c in ("expect-screen picker", "long", "expect-screen settings", "knob -9", "knob 4", "tap 180 180",
                  "knob 5", "tap 180 180"):
            s.cmd(c)
        s.next_line("LED brightness=40", 5)
        self.assertEqual(kept()["offline_game"], "1;20;1;20,15")
        self.assertIn("token", kept())
        s.close()
        # Both are back, each saved without losing the other, and outlast the pairing.
        s = simdriver.Sim(m.url, self.state_file)
        self.addCleanup(s.close)
        s.next_line("OFFLINE_LOADED seats=2 lives=20,15", 5)
        s.next_line("GAMES", 15)
        s.cmd("offline-resume")
        s.cmd("knob 1")
        s.cmd("state")
        st = fields(s.next_line("STATE", 5))
        self.assertEqual((st["led"], st["offline_lives"]), ("40", "20,16"))
        s.cmd("back")
        s.next_line("OFFLINE_SAVED lives=20,16", 5)
        m.post("/mock/revoke")
        s.next_line("UNAUTHORIZED", 30)
        s.close()
        self.assertEqual((kept()["led_brightness"], kept()["offline_game"]), (40, "1;20;1;20,16"))

    def test_token_is_reused_and_games_listed(self):
        m, s, gid = self.paired_in_game()
        s.close()
        m.post("/mock/games", {"player_count": 6, "starting_life": 20, "name": "Friday pod"})
        s2 = simdriver.Sim(m.url, self.state_file)
        self.addCleanup(s2.close)
        games = fields(s2.next_line("GAMES", 15))
        self.assertEqual(len(games["ids"].split(",")), 2)
        self.assertEqual(s2.has("PAIR "), [])  # no new pairing
        s2.cmd(f"select {gid}")
        s2.cmd("expect-screen game")
        s2.cmd("back")
        s2.cmd("expect-screen picker")

    def test_offline_turns_replay_as_deltas(self):
        m, s, gid = self.paired_in_game()
        pid = m.game(gid)["players"][0]["id"]
        s.cmd("wifi down")
        s.cmd("turn 0 -4")
        s.cmd("sleep 1000")
        s.cmd("expect-unsent 1")
        m.post(f"/mock/games/{gid}/life", {"player_id": pid, "delta": -10})  # someone else, meanwhile
        s.cmd("wifi up")
        s.next_line("WRITE", 10)
        self.assertEqual(m.game(gid)["players"][0]["life"], 26)  # 40 - 10 - 4: composed, not overwritten

    def test_pairing_rate_limited_and_restarted(self):
        m, s = self.start("--auto-approve", "2.5", "--rate-limit-every", "2")
        s.next_line("RATE_LIMITED op=token retry_after=1", 15)
        s.next_line("APPROVED", 20)

    def test_expired_pairing_restarts(self):
        m, s = self.start("--pair-ttl", "1.5")
        s.next_line("PAIR ", 10)
        s.next_line("PAIR_EXPIRED", 10)
        s.next_line("PAIR ", 10)

    def test_offline_game_without_wifi_and_across_restarts(self):
        # Never online: no server is even listening.
        def sim(url, *args):
            s = simdriver.Sim(url, self.state_file, echo=bool(os.environ.get("SIM_ECHO")), args=args)
            self.addCleanup(s.close)
            return s

        s = sim("http://127.0.0.1:1", "--wifi", "portal")
        s.cmd("expect-screen wifi-setup")
        s.cmd("offline-new 4 40")
        s.cmd("expect-screen offline-game")
        s.next_line("OFFLINE_START seats=4 life=40", 5)
        s.next_line("OFFLINE_SAVED lives=40,40,40,40", 5)
        s.cmd("turn 2 -3")
        s.cmd("expect-life 2 37")
        s.next_line("OFFLINE_SAVED lives=40,40,37,40", 5)  # by itself, ~2 s later
        self.assertEqual(os.stat(self.state_file).st_mode & 0o777, 0o600)
        s.close()

        s = sim("http://127.0.0.1:1", "--wifi", "down")
        s.next_line("OFFLINE_LOADED seats=4 lives=40,40,37,40", 5)
        s.cmd("expect-screen wifi-connecting")
        s.cmd("offline-resume")
        s.cmd("expect-life 2 37")
        s.cmd("back")
        s.cmd("offline-new 2 20")
        s.cmd("expect-screen offline-replace")
        s.cmd("offline-keep")
        s.cmd("expect-screen offline-new")
        s.cmd("back")
        s.cmd("offline-resume")
        s.cmd("expect-life 2 37")
        s.close()

        # Online now: pairing completes and the token goes underneath the game.
        m = Mock("--auto-approve", "1.5")
        self.addCleanup(m.stop)
        s = sim(m.url)
        s.next_line("PAIR ", 10)
        s.cmd("offline-new 2 20")
        s.cmd("offline-replace")
        s.cmd("turn 1 -5")
        s.next_line("APPROVED", 20)
        s.cmd("expect-screen offline-game")
        s.cmd("wifi down")
        s.cmd("knob -1")
        s.cmd("wifi up")
        s.cmd("expect-life 1 14")
        s.cmd("sleep 500")
        self.assertEqual(s.has("GAMES"), [])
        s.cmd("back")
        s.next_line("OFFLINE_SAVED lives=20,14", 5)
        s.cmd("expect-screen picker")
        s.next_line("GAMES", 10)
        self.assertEqual(m.state()["games"], [])  # never uploaded
        # Losing the pairing doesn't lose the game.
        m.post("/mock/revoke")
        s.next_line("UNAUTHORIZED", 30)
        s.cmd("offline-resume")
        s.cmd("expect-life 1 14")
        with open(self.state_file) as f:
            self.assertEqual(json.load(f), {"offline_game": "1;20;1;20,14"})

    def test_settings_before_any_wifi(self):
        s = simdriver.Sim("http://127.0.0.1:1", self.state_file, args=("--wifi", "portal"))
        self.addCleanup(s.close)
        for c in ("expect-screen wifi-setup", "long", "expect-screen settings", "knob 1", "tap 180 180", "knob -2",
                  "tap 180 180"):
            s.cmd(c)
        s.next_line("SCREEN brightness=15", 5)
        for c in ("back", "expect-screen wifi-setup", "long", "wifi up", "expect-screen settings", "back",
                  "expect-screen pairing"):
            s.cmd(c)
        s.close()
        with open(self.state_file) as f:
            self.assertEqual(json.load(f), {"screen_brightness": 15})

    # ---- voice prints ------------------------------------------------------------

    def voice_in_game(self):
        m, s = self.start("--auto-approve", "0.3", "--voice")
        s.cmd("wait APPROVED 20")
        s.cmd("wait GAMES 10")
        s.cmd("new-game 4 40 Commander")
        gid = int(fields(s.next_line("STARTED", 10))["game"])
        s.cmd("expect-screen game")
        return m, s, gid

    def test_voice_print(self):
        m, s, gid = self.voice_in_game()
        m.post("/mock/voice", {"proposals": [{"title": "Human", "detail": "Token", "copies": 2},
                                             {"title": "Clue", "detail": "Token", "copies": 1}]})
        s.cmd("turn 1 -4")  # just before: still sent while it listens
        s.cmd("voice 900")
        self.assertIn("silent=false", s.next_line("VOICE_CLIP", 5))
        s.cmd("wait VOICE_PROPOSALS 10")
        s.cmd("expect-unsent 0")
        self.assertEqual(m.game(gid)["players"][1]["life"], 36)
        v = m.state()["voice"]
        self.assertEqual(len(v["clips"]), 1)
        self.assertGreater(v["clips"][0]["bytes"], 16000)
        self.assertGreater(v["clips"][0]["peak"], 5000)  # the gain
        self.assertEqual(v["asked"], ["print two human tokens"])
        s.cmd("knob 1")
        s.cmd("voice-button right")
        self.assertEqual(m.state()["voice"]["jobs"], [])  # nothing before Print
        s.cmd("voice-button right")
        s.cmd("wait VOICE_DONE 10")
        self.assertEqual([(j["title"], j["copies"], j["printer_id"]) for j in m.state()["voice"]["jobs"]],
                         [("Human", 3, 3), ("Clue", 1, 3)])
        s.cmd("wait VOICE_CLOSED 10")
        s.cmd("expect-screen game")
        s.cmd("expect-life 1 36")

    def test_voice_print_lost_answers_print_once(self):
        m, s, _ = self.voice_in_game()
        s.cmd("voice 500")
        s.cmd("wait VOICE_PROPOSALS 10")
        m.post("/mock/lose-print", {"count": 1})
        s.cmd("voice-button right")
        s.cmd("wait VOICE_RETRY 10")
        self.assertIn("duplicate=true", s.next_line("VOICE_JOB", 15))
        self.assertIn("queued=1", s.next_line("VOICE_DONE", 5))
        self.assertEqual(len(m.state()["voice"]["jobs"]), 1)

    def test_voice_print_unknown_is_retried(self):
        m, s, _ = self.voice_in_game()
        for queued in (True, False):  # whichever it was, one job in the end
            jobs = len(m.state()["voice"]["jobs"])
            s.cmd("voice 500")
            s.cmd("wait VOICE_PROPOSALS 10")
            m.post("/mock/unknown-print", {"count": 1, "queued": queued})
            s.cmd("voice-message")
            s.cmd("voice-button right")  # only leaves the message
            s.cmd("expect-screen voice-review")
            s.cmd("voice-button right")
            self.assertIn("http=503", s.next_line("VOICE_RETRY", 10))
            self.assertIn("duplicate=" + str(queued).lower(), s.next_line("VOICE_JOB", 15))
            self.assertIn("queued=1", s.next_line("VOICE_DONE", 5))
            self.assertEqual(len(m.state()["voice"]["jobs"]), jobs + 1)
            s.cmd("wait VOICE_CLOSED 10")
        m.post("/mock/unknown-print", {"count": 99, "queued": False})  # never finds out
        s.cmd("voice 500")
        s.cmd("wait VOICE_PROPOSALS 10")
        s.cmd("voice-button right")
        self.assertIn("unknown=1", s.next_line("VOICE_DONE", 60))

    def test_voice_print_errors(self):
        m, s, _ = self.voice_in_game()

        def count(route):
            return len([r for r in m.state()["requests"] if r[1].endswith("/voice/" + route)])

        s.cmd("mic silence")
        s.cmd("voice 500")
        self.assertIn("Nothing was heard", s.next_line("VOICE_MESSAGE", 5))
        s.cmd("voice-button right")
        s.cmd("mic broken")
        s.cmd("tap 180 200")
        self.assertIn("Can't listen", s.next_line("VOICE_MESSAGE", 5))
        s.cmd("voice-button right")
        self.assertEqual(count("transcribe"), 0)
        s.cmd("mic tone")
        for n, route in enumerate(("transcribe", "assist"), 1):
            m.post("/mock/fail", {"route": route, "status": 503, "error": f"No {route} now."})
            s.cmd("voice 500")
            self.assertIn(f"No {route} now.", s.next_line("VOICE_MESSAGE", 10))
            time.sleep(1.5)
            self.assertEqual((count("transcribe"), count("assist")), (n, n - 1))  # not repeated
            s.cmd("voice-button right")
            s.cmd("expect-screen game")
        m.post("/mock/voice", {"printers": []})
        s.cmd("voice 500")
        self.assertIn("Pair a printer", s.next_line("VOICE_MESSAGE", 10))
        s.cmd("voice-button left")
        s.cmd("expect-screen voice-listening")
        s.cmd("long")
        s.cmd("expect-screen game")
        self.assertEqual(m.state()["voice"]["jobs"], [])

    def test_voice_print_cancel_drops_the_answer(self):
        m, s, _ = self.voice_in_game()
        m.post("/mock/voice", {"delay": 8})
        s.cmd("voice 500")
        s.cmd("wait VOICE_HEARD 10")
        s.cmd("sleep 300")
        started = time.time()
        s.cmd("swipe-right")
        s.cmd("expect-screen game")
        s.cmd("wait VOICE_LATE 5")  # the connection is dropped, not waited for
        self.assertLess(time.time() - started, 5)
        s.cmd("expect-screen game")

    def test_no_voice_print_without_the_flag(self):
        m, s, _ = self.paired_in_game()
        s.cmd("tap 180 200")
        s.cmd("expect-screen game")
        s.cmd("sleep 300")
        self.assertEqual(s.has("VOICE_"), [])

    def test_render_and_layouts(self):
        m, s, gid = self.paired_in_game(players=12)
        out = os.path.join(self._td.name, "game.png")
        s.cmd(f"render {out}")
        with open(out, "rb") as f:
            self.assertEqual(f.read(8), b"\x89PNG\r\n\x1a\n")
            plain = f.read()
        s.cmd("battery 3840")
        s.cmd(f"render {out}")
        with open(out, "rb") as f:
            self.assertNotEqual(f.read()[8:], plain)
        s.cmd("battery off")
        s.cmd(f"render {out}")
        with open(out, "rb") as f:
            self.assertEqual(f.read()[8:], plain)
        lines = s.cmd("ascii")
        self.assertGreater(len([l for l in lines if "@" in l]), 5)
        d = os.path.join(self._td.name, "layouts")
        os.mkdir(d)
        import subprocess
        p = subprocess.run([simdriver.SIM, "--layouts", d], capture_output=True, text=True, timeout=60)
        self.assertEqual(p.returncode, 0, p.stderr)
        self.assertEqual(len([f for f in os.listdir(d) if f.endswith(".png")]), 12)


if __name__ == "__main__":
    unittest.main()
