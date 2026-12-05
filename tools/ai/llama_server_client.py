#!/usr/bin/env python3
# Copyright 2026 Oshiruko contributors
# SPDX-License-Identifier: BSD-3-Clause

"""Minimal stdlib client and process manager for local llama-server.

Used by score_japanese.py and score_english.py to run deterministic local
inference against ~/ime/models/zenz-runtime-llama-v0.7.0/llama-server (or an
already-running loopback URL) with zero third-party HTTP dependencies.

Usage:
  Imported as a library by tools/ai/score_japanese.py and tools/ai/score_english.py.
"""

from __future__ import annotations

import http.client
import json
from pathlib import Path
import socket
import subprocess
import sys
import tempfile
import time
import urllib.error
import urllib.parse
import urllib.request
from typing import Any, BinaryIO, Sequence

_REPO_ROOT = Path(__file__).resolve().parents[2]
if str(_REPO_ROOT) not in sys.path:
    sys.path.insert(0, str(_REPO_ROOT))

DEFAULT_LLAMA_SERVER = (
    Path.home() / "ime/models/zenz-runtime-llama-v0.7.0/llama-server"
)
DEFAULT_ZENZ_MODEL = (
    Path.home()
    / "ime/models/zenz-runtime-llama-v0.7.0/models/zenz-v3.2-small-Q5_K_M.gguf"
)


class LlamaHttpError(RuntimeError):
    """Raised when llama-server returns a non-2xx HTTP status."""

    def __init__(self, status_code: int, body: str) -> None:
        self.status_code = status_code
        self.body = body
        super().__init__(f"llama-server HTTP {status_code}: {body[:400]}")


class LlamaServerGoneError(RuntimeError):
    """Raised when the server died or stopped answering, so no score is valid."""


# Timeouts or HTTP 5xx answers in a row before the server counts as gone.
MAX_CONSECUTIVE_FAILURES = 5


def pick_free_loopback_port() -> int:
    with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as sock:
        sock.bind(("127.0.0.1", 0))
        return int(sock.getsockname()[1])


