#!/usr/bin/env python3
"""A tiny stand-in for the TCGLense life-counter *device* API (Python 3 stdlib only).

It implements the device protocol the firmware speaks, so the firmware and
the host simulator (tools/sim, built by tools/build_sim.sh) can be exercised
without a TCGLense instance:

    POST /api/life-devices/device/pair
    POST /api/life-devices/device/token
    GET  /api/life-devices/device/games?limit=1..20
    POST /api/life-devices/device/games
    GET  /api/life-devices/device/games/{id}?since=&wait=0..25
    POST /api/life-devices/device/games/{id}/players/{player_id}/life

and, with --voice (or after /mock/voice), voice prints - every clip is heard as
the same words, and the "assistant" always proposes the same prints:

    POST /api/life-devices/device/games/{id}/voice/transcribe   (audio/pcm)
    POST /api/life-devices/device/games/{id}/voice/assist
    POST /api/life-devices/device/voice/proposals/{id}/print

plus /mock/* admin routes that play the part of the signed-in user and of
trouble on the wire:

    POST /mock/approve           {"code": "ABCD-EFGH", "name": "Kitchen table"}
    POST /mock/games             {"player_count": 4, "starting_life": 40, "name": "Friday"}
    POST /mock/games/{id}/life   {"player_id": 101, "delta": -3}   (a change made "in the app")
    POST /mock/games/{id}/finish {"winner_player_id": 101 | null, "hide_from_poll": 3}
                                 (hide_from_poll: long polls don't see it for N s)
    POST /mock/games/{id}/delete {}
    POST /mock/games/{id}/remove-seat {"player_id": 102}
    POST /mock/revoke            {}  -> every device token stops working (401)
    POST /mock/fail              {"route": "life", "status": 503, "count": 2}
                                 (next N requests to that route answer `status`;
                                  route: pair|token|games|start|game|life|
                                  transcribe|assist|print; optional "error", "code",
                                  "retry_after", and "bare": true for a proxy's error page)
    POST /mock/lose-response     {"count": 1}  next N life writes are APPLIED, then the
                                 connection is closed without an answer (a lost response)
    POST /mock/lose-print        {"count": 1}  the same for voice prints
    POST /mock/unknown-print     {"count": 1, "queued": true}  the next prints answer 503
                                 print_unknown, having queued the job or not
    POST /mock/voice             any of {"enabled": true, "text": "...", "message": "...",
                                 "delay": 2 (seconds the assistant thinks),
                                 "printers": [{"id", "name", "online"}],
                                 "proposals": [{"title", "detail", "copies"}]}
    GET  /mock/state             -> pairings, devices, games, events, request log,
                                 voice: clips, proposals, jobs

It is NOT the real server: no database, no users, and only the validation the
device can observe. The contract lives in TCGLense's docs/api-contracts.md,
section "Life-counter devices API contract".

Run:  python3 tools/mock_server.py --port 18080 --auto-approve 2
"""
from __future__ import annotations

import argparse
import hashlib
import json
import re
import secrets
import struct
import sys
import threading
import time
from datetime import datetime, timezone
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import parse_qs, urlparse

ALPHABET = "ABCDEFGHJKLMNPQRSTUVWXYZ23456789"
DEVICE = "/api/life-devices/device"
CHANGE_ID_RE = re.compile(r"^[A-Za-z0-9_-]{8,64}$")


VOICE_MAX_BYTES = 512 * 1024
VOICE = {
    "text": "print two human tokens",
    "message": "Two 1/1 white Human tokens.",
    "delay": 0,
    "printers": [{"id": 3, "name": "Kitchen", "online": True}],
    "proposals": [{"title": "Human", "detail": "Token Creature \u2014 Human 1/1 (TMOM 1)", "copies": 2}],
}


def norm_code(code: str) -> str:
    return re.sub(r"[-\s]", "", code or "").upper()


def now_iso() -> str:
    return datetime.now(timezone.utc).strftime("%Y-%m-%dT%H:%M:%S.%f")[:-3] + "Z"


