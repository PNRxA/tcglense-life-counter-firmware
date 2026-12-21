#!/usr/bin/env python3
"""The simulator (lib/tcgd_core on the host) against a REAL TCGLense API.

    python3 tools/live_e2e.py --server http://127.0.0.1:18080 \\
        --email e2e@tcglense.test --password password123

The API must run with LIFE_DEVICES_ENABLED=true (and, for the seeded account,
SEED_DUMMY_DATA=true). This script plays the signed-in user through the
normal session API - approving the pairing, changing life in "the app",
finishing, deleting, unpairing - and lifesim plays the device. Every step
checks the server's own view (GET /api/tools/mtg/life/sessions/{id}).
Stdlib only. Exit 0 = every step passed.
"""
import argparse
import json
import os
import sys
import tempfile
import time
import urllib.error
import urllib.request

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import simdriver  # noqa: E402
from simdriver import fields  # noqa: E402


class Api:
    def __init__(self, base):
        self.base = base.rstrip("/")
        self.token = None

    def call(self, method, path, body=None, expect=None):
        data = None if body is None else json.dumps(body).encode()
        req = urllib.request.Request(self.base + path, data=data, method=method)
        req.add_header("Accept", "application/json")
        if data is not None:
            req.add_header("Content-Type", "application/json")
        if self.token:
            req.add_header("Authorization", "Bearer " + self.token)
        try:
            with urllib.request.urlopen(req, timeout=30) as r:
                status, raw = r.status, r.read()
        except urllib.error.HTTPError as e:
            status, raw = e.code, e.read()
        out = json.loads(raw) if raw else None
        if expect is not None and status != expect:
            raise AssertionError(f"{method} {path} -> {status} (expected {expect}): {raw[:300]!r}")
        return status, out


STEPS = []