class LlamaServerClient:
    """Manage a local loopback llama-server or talk to an existing base URL."""

    def __init__(
        self,
        *,
        server_url: str | None = None,
        llama_server: Path | None = None,
        model_path: Path | None = None,
        ctx_size: int = 256,
        threads: int = 4,
        disable_cache_ram: bool = True,
        startup_timeout_s: float = 30.0,
        request_timeout_s: float = 30.0,
    ) -> None:
        self._server_url = server_url.rstrip("/") if server_url else None
        self._llama_server = llama_server
        self._model_path = model_path
        self._ctx_size = ctx_size
        self._threads = threads
        self._disable_cache_ram = disable_cache_ram
        self._startup_timeout_s = startup_timeout_s
        self._request_timeout_s = request_timeout_s
        self._proc: subprocess.Popen[bytes] | None = None
        self._stderr_file: BinaryIO | None = None
        self._consecutive_failures = 0
        self.detected_mock: bool = False

    @property
    def base_url(self) -> str:
        if not self._server_url:
            raise RuntimeError("LlamaServerClient is not started")
        return self._server_url

    def _read_stderr_tail(self, max_bytes: int = 4096) -> str:
        if self._stderr_file is None:
            return ""
        try:
            self._stderr_file.flush()
            self._stderr_file.seek(0, 2)
            size = self._stderr_file.tell()
            self._stderr_file.seek(max(0, size - max_bytes))
            return self._stderr_file.read().decode("utf-8", errors="replace")
        except Exception:
            return ""

    def start(self) -> None:
        if self._server_url is not None:
            self._wait_healthy()
            return

        if not self._llama_server or not self._llama_server.is_file():
            raise FileNotFoundError(
                f"llama-server executable not found: {self._llama_server}"
            )
        if not self._model_path or not self._model_path.is_file():
            raise FileNotFoundError(f"GGUF model not found: {self._model_path}")

        port = pick_free_loopback_port()
        cmd = [
            str(self._llama_server),
            "-m",
            str(self._model_path),
            "-c",
            str(self._ctx_size),
            "-t",
            str(self._threads),
            "--host",
            "127.0.0.1",
            "--port",
            str(port),
        ]
        if self._disable_cache_ram:
            cmd.extend(["--cache-ram", "0"])

        # Send stderr to a temporary file rather than subprocess.PIPE so the
        # server can never deadlock when its log output exceeds the 64 KB pipe
        # buffer on long scoring runs.
        self._stderr_file = tempfile.TemporaryFile(mode="w+b")
        self._proc = subprocess.Popen(
            cmd,
            stdout=subprocess.DEVNULL,
            stderr=self._stderr_file,
        )
        self._server_url = f"http://127.0.0.1:{port}"
        try:
            self._wait_healthy()
        except Exception:
            self.stop()
            raise

    def _wait_healthy(self) -> None:
        deadline = time.monotonic() + self._startup_timeout_s
        last_err: Exception | None = None
        while time.monotonic() < deadline:
            if self._proc is not None and self._proc.poll() is not None:
                stderr = self._read_stderr_tail()
                raise RuntimeError(
                    f"llama-server exited early (code {self._proc.returncode}): {stderr[-500:]}"
                )
            try:
                req = urllib.request.Request(f"{self.base_url}/health", method="GET")
                with urllib.request.urlopen(req, timeout=1.0) as resp:
                    if resp.status == 200:
                        raw = resp.read().decode("utf-8", errors="replace")
                        try:
                            parsed = json.loads(raw)
                            if isinstance(parsed, dict) and parsed.get("mock") is True:
                                self.detected_mock = True
                        except json.JSONDecodeError:
                            pass
                        return
            except Exception as exc:
                last_err = exc
            time.sleep(0.1)
        raise TimeoutError(
            f"llama-server at {self.base_url} did not become healthy within "
            f"{self._startup_timeout_s}s: {last_err}"
        )

    def fetch_props(self) -> dict[str, Any]:
        """Query GET /props to inspect server metadata and model name."""
        req = urllib.request.Request(f"{self.base_url}/props", method="GET")
        try:
            with urllib.request.urlopen(req, timeout=2.0) as resp:
                if resp.status != 200:
                    return {}
                data = json.loads(resp.read().decode("utf-8", errors="replace"))
                if isinstance(data, dict):
                    if data.get("mock") is True:
                        self.detected_mock = True
                    return data
        except Exception:
            return {}
        return {}

    def probe_model_name(
        self, props: dict[str, Any] | None = None
    ) -> str | None:
        """Attempt to discover the served model name from GET /props."""
        if props is None:
            props = self.fetch_props()
        if not props:
            return None
        for key in ("model_path", "model_alias", "model"):
            val = props.get(key)
            if isinstance(val, str) and val.strip():
                return Path(val.strip()).name if "/" in val or "\\" in val else val.strip()
        dgs = props.get("default_generation_settings")
        if isinstance(dgs, dict):
            val = dgs.get("model")
            if isinstance(val, str) and val.strip():
                return Path(val.strip()).name if "/" in val or "\\" in val else val.strip()
        return None

    def _is_listening(self) -> bool:
        if self._proc is not None and self._proc.poll() is not None:
            return False
        url = urllib.parse.urlsplit(self.base_url)
        port = url.port or (443 if url.scheme == "https" else 80)
        try:
            with socket.create_connection((url.hostname or "127.0.0.1", port), timeout=2.0):
                return True
        except OSError:
            return False

    def _note_failed_answer(self, exc: Exception) -> None:
        """Count a timeout or HTTP 5xx; raise once the server is clearly gone."""
        self._consecutive_failures += 1
        if self._consecutive_failures >= MAX_CONSECUTIVE_FAILURES:
            raise LlamaServerGoneError(
                f"llama-server failed {self._consecutive_failures} requests in a row"
            ) from exc
        if not self._is_listening():
            raise LlamaServerGoneError("llama-server is no longer running") from exc

    def complete(
        self,
        prompt: str,
        *,
        n_predict: int = 64,
        temperature: float = 0.0,
        top_k: int = 1,
        top_p: float = 1.0,
        stop: Sequence[str] = (),
        cache_prompt: bool = True,
        n_probs: int = 0,
    ) -> dict[str, Any]:
        payload: dict[str, Any] = {
            "prompt": prompt,
            "n_predict": n_predict,
            "temperature": temperature,
            "top_k": top_k,
            "top_p": top_p,
            "stream": False,
            "cache_prompt": cache_prompt,
        }
        if stop:
            payload["stop"] = list(stop)
        if n_probs > 0:
            payload["n_probs"] = n_probs

        data = json.dumps(payload, ensure_ascii=False).encode("utf-8")
        # A failed answer to one row (HTTP error, timeout) raises LlamaHttpError or
        # TimeoutError, which the scorers count as a miss. A lost server raises
        # LlamaServerGoneError, which must end the run.
        req = urllib.request.Request(
            f"{self.base_url}/completion",
            data=data,
            headers={"Content-Type": "application/json; charset=utf-8"},
            method="POST",
        )
        try:
            with urllib.request.urlopen(req, timeout=self._request_timeout_s) as resp:
                raw_bytes = resp.read()
                try:
                    parsed = json.loads(raw_bytes.decode("utf-8"))
                except (UnicodeDecodeError, json.JSONDecodeError) as exc:
                    raise LlamaServerGoneError(
                        f"llama-server returned malformed JSON ({type(exc).__name__})"
                    ) from exc
                if not isinstance(parsed, dict):
                    raise LlamaServerGoneError(
                        "llama-server returned non-object JSON"
                    )
                if parsed.get("mock") is True:
                    self.detected_mock = True
                self._consecutive_failures = 0
                return parsed
        except urllib.error.HTTPError as exc:
            body = exc.read().decode("utf-8", errors="replace")
            exc.close()
            if exc.code >= 500:
                self._note_failed_answer(exc)
            else:
                self._consecutive_failures = 0
            raise LlamaHttpError(exc.code, body) from exc
        except (OSError, http.client.HTTPException) as exc:
            reason = getattr(exc, "reason", exc)
            if not isinstance(reason, TimeoutError):
                raise LlamaServerGoneError(
                    f"lost the connection to llama-server ({type(reason).__name__})"
                ) from exc
            self._note_failed_answer(exc)
            raise TimeoutError("llama-server request timed out") from exc

    def stop(self) -> None:
        if self._proc is not None:
            proc = self._proc
            self._proc = None
            if proc.poll() is None:
                proc.terminate()
                try:
                    proc.wait(timeout=5)
                except subprocess.TimeoutExpired:
                    proc.kill()
                    proc.wait(timeout=5)
        if self._stderr_file is not None:
            try:
                self._stderr_file.close()
            finally:
                self._stderr_file = None

    def __enter__(self) -> "LlamaServerClient":
        self.start()
        return self

    def __exit__(self, *args: object) -> None:
        self.stop()