class State:
    def __init__(self, args):
        self.args = args
        self.lock = threading.Condition()
        self.pairings = {}  # secret -> dict
        self.devices = {}  # token -> {id, name, revoked}
        self.games = {}  # id -> game dict (without version)
        self.events = []  # {id, game_id, player_id, delta, change_id, source}
        self.changes = {}  # (device_id, change_id) -> (game_id, player_id, event_id)
        self.next_game = 41
        self.next_player = 100
        self.next_device = 1
        self.next_event = 500
        self.fail = {}  # route -> [status, count]
        self.lose_responses = 0
        self.token_calls = 0
        self.requests = []
        self.voice = dict(VOICE, enabled=args.voice)
        self.lose_prints = 0
        self.unknown_prints = [0, True]  # how many, whether they queue the job
        self.clips = []  # {bytes, peak, device_id} of every accepted recording
        self.asked = []  # every request to the assistant
        self.proposals = {}  # id -> {device_id, title, job}
        self.jobs = []  # {id, proposal, title, printer_id, copies}

    # ---- games --------------------------------------------------------------
    def new_game(self, count, starting_life=20, name=None, fmt=None, players=None):
        self.next_game += 1
        gid = self.next_game
        seats = []
        for i in range(count):
            self.next_player += 1
            p = (players[i] if players else {})
            seats.append({"id": self.next_player, "position": i,
                          "name": p.get("name") or f"Player {i + 1}",
                          "life": starting_life, "starting_life": starting_life,
                          "rotation": 0, "result": "none"})
        self.games[gid] = {"id": gid, "name": name, "format": fmt, "status": "active",
                           "starting_life": starting_life, "started_at": now_iso(),
                           "finished_at": None, "players": seats, "deleted": False}
        self.lock.notify_all()
        return gid

    def view(self, gid):
        g = self.games[gid]
        body = {k: v for k, v in g.items() if k not in ("deleted", "hidden_version", "hidden_until")}
        digest = hashlib.sha256(json.dumps(body, sort_keys=True).encode()).hexdigest()[:16]
        return {"id": g["id"], "version": digest, **{k: v for k, v in body.items() if k != "id"}}

    def live(self, gid):
        g = self.games.get(gid)
        return g if g and not g["deleted"] else None

    def apply(self, gid, pid, delta, change_id=None, source="device", device_id=None):
        g = self.games[gid]
        seat = next(p for p in g["players"] if p["id"] == pid)
        before = seat["life"]
        seat["life"] = max(-9999, min(9999, before + delta))
        self.next_event += 1
        self.events.append({"id": self.next_event, "game_id": gid, "player_id": pid,
                            "delta": seat["life"] - before, "change_id": change_id,
                            "source": source, "device_id": device_id})
        self.lock.notify_all()
        return self.next_event


