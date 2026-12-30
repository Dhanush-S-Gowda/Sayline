"""Live speech recognition with nemo-speech (Nemotron), the backend Sayline uses.

Same protocol as Sayline's controller:
    GET  /ready -> {"ready": true}
    WS   /v1/audio/transcriptions/realtime
         session.created -> send session.update -> session.updated
         -> binary PCM16 mono chunks -> *.delta / *.completed events
         stop: send input_audio_buffer.commit -> input_audio_buffer.committed

The server runs on its own port (default 18090), so it never clashes with
Sayline's (18080). A server already answering on the port is reused and left
running; one started here is stopped on exit.
"""

from __future__ import annotations

import asyncio
import ctypes
import json
import shutil
import signal
import subprocess
import threading
import time
import urllib.request
from dataclasses import dataclass

import websockets

RATE = 16000
CHUNK = RATE // 10 * 2  # 100 ms of 16-bit mono


def _ready(port: int) -> bool:
    try:
        with urllib.request.urlopen(f"http://127.0.0.1:{port}/ready", timeout=1) as r:
            return bool(json.load(r).get("ready"))
    except Exception:
        return False


def _die_with_parent():
    libc = ctypes.CDLL("libc.so.6", use_errno=True)
    libc.prctl(1, signal.SIGTERM)  # PR_SET_PDEATHSIG: stop the server if we die


class AsrServer:
    def __init__(self, port: int = 18090, model: str = "nemotron-en"):
        self.port, self.model, self.proc = port, model, None

    def start(self, timeout: float = 120) -> str:
        if _ready(self.port):
            return f"using the nemo-speech server already running on port {self.port}"
        if not shutil.which("nemo-speech"):
            raise RuntimeError("nemo-speech is not in PATH")
        self.proc = subprocess.Popen(
            ["nemo-speech", "serve", "--asr-model", self.model, "--device", "cpu",
             "--host", "127.0.0.1", "--port", str(self.port), "--no-ui",
             "--asr.streaming.rnnt_right_context", "6"],  # 0.56 s look-ahead, as in the app
            stdout=subprocess.DEVNULL, stderr=subprocess.PIPE, preexec_fn=_die_with_parent)
        t = time.time()
        while time.time() - t < timeout:
            if self.proc.poll() is not None:
                raise RuntimeError("nemo-speech exited: " + self.proc.stderr.read().decode()[-500:])
            if _ready(self.port):
                return f"started nemo-speech ({self.model}) on port {self.port}"
            time.sleep(0.5)
        raise RuntimeError("nemo-speech did not become ready")

    def stop(self) -> None:
        if self.proc and self.proc.poll() is None:
            self.proc.terminate()
            try:
                self.proc.wait(3)
            except subprocess.TimeoutExpired:
                self.proc.kill()


def mic_command() -> list[str]:
    if shutil.which("parec"):
        return ["parec", "--raw", f"--rate={RATE}", "--channels=1", "--format=s16le", "--latency-msec=50"]
    if shutil.which("arecord"):
        return ["arecord", "-q", "-f", "S16_LE", "-r", str(RATE), "-c", "1", "-t", "raw"]
    raise RuntimeError("no microphone recorder found (parec or arecord)")


def file_command(path: str) -> list[str]:
    return ["ffmpeg", "-loglevel", "error", "-i", path, "-f", "s16le", "-ac", "1", "-ar", str(RATE), "-"]


@dataclass
class AsrState:
    committed: str = ""   # completed phrases
    preview: str = ""     # the phrase being spoken, may still change
    running: bool = False
    done: bool = False    # the server confirmed the end
    error: str = ""
    version: int = 0      # bumps on every change

    @property
    def text(self) -> str:
        return (self.committed + " " + self.preview).strip()


class AsrStream:
    """Streams audio to the server in a background thread; `state` follows
    the transcript. `on_change` is called (from that thread) after each event."""

    def __init__(self, port: int, source: list[str], realtime: bool, on_change=lambda: None,
                 words: list[str] = (), boost: float = 4.0):
        self.url = f"ws://127.0.0.1:{port}/v1/audio/transcriptions/realtime"
        self.source, self.realtime, self.on_change = source, realtime, on_change
        self.words, self.boost = list(words), boost  # words to favour; see --boost in live.py
        self.state = AsrState()
        self.lock = threading.Lock()
        self._stop = threading.Event()
        self.thread = threading.Thread(target=lambda: asyncio.run(self._run()), daemon=True)

    def start(self):
        self.state.running = True
        self.thread.start()

    def stop(self):
        """Stop the audio; the server then finalises the transcript."""
        self._stop.set()

    def _set(self, **kw):
        with self.lock:
            for k, v in kw.items():
                setattr(self.state, k, v)
            self.state.version += 1
        self.on_change()

    async def _run(self):
        try:
            # nemo-speech does not answer WebSocket pings (Sayline sends none either)
            async with websockets.connect(self.url, max_size=None, ping_interval=None) as ws:
                sender = None
                async for msg in ws:
                    if isinstance(msg, bytes):
                        continue
                    e = json.loads(msg)
                    typ = e.get("type", "")
                    if typ == "session.created":
                        session = {"sample_rate": RATE, "language": "en-US", "automatic_punctuation": True}
                        if self.words and self.boost:
                            session["speech_contexts"] = [{"phrases": self.words, "boost": self.boost}]
                        await ws.send(json.dumps({"type": "session.update", "session": session}))
                    elif typ == "session.updated" and sender is None:
                        sender = asyncio.create_task(self._send(ws))
                    elif typ.endswith(".delta"):
                        if isinstance(e.get("transcript"), str):
                            self._set(preview=e["transcript"])
                        elif e.get("delta"):
                            self._set(preview=self.state.preview + e["delta"])
                    elif typ.endswith(".completed"):
                        phrase = (e.get("transcript") or "").strip()
                        committed = (self.state.committed + " " + phrase).strip() if phrase else self.state.committed
                        self._set(committed=committed, preview="")
                    elif typ == "input_audio_buffer.committed":
                        break
                    elif typ == "error":
                        self._set(error=str(e.get("error", e)))
        except Exception as ex:
            self._set(error=f"{type(ex).__name__}: {ex}")
        finally:
            self._set(running=False, done=True)

    async def _send(self, ws):
        proc = await asyncio.create_subprocess_exec(*self.source, stdout=asyncio.subprocess.PIPE,
                                                    stderr=asyncio.subprocess.DEVNULL)
        start, sent = time.monotonic(), 0
        try:
            while not self._stop.is_set():
                chunk = await proc.stdout.read(CHUNK)
                if not chunk:
                    break
                await ws.send(chunk)
                sent += len(chunk)
                if self.realtime:  # a file plays at speaking speed, like a microphone
                    ahead = sent / (2 * RATE) - (time.monotonic() - start)
                    if ahead > 0:
                        await asyncio.sleep(ahead)
        finally:
            if proc.returncode is None:
                proc.terminate()
            try:
                await ws.send(json.dumps({"type": "input_audio_buffer.commit"}))
            except websockets.ConnectionClosed:
                pass  # the server is gone; _run reports it