def step(name):
    def deco(fn):
        STEPS.append((name, fn))
        return fn
    return deco


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--server", required=True)
    ap.add_argument("--email", default="e2e@tcglense.test")
    ap.add_argument("--password", default="password123")
    ap.add_argument("--echo", action="store_true", help="show lifesim's output")
    args = ap.parse_args()

    simdriver.build_sim()
    api = Api(args.server)
    _, me = api.call("POST", "/api/auth/login", {"email": args.email, "password": args.password}, expect=200)
    api.token = me["access_token"]
    print(f"signed in as {args.email}")
    _, cfg = api.call("GET", "/api/config", expect=200)
    if not cfg.get("life_devices_enabled"):
        sys.exit("the server says life_devices_enabled=false - start it with LIFE_DEVICES_ENABLED=true")

    td = tempfile.mkdtemp(prefix="lifesim-live-")
    sim = simdriver.Sim(args.server, os.path.join(td, "state.json"), echo=args.echo)
    ctx = {}
    life = "/api/tools/mtg/life/sessions"

    def session(gid):
        return api.call("GET", f"{life}/{gid}", expect=200)[1]

    def seats(gid):
        return session(gid)["session"]["players"]

    def lives(gid):
        return [p["life"] for p in seats(gid)]

    @step("pair: device shows a code, the user approves it on /life-devices/pair")
    def _():
        pair = fields(sim.next_line("PAIR ", 30))
        assert pair["url"].endswith("/life-devices/pair?code=" + pair["code"]), pair
        _, prev = api.call("POST", "/api/life-devices/pairing/preview", {"code": pair["code"]}, expect=200)
        assert prev.get("model") == "lifesim", prev
        _, dev = api.call("POST", "/api/life-devices/pairing/approve",
                          {"code": pair["code"], "name": "Sim table"}, expect=201)
        ctx["device_id"] = dev["id"]
        ok = fields(sim.next_line("APPROVED", 30))
        assert ok["device_id"] == str(dev["id"]) and ok["name"] == "Sim table", ok
        return f"code {pair['code']} -> device {dev['id']}"

    @step("list: the device lists the account's active games")
    def _():
        g = fields(sim.next_line("GAMES", 30))
        _, listed = api.call("GET", "/api/life-devices", expect=200)
        dev = [d for d in listed["devices"] if d["id"] == ctx["device_id"]][0]
        assert dev["online"] is True and dev["last_seen_at"], dev
        return f"n={g['n']}; the app shows the device online"

    @step("start: New game, 4 players, 40 life, Commander")
    def _():
        sim.cmd("new-game 4 40 Commander")
        gid = int(fields(sim.next_line("STARTED", 30))["game"])
        ctx["game"] = gid
        s = session(gid)["session"]
        assert len(s["players"]) == 4 and s["starting_life"] == 40 and s["status"] == "active", s
        assert (s["format"] or "").lower() == "commander", s
        return f"game {gid}"

    @step("write: seat 3 turned -3 -> one coalesced change on the server")
    def _():
        gid = ctx["game"]
        sim.cmd("turn 2 -3")
        sim.cmd("expect-life 2 37")
        w = fields(sim.next_line("WRITE", 30))
        assert (w["http"], w["result"], w["duplicate"], w["delta"]) == ("200", "applied", "false", "-3"), w
        assert lives(gid) == [40, 40, 37, 40], lives(gid)
        evs = [e for e in session(gid)["events"] if e["delta"] != 0]
        assert len(evs) == 1 and evs[0]["delta"] == -3 and evs[0]["kind"] == "adjust", evs
        return f"change_id {w['change_id']}, event {evs[0]['id']}"

    @step("retry: a lost answer is resent byte for byte and deduplicated by change_id")
    def _():
        gid = ctx["game"]
        sim.cmd("lose-response 1")
        sim.cmd("turn 3 2")
        first = fields(sim.next_line("WRITE", 30))
        assert first["result"] == "retry", first
        second = fields(sim.next_line("WRITE", 30))
        assert second["change_id"] == first["change_id"], (first, second)
        assert (second["result"], second["duplicate"]) == ("applied", "true"), second
        assert lives(gid) == [40, 40, 37, 42], lives(gid)
        evs = [e for e in session(gid)["events"] if e["player_id"] == seats(gid)[3]["id"]]
        assert len(evs) == 1 and evs[0]["delta"] == 2, evs
        return f"change_id {first['change_id']} applied once, the retry answered duplicate=true"

    @step("long poll: a change made in the app reaches the device")
    def _():
        gid = ctx["game"]
        pid = seats(gid)[0]["id"]
        time.sleep(1.0)  # let the poll park on the current version
        t0 = time.time()
        api.call("POST", f"{life}/{gid}/players/{pid}/life", {"delta": -7}, expect=200)
        while True:
            line = sim.next_line("GAME ", 15)
            if "src=poll" in line and "lives=33,40,37,42" in line:
                break
        sim.cmd("expect-life 0 33")
        return f"arrived after {time.time() - t0:.2f}s"

    @step("compose: device and app deltas on one seat both count")
    def _():
        gid = ctx["game"]
        pid = seats(gid)[1]["id"]
        sim.cmd("wifi down")
        sim.cmd("turn 1 5")
        sim.cmd("sleep 900")
        sim.cmd("expect-unsent 1")
        api.call("POST", f"{life}/{gid}/players/{pid}/life", {"delta": -10}, expect=200)
        sim.cmd("wifi up")
        w = fields(sim.next_line("WRITE", 30))
        assert w["result"] == "applied", w
        assert lives(gid)[1] == 35, lives(gid)  # 40 - 10 + 5
        sim.cmd("sleep 500")
        sim.cmd("expect-life 1 35")
        return "40 - 10 (app) + 5 (device, sent after reconnecting) = 35"

    @step("finish: finished in the app while a change is buffered")
    def _():
        gid = ctx["game"]
        winner = seats(gid)[3]["id"]
        sim.cmd("wifi down")
        sim.cmd("turn 0 -2")
        sim.cmd("sleep 900")
        api.call("POST", f"{life}/{gid}/finish", {"winner_player_id": winner}, expect=200)
        sim.cmd("wifi up")
        fin = fields(sim.next_line("FINISHED", 30))
        assert fin["results"] == "loss,loss,loss,win", fin
        dropped = [l for l in sim.lines if l.startswith("DROPPED")]
        assert dropped, "the buffered change was not reported as dropped"
        assert lives(gid) == [33, 35, 37, 42], lives(gid)  # the -2 never applied
        writes = [l for l in sim.lines if l.startswith("WRITE") and "http=409" in l]
        how = "409 game_finished on the write" if writes else "the poll saw the finish first"
        sim.cmd("expect-screen finished")
        return f"{how}; {dropped[-1]}"

    @step("rematch: from the finished screen")
    def _():
        sim.cmd("rematch")
        gid = int(fields(sim.next_line("STARTED", 30))["game"])
        assert gid != ctx["game"]
        assert lives(gid) == [40, 40, 40, 40], lives(gid)
        ctx["rematch"] = gid
        return f"game {gid}"

    @step("delete: the game deleted in the app sends the device back to the list")
    def _():
        gid = ctx["rematch"]
        api.call("DELETE", f"{life}/{gid}", expect=204)
        sim.next_line(f"GAME_GONE game={gid}", 30)
        sim.cmd("expect-screen picker")
        return "GAME_GONE -> picker"

    @step("pick: a game started in the app is listed and opened")
    def _():
        _, d = api.call("POST", life, {"name": "Friday pod", "starting_life": 20,
                                       "players": [{"name": "Ana"}, {"name": "Bo"}]}, expect=None)
        gid = d["session"]["id"]
        sim.cmd("sleep 16000")  # the list refreshes every 15 s while shown
        sim.cmd(f"select {gid}")
        sim.cmd("expect-screen game")
        sim.cmd("turn 1 -4")
        w = fields(sim.next_line("WRITE", 30))
        assert w["result"] == "applied" and lives(gid) == [20, 16], lives(gid)
        ctx["picked"] = gid
        return f"game {gid} 'Friday pod' opened from the list, seat 2 -> 16"

    @step("409: a buffered write meets a game finished in the app (poll held back)")
    def _():
        gid = ctx["picked"]
        sim.cmd("poll off")  # so the write, not the poll, is first to see the finish
        # The poll already parked on the server ends with this app-side change;
        # no new one is sent while the channel is held back.
        api.call("POST", f"{life}/{gid}/players/{seats(gid)[1]['id']}/life", {"delta": 1}, expect=200)
        while "src=poll" not in sim.next_line("GAME ", 30):
            pass
        sim.cmd("wifi down")
        sim.cmd("turn 0 3")
        sim.cmd("sleep 900")
        api.call("POST", f"{life}/{gid}/finish", {"winner_player_id": None}, expect=200)
        sim.cmd("wifi up")
        w = fields(sim.next_line("WRITE", 30))
        assert (w["http"], w["result"]) == ("409", "dropped-game"), w
        d = fields(sim.next_line("DROPPED", 10))
        assert d.get("code") == "game_finished" and d["delta"] == "3", d
        fin = fields(sim.next_line("FINISHED", 30))  # after the re-read
        assert fin["results"] == "draw,draw", fin
        assert lives(gid) == [20, 17], lives(gid)  # the device's +3 never applied
        sim.cmd("poll on")
        sim.cmd("expect-screen finished")
        sim.cmd("back")
        return "409 game_finished -> dropped -> re-read -> results shown"

    @step("unpair: removing the device in the app wipes the token; it pairs again")
    def _():
        api.call("DELETE", f"/api/life-devices/{ctx['device_id']}", expect=204)
        sim.next_line("UNAUTHORIZED", 60)
        assert not os.path.exists(os.path.join(td, "state.json"))
        sim.next_line("PAIR ", 30)
        return "401 -> credential wiped -> new pairing code"

    passed = 0
    for name, fn in STEPS:
        try:
            detail = fn()
            passed += 1
            print(f"PASS  {name}" + (f"  [{detail}]" if detail else ""), flush=True)
        except Exception as e:  # noqa: BLE001
            print(f"FAIL  {name}: {type(e).__name__}: {e}", flush=True)
            break
    sim.close()
    print(f"{passed}/{len(STEPS)} steps passed")
    return 0 if passed == len(STEPS) else 1


if __name__ == "__main__":
    sys.exit(main())
