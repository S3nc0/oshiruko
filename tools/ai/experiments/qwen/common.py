# Copyright 2026 Oshiruko contributors
# SPDX-License-Identifier: BSD-3-Clause

"""Helpers shared by the Qwen experiment scripts: own llama-server, HTTP, stats.

The server is started exactly like src/zenz_scorer/main_posix.cc starts it
(-c 256 -t 4 --cache-ram 0, loopback, API key, default GPU offload) on a
port and temporary folder of our own, wrapped in /usr/bin/time -l so its
peak memory is known when it stops. Nothing here touches the app's runtime,
sockets or profile.
"""

from __future__ import annotations

import json
import os
import re
import secrets
import signal
import socket
import subprocess
import tempfile
import time
import urllib.request

ZENZ_STOP = [chr(c) for c in range(0xEE00, 0xEE10)] + ["\n", "\r"]


def free_port() -> int:
    with socket.socket() as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


def to_katakana(text: str) -> str:
    return "".join(chr(ord(c) + 0x60) if 0x3041 <= ord(c) <= 0x3096 else c
                   for c in text)


def zenz_prompt(reading_kata: str, left_context: str = "") -> str:
    # src/session/zenz_prompt_builder.cc with no condition fields.
    return "" + left_context + "" + reading_kata + ""


def load_eval(path: str) -> list[tuple[str, str, str]]:
    rows = []
    with open(path, encoding="utf-8") as f:
        for line in f:
            if line.startswith("#") or not line.strip():
                continue
            r, e, c = line.rstrip("\n").split("\t")
            rows.append((r, e, c))
    return rows


def levenshtein(a: str, b: str) -> int:
    prev = list(range(len(b) + 1))
    for i, ca in enumerate(a, 1):
        cur = [i]
        for j, cb in enumerate(b, 1):
            cur.append(min(cur[j - 1] + 1, prev[j] + 1,
                           prev[j - 1] + (ca != cb)))
        prev = cur
    return prev[-1]


def pct(values, p):
    v = sorted(values)
    if not v:
        return float("nan")
    k = (len(v) - 1) * p / 100.0
    lo = int(k)
    hi = min(lo + 1, len(v) - 1)
    return v[lo] + (v[hi] - v[lo]) * (k - lo)


class Server:
    """llama-server under /usr/bin/time -l; stop() returns rusage numbers."""

    def __init__(self, binary: str, model: str, ctx: int = 256,
                 threads: int = 4, extra: list[str] | None = None):
        self.port = free_port()
        self.key = secrets.token_hex(16)
        self.tmp = tempfile.mkdtemp(prefix="qwen-exp-")
        self.log_path = os.path.join(self.tmp, "server.log")
        self.time_path = os.path.join(self.tmp, "time.txt")
        args = [binary, "-m", model, "-c", str(ctx), "-t", str(threads),
                "--cache-ram", "0", "--host", "127.0.0.1",
                "--port", str(self.port), "--api-key", self.key]
        args += extra or []
        self._log = open(self.log_path, "w")
        self.t0 = time.perf_counter()
        self.proc = subprocess.Popen(
            ["/usr/bin/time", "-l", "-o", self.time_path] + args,
            stdout=self._log, stderr=subprocess.STDOUT, cwd=self.tmp,
            env={"PATH": "/usr/bin:/bin", "HOME": self.tmp, "TMPDIR": self.tmp})
        self.load_s = self._wait_ready()

    def _child_pid(self) -> int | None:
        out = subprocess.run(["/usr/bin/pgrep", "-P", str(self.proc.pid)],
                             capture_output=True, text=True).stdout.split()
        return int(out[0]) if out else None

    def _wait_ready(self) -> float:
        deadline = time.perf_counter() + 120
        while time.perf_counter() < deadline:
            if self.proc.poll() is not None:
                raise RuntimeError("server exited; see " + self.log_path)
            try:
                with urllib.request.urlopen(self._req("/health"), timeout=2) as r:
                    if r.status == 200:
                        return time.perf_counter() - self.t0
            except Exception:
                pass
            time.sleep(0.02)
        self.stop()
        raise RuntimeError("server not ready in 120 s")

    def _req(self, path: str, body: dict | None = None):
        data = None if body is None else json.dumps(body).encode()
        return urllib.request.Request(
            f"http://127.0.0.1:{self.port}{path}", data=data,
            headers={"Authorization": f"Bearer {self.key}",
                     "Content-Type": "application/json; charset=utf-8"})

    def post(self, path: str, body: dict) -> tuple[dict, float]:
        t = time.perf_counter()
        with urllib.request.urlopen(self._req(path, body), timeout=60) as r:
            d = json.loads(r.read())
        return d, (time.perf_counter() - t) * 1000.0

    def n_tokens(self, text: str) -> int:
        d, _ = self.post("/tokenize", {"content": text, "add_special": False})
        return len(d["tokens"])

    def rss_now_mb(self) -> float:
        pid = self._child_pid()
        if pid is None:
            return float("nan")
        out = subprocess.run(["/bin/ps", "-o", "rss=", "-p", str(pid)],
                             capture_output=True, text=True).stdout.strip()
        return int(out) / 1024 if out else float("nan")

    def stop(self) -> dict:
        pid = self._child_pid()
        if pid is not None:
            os.kill(pid, signal.SIGTERM)
        try:
            self.proc.wait(timeout=20)
        except subprocess.TimeoutExpired:
            if pid is not None:
                os.kill(pid, signal.SIGKILL)
            self.proc.wait()
        self._log.close()
        out = {}
        try:
            text = open(self.time_path).read()
            m = re.search(r"(\d+)\s+maximum resident set size", text)
            if m:
                out["max_rss_mb"] = int(m.group(1)) / 1048576
            m = re.search(r"(\d+)\s+peak memory footprint", text)
            if m:
                out["peak_footprint_mb"] = int(m.group(1)) / 1048576
        except OSError:
            pass
        return out
