"""Drive tools/sim's lifesim over --stdin from Python (stdlib only).

Used by tools/test_tools.py (against tools/mock_server.py) and
tools/live_e2e.py (against a real TCGLense API).
"""
import os
import queue
import shlex
import subprocess
import sys
import threading
import time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SIM = os.path.join(ROOT, ".pio", "sim", "lifesim")


def build_sim():
    """Build .pio/sim/lifesim from lib/tcgd_core (tools/build_sim.sh)."""
    subprocess.run([os.path.join(ROOT, "tools", "build_sim.sh")], check=True, cwd=ROOT,
                   stdout=subprocess.DEVNULL)
    return SIM


class Sim:
    def __init__(self, server, state_file, echo=False, args=()):
        self.echo = echo
        self.p = subprocess.Popen([SIM, "--server", server, "--state-file", state_file, "--stdin", "--quiet",
                                   "--keep-going", *args],
                                  stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                                  text=True, bufsize=1)
        self.lines = []  # every stdout line, in order
        self.q = queue.Queue()
        threading.Thread(target=self._read, daemon=True).start()
        threading.Thread(target=self._drain_err, daemon=True).start()

    def _read(self):
        for line in self.p.stdout:
            line = line.rstrip("\n")
            if self.echo:
                print("  sim| " + line, flush=True)
            self.lines.append(line)
            self.q.put(line)
        self.q.put(None)

    def _drain_err(self):
        for line in self.p.stderr:
            if self.echo:
                print("  sim! " + line.rstrip(), flush=True)

    def next_line(self, prefix, timeout=30):
        """The next stdout line (after those already consumed) starting with prefix."""
        deadline = time.time() + timeout
        while True:
            left = deadline - time.time()
            if left <= 0:
                raise TimeoutError(f"no line starting with {prefix!r} within {timeout}s")
            try:
                line = self.q.get(timeout=left)
            except queue.Empty:
                continue
            if line is None:
                raise EOFError(f"lifesim exited while waiting for {prefix!r}")
            if line.startswith(prefix):
                return line

    def cmd(self, command, timeout=90):
        """Run one lifesim command; returns the lines it printed (FAIL lines raise)."""
        start = len(self.lines)
        self.p.stdin.write(command + "\n")
        self.p.stdin.flush()
        deadline = time.time() + timeout
        while time.time() < deadline:
            for i in range(start, len(self.lines)):
                if self.lines[i] == "DONE " + command:
                    out = self.lines[start:i]
                    fails = [l for l in out if l.startswith("FAIL ")]
                    if fails:
                        raise AssertionError(f"{command}: {fails[0]}")
                    return out
            if self.p.poll() is not None:
                raise EOFError(f"lifesim exited during {command!r}")
            time.sleep(0.02)
        raise TimeoutError(command)

    def has(self, prefix):
        return [l for l in self.lines if l.startswith(prefix)]

    def close(self):
        if self.p.stdin.closed:
            return
        try:
            self.p.stdin.write("quit\n")
            self.p.stdin.flush()
        except (BrokenPipeError, OSError, ValueError):
            pass
        try:
            self.p.wait(timeout=5)
        except subprocess.TimeoutExpired:
            self.p.kill()
            self.p.wait()
        for f in (self.p.stdin, self.p.stdout, self.p.stderr):
            try:
                f.close()
            except (BrokenPipeError, OSError):
                pass


def fields(line):
    """'GAME id=42 version=v lives=1,2' -> {'id': '42', ...}"""
    out = {}
    try:
        parts = shlex.split(line)[1:]  # name="Kitchen table" stays one value
    except ValueError:
        parts = line.split()[1:]
    for part in parts:
        if "=" in part:
            k, v = part.split("=", 1)
            out[k] = v
    return out


if __name__ == "__main__":
    print(build_sim())
    sys.exit(0)