def parse_args(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--host", default="127.0.0.1")
    ap.add_argument("--port", type=int, default=18080)
    ap.add_argument("--public-url", default=None, help="base URL put into verification_url")
    ap.add_argument("--auto-approve", type=float, default=None, metavar="SECS",
                    help="approve every pairing this many seconds after /pair")
    ap.add_argument("--interval", type=int, default=5, help="/token poll interval sent to the device")
    ap.add_argument("--pair-ttl", type=float, default=600, help="server-side pairing lifetime (s)")
    ap.add_argument("--advertised-ttl", type=int, default=None, help="expires_in sent (default = pair-ttl)")
    ap.add_argument("--rate-limit-every", type=int, default=0, help="every Nth /token call answers 429")
    ap.add_argument("--demo-games", type=int, default=0, help="start N 4-seat games at boot")
    ap.add_argument("--voice", action="store_true", help="offer voice prints (voice_print: true)")
    ap.add_argument("--quiet", action="store_true")
    return ap.parse_args(argv)


def make_server(args):
    st = State(args)
    for _ in range(args.demo_games):
        st.new_game(4, 40, fmt="commander")

    class H(BaseHTTPRequestHandler):
        protocol_version = "HTTP/1.1"
        server_version = "lifecounter-mock/1"

        def log_message(self, fmt, *a):
            if not args.quiet:
                sys.stderr.write("mock: " + (fmt % a) + "\n")

        # ---- plumbing --------------------------------------------------------
        def body(self):
            n = int(self.headers.get("Content-Length") or 0)
            if n > 4096:
                return "too_big"
            raw = self.rfile.read(n) if n else b""
            if not raw:
                return {}
            try:
                v = json.loads(raw)
            except ValueError:
                return None
            return v

        def send(self, status, obj=None, headers=None):
            data = b"" if obj is None else json.dumps(obj).encode()
            self.send_response(status)
            self.send_header("Cache-Control", "no-store")
            if obj is not None:
                self.send_header("Content-Type", "application/json")
            self.send_header("Content-Length", str(len(data)))
            for k, v in (headers or {}).items():
                self.send_header(k, v)
            self.end_headers()
            self.wfile.write(data)

        def err(self, status, msg, code=None):
            o = {"error": msg}
            if code:
                o["code"] = code
            self.send(status, o)

        def device(self):
            auth = self.headers.get("Authorization", "")
            if not auth.startswith("Bearer tcgd_"):
                return None
            d = st.devices.get(auth[len("Bearer "):])
            return d if d and not d["revoked"] else None

        def injected(self, route):
            f = st.fail.get(route)
            if f and f[1] > 0:
                f[1] -= 1
                extra = f[2]
                if extra.get("bare"):
                    self.send(f[0])
                    return True
                o = {"error": extra.get("error", "slow down" if f[0] == 429 else "injected failure")}
                if extra.get("code"):
                    o["code"] = extra["code"]
                self.send(f[0], o, {"Retry-After": str(extra.get("retry_after", 1))} if f[0] == 429 else None)
                return True
            return False

        # ---- routes ------------------------------------------------------------
        def do_GET(self):
            u = urlparse(self.path)
            q = parse_qs(u.query)
            st.requests.append(["GET", u.path])
            if u.path == "/mock/state":
                with st.lock:
                    return self.send(200, {
                        "pairings": [{k: v for k, v in p.items()} for p in st.pairings.values()],
                        "devices": [{"id": d["id"], "name": d["name"], "revoked": d["revoked"]}
                                    for d in st.devices.values()],
                        "games": [st.view(g) | {"deleted": st.games[g]["deleted"]} for g in st.games],
                        "events": st.events, "requests": st.requests[-200:],
                        "voice": {"clips": st.clips, "asked": st.asked, "proposals": st.proposals,
                                  "jobs": st.jobs}})
            if u.path == DEVICE + "/games":
                if self.injected("games"):
                    return
                if not self.device():
                    return self.err(401, "unauthorized")
                limit = max(1, min(20, int((q.get("limit") or ["10"])[0])))
                with st.lock:
                    act = [g for g in st.games.values() if not g["deleted"] and g["status"] == "active"]
                    act.sort(key=lambda g: (g["started_at"], g["id"]), reverse=True)
                    return self.send(200, {"games": [st.view(g["id"]) for g in act[:limit]],
                                           "voice_print": st.voice["enabled"]})
            m = re.fullmatch(DEVICE + r"/games/(\d+)", u.path)
            if m:
                if self.injected("game"):
                    return
                if not self.device():
                    return self.err(401, "unauthorized")
                gid = int(m.group(1))
                since = (q.get("since") or [None])[0]
                wait = max(0, min(25, int((q.get("wait") or ["0"])[0])))
                deadline = time.time() + wait
                with st.lock:
                    while True:
                        if not self.device():
                            return self.err(401, "unauthorized")
                        if not st.live(gid):
                            return self.err(404, "not found")
                        v = st.view(gid)
                        g = st.games[gid]
                        if since is not None and since == g.get("hidden_version") and \
                                time.time() < g.get("hidden_until", 0):
                            v = dict(v, version=since)  # pretend nothing changed yet
                        if since is None or since != v["version"]:
                            return self.send(200, {"changed": True, "game": v})
                        left = deadline - time.time()
                        if left <= 0:
                            return self.send(200, {"changed": False, "game": None})
                        st.lock.wait(min(left, 1.0))
            return self.err(404, "not found")

        def do_POST(self):
            u = urlparse(self.path)
            st.requests.append(["POST", u.path])
            m = re.fullmatch(DEVICE + r"/games/(\d+)/voice/transcribe", u.path)
            if m:
                return self.transcribe(int(m.group(1)))
            b = self.body()
            if b == "too_big":
                return self.err(400, "body too large")
            if b is None:
                return self.err(400, "bad JSON")
            if u.path.startswith("/mock/"):
                return self.admin(u.path, b)
            if u.path == DEVICE + "/pair":
                if self.injected("pair"):
                    return
                code = "".join(secrets.choice(ALPHABET) for _ in range(8))
                secret = secrets.token_hex(32)
                public = args.public_url or f"http://{self.headers.get('Host')}"
                with st.lock:
                    st.pairings[secret] = {"code": code, "created": time.time(), "approved": None,
                                           "name": None, "exchanged": False,
                                           "model": b.get("model"), "firmware": b.get("firmware")}
                if args.auto_approve is not None:
                    threading.Timer(args.auto_approve, lambda: approve(code, "Mock table")).start()
                return self.send(200, {"device_secret": secret,
                                       "user_code": code[:4] + "-" + code[4:],
                                       "verification_url": f"{public}/life-devices/pair?code={code[:4]}-{code[4:]}",
                                       "expires_in": args.advertised_ttl or int(args.pair_ttl),
                                       "interval": args.interval})
            if u.path == DEVICE + "/token":
                if self.injected("token"):
                    return
                st.token_calls += 1
                if args.rate_limit_every and st.token_calls % args.rate_limit_every == 0:
                    return self.send(429, {"error": "slow down"}, {"Retry-After": "1"})
                with st.lock:
                    p = st.pairings.get(b.get("device_secret", ""))
                    if not p or p["exchanged"]:
                        return self.err(401, "unknown pairing")
                    t0 = p["approved"] or p["created"]
                    if time.time() - t0 > args.pair_ttl:
                        return self.err(401, "expired")
                    if not p["approved"]:
                        return self.send(200, {"status": "pending"})
                    p["exchanged"] = True
                    token = "tcgd_" + secrets.token_hex(32)
                    did = st.next_device
                    st.next_device += 1
                    st.devices[token] = {"id": did, "name": p["name"], "revoked": False}
                    return self.send(200, {"status": "approved", "token": token, "device_id": did,
                                           "name": p["name"]})
            if u.path == DEVICE + "/games":
                if self.injected("start"):
                    return
                if not self.device():
                    return self.err(401, "unauthorized")
                pc, fg = b.get("player_count"), b.get("from_game_id")
                if (pc is None) == (fg is None):
                    return self.err(422, "exactly one of player_count / from_game_id")
                life = b.get("starting_life")
                if life is not None and not (isinstance(life, int) and 1 <= life <= 9999):
                    return self.err(422, "starting_life out of range")
                fmt = b.get("format")
                if fmt is not None and len(fmt) > 50:
                    return self.err(422, "format too long")
                with st.lock:
                    if fg is not None:
                        old = st.live(fg)
                        if not old:
                            return self.err(404, "not found")
                        gid = st.new_game(len(old["players"]), life or old["starting_life"],
                                          old["name"], fmt or old["format"], old["players"])
                    else:
                        if not (isinstance(pc, int) and 1 <= pc <= 12):
                            return self.err(422, "player_count out of range")
                        gid = st.new_game(pc, life or 20, None, fmt)
                    return self.send(201, {"game": st.view(gid)})
            m = re.fullmatch(DEVICE + r"/games/(\d+)/players/(\d+)/life", u.path)
            if m:
                if self.injected("life"):
                    return
                dev = self.device()
                if not dev:
                    return self.err(401, "unauthorized")
                delta, cid = b.get("delta"), b.get("change_id")
                if not isinstance(delta, int) or isinstance(delta, bool) or delta == 0 or abs(delta) > 1000:
                    return self.err(422, "bad delta")
                if not isinstance(cid, str) or not CHANGE_ID_RE.match(cid):
                    return self.err(422, "bad change_id")
                gid, pid = int(m.group(1)), int(m.group(2))
                with st.lock:
                    g = st.live(gid)
                    if not g:
                        return self.err(404, "not found")
                    if g["status"] == "finished":
                        return self.err(409, "game finished", "game_finished")
                    if not any(p["id"] == pid for p in g["players"]):
                        return self.err(404, "not found")
                    key = (dev["id"], cid)
                    if key in st.changes:
                        og, op, ev = st.changes[key]
                        if (og, op) != (gid, pid):
                            return self.err(422, "change_id reused", "change_id_reused")
                        return self.send(200, {"duplicate": True, "event_id": ev, "game": st.view(gid)})
                    ev = st.apply(gid, pid, delta, cid, "device", dev["id"])
                    st.changes[key] = (gid, pid, ev)
                    if st.lose_responses > 0:
                        st.lose_responses -= 1
                        self.close_connection = True
                        self.connection.shutdown(2)
                        return
                    return self.send(200, {"duplicate": False, "event_id": ev, "game": st.view(gid)})
            m = re.fullmatch(DEVICE + r"/games/(\d+)/voice/assist", u.path)
            if m:
                return self.assist(int(m.group(1)), b)
            m = re.fullmatch(DEVICE + r"/voice/proposals/([A-Za-z0-9_-]{1,64})/print", u.path)
            if m:
                return self.voice_print(m.group(1), b)
            return self.err(404, "not found")

        # ---- voice prints ------------------------------------------------------
        def voice_gate(self, route, gid=None):
            """The device, or None once the refusal has been sent."""
            if not st.voice["enabled"]:
                self.err(404, "not found")
                return None
            if self.injected(route):
                return None
            dev = self.device()
            if not dev:
                self.err(401, "unauthorized")
                return None
            with st.lock:
                if gid is not None and not st.live(gid):
                    self.err(404, "not found")
                    return None
            if gid is not None and not st.voice["printers"]:
                self.err(409, "Pair a printer in TCGLense first.", "no_printer")
                return None
            return dev

        def transcribe(self, gid):
            n = int(self.headers.get("Content-Length") or 0)
            if n > VOICE_MAX_BYTES:
                self.close_connection = True
                return self.err(413, "The recording is too long.")
            raw = self.rfile.read(n)
            dev = self.voice_gate("transcribe", gid)
            if not dev:
                return
            if self.headers.get("Content-Type") != "audio/pcm" or n % 2 or n < 3200:
                return self.err(422, "That isn't a usable recording.")
            peak = max(abs(v) for v in struct.unpack(f"<{n // 2}h", raw))
            with st.lock:
                st.clips.append({"bytes": n, "peak": peak, "device_id": dev["id"]})
            return self.send(200, {"text": st.voice["text"]})

        def assist(self, gid, b):
            dev = self.voice_gate("assist", gid)
            if not dev:
                return
            ask = b.get("request")
            if not isinstance(ask, str) or not 1 <= len(ask) <= 500:
                return self.err(422, "bad request")
            v = dict(st.voice)
            time.sleep(v["delay"])
            out = []
            with st.lock:
                st.asked.append(ask)
                for p in v["proposals"]:
                    pid = secrets.token_urlsafe(12)
                    st.proposals[pid] = {"device_id": dev["id"], "title": p["title"], "job": None}
                    out.append({"id": pid, "title": p["title"], "detail": p.get("detail", ""),
                                "copies": p.get("copies", 1)})
            return self.send(200, {"message": v["message"], "printers": v["printers"], "proposals": out})

        def voice_print(self, pid, b):
            dev = self.voice_gate("print")
            if not dev:
                return
            printer, copies = b.get("printer_id"), b.get("copies")
            if not isinstance(copies, int) or not 1 <= copies <= 10:
                return self.err(422, "copies out of range")
            with st.lock:
                p = st.proposals.get(pid)
                if not p or p["device_id"] != dev["id"]:
                    return self.err(404, "That proposal has expired. Ask again.", "proposal_expired")
                if p["job"]:
                    return self.send(200, {"duplicate": True, "job_id": p["job"]})
                if not any(x["id"] == printer for x in st.voice["printers"]):
                    return self.err(404, "not found")
                unknown = st.unknown_prints[0] > 0
                if unknown:
                    st.unknown_prints[0] -= 1
                    if not st.unknown_prints[1]:
                        return self.err(503, "it may or may not print", "print_unknown")
                p["job"] = 41 + len(st.jobs)
                st.jobs.append({"id": p["job"], "proposal": pid, "title": p["title"],
                                "printer_id": printer, "copies": copies})
                if unknown:
                    return self.err(503, "it may or may not print", "print_unknown")
                if st.lose_prints > 0:
                    st.lose_prints -= 1
                    self.close_connection = True
                    self.connection.shutdown(2)
                    return
                return self.send(200, {"duplicate": False, "job_id": p["job"]})

        def admin(self, path, b):
            with st.lock:
                if path == "/mock/approve":
                    ok = approve(b.get("code", ""), b.get("name", "Mock table"))
                    return self.send(200 if ok else 404, {"ok": ok})
                if path == "/mock/games":
                    gid = st.new_game(int(b.get("player_count", 4)), int(b.get("starting_life", 40)),
                                      b.get("name"), b.get("format"))
                    return self.send(201, {"game": st.view(gid)})
                if path == "/mock/revoke":
                    for d in st.devices.values():
                        d["revoked"] = True
                    st.lock.notify_all()
                    return self.send(200, {"ok": True})
                if path == "/mock/fail":
                    st.fail[b["route"]] = [int(b.get("status", 503)), int(b.get("count", 1)), b]
                    return self.send(200, {"ok": True})
                if path == "/mock/lose-response":
                    st.lose_responses = int(b.get("count", 1))
                    return self.send(200, {"ok": True})
                if path == "/mock/lose-print":
                    st.lose_prints = int(b.get("count", 1))
                    return self.send(200, {"ok": True})
                if path == "/mock/unknown-print":
                    st.unknown_prints = [int(b.get("count", 1)), bool(b.get("queued", True))]
                    return self.send(200, {"ok": True})
                if path == "/mock/voice":
                    st.voice.update(b)
                    return self.send(200, {"ok": True})
                m = re.fullmatch(r"/mock/games/(\d+)/(life|finish|delete|remove-seat)", path)
                if m:
                    gid = int(m.group(1))
                    g = st.live(gid)
                    if not g:
                        return self.err(404, "not found")
                    act = m.group(2)
                    if act == "life":
                        if g["status"] != "active":
                            return self.err(409, "finished")
                        ev = st.apply(gid, int(b["player_id"]), int(b["delta"]), source="app")
                        return self.send(200, {"event_id": ev, "game": st.view(gid)})
                    if act == "finish":
                        if g["status"] != "active":
                            return self.err(409, "finished")
                        if b.get("hide_from_poll"):
                            # Long polls keep answering "unchanged" for a few seconds,
                            # so a write reaches the finished game first (409 path).
                            g["hidden_version"] = st.view(gid)["version"]
                            g["hidden_until"] = time.time() + float(b["hide_from_poll"])
                        w = b.get("winner_player_id")
                        for p in g["players"]:
                            p["result"] = "draw" if w is None else ("win" if p["id"] == w else "loss")
                        g["status"], g["finished_at"] = "finished", now_iso()
                    elif act == "delete":
                        g["deleted"] = True
                    else:
                        g["players"] = [p for p in g["players"] if p["id"] != int(b["player_id"])]
                        for i, p in enumerate(g["players"]):
                            p["position"] = i
                    st.lock.notify_all()
                    return self.send(200, {"game": st.view(gid) if not g["deleted"] else None})
            return self.err(404, "not found")

    def approve(code, name):
        with st.lock:
            for p in st.pairings.values():
                if p["code"] == norm_code(code) and not p["approved"] and \
                        time.time() - p["created"] <= args.pair_ttl:
                    p["approved"], p["name"] = time.time(), name
                    return True
        return False

    srv = ThreadingHTTPServer((args.host, args.port), H)
    srv.daemon_threads = True
    srv.state = st
    return srv


def main():
    args = parse_args()
    srv = make_server(args)
    print(f"mock life-counter API on http://{args.host}:{srv.server_address[1]}", flush=True)
    try:
        srv.serve_forever()
    except KeyboardInterrupt:
        pass


if __name__ == "__main__":
    main()
