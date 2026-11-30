"""Local HTTP endpoints: Claude Code posts hooks and status-line data here.

    POST /hook         Claude Code hook payload
    POST /statusline   Claude Code status line payload (usage limits)
    GET  /state        everything the bridge knows
    GET  /shot?scale=2 PNG of the buddy's screen
    POST /say          {"text": "...", "mood": "happy"}
    POST /ask          {"kind": "joke"}
    POST /send         raw message to the buddy
    POST /debug/stats  {"gpu": {"temp": 90}, "seconds": 30}  temporary override
    POST /pause        release the COM port (to flash firmware); POST /resume to reconnect

Bound to localhost. Requests carrying an Origin header are refused, so a web
page open in a browser cannot drive the buddy.
"""

from __future__ import annotations

import json
import logging
import threading
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from typing import TYPE_CHECKING
from urllib.parse import parse_qs, urlparse

if TYPE_CHECKING:
    from .app import Bridge

log = logging.getLogger("bridge.http")
MAX_BODY = 2_000_000


def make_handler(bridge: "Bridge") -> type[BaseHTTPRequestHandler]:
    class Handler(BaseHTTPRequestHandler):
        protocol_version = "HTTP/1.1"

        def log_message(self, fmt, *args):  # keep the console quiet
            pass

        def _reply(self, code: int, body: bytes = b"{}", ctype: str = "application/json") -> None:
            self.send_response(code)
            self.send_header("Content-Type", ctype)
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)

        def _json(self, code: int, obj) -> None:
            self._reply(code, json.dumps(obj).encode())

        def _body(self) -> dict | None:
            try:
                length = int(self.headers.get("Content-Length") or 0)
            except ValueError:
                return None
            if length <= 0 or length > MAX_BODY:
                return None
            try:
                data = json.loads(self.rfile.read(length))
            except ValueError:
                return None
            return data if isinstance(data, dict) else None

        def _refuse_browser(self) -> bool:
            if self.headers.get("Origin"):
                self._json(403, {"error": "browser requests are not accepted"})
                return True
            return False

        def do_GET(self) -> None:
            if self._refuse_browser():
                return
            url = urlparse(self.path)
            if url.path == "/state":
                self._json(200, bridge.state())
            elif url.path == "/shot":
                try:
                    scale = max(1, min(4, int(parse_qs(url.query).get("scale", ["1"])[0])))
                except ValueError:
                    scale = 1
                png = bridge.screenshot(scale=scale)
                if png is None:
                    self._json(503, {"error": "buddy not connected or did not answer"})
                else:
                    self._reply(200, png, "image/png")
            else:
                self._json(404, {"error": "not found"})

        def do_POST(self) -> None:
            if self._refuse_browser():
                return
            path = urlparse(self.path).path
            body = self._body()

            if path == "/pause":
                bridge.link.pause()
                return self._json(200, {"ok": True})
            if path == "/resume":
                bridge.link.resume()
                return self._json(200, {"ok": True})
            if body is None:
                return self._json(400, {"error": "expected a JSON object"})

            if path == "/hook":
                bridge.sessions.handle_hook(body)
                self._reply(200)
            elif path == "/statusline":
                bridge.limits.update(body)
                self._reply(200)
            elif path == "/say":
                ok = bridge.say(str(body.get("text", "")), str(body.get("mood", "")), int(body.get("ttl", 0) or 0))
                self._json(200 if ok else 503, {"ok": ok})
            elif path == "/ask":
                if bridge.brain is None:
                    return self._json(503, {"error": "brain is not enabled (set ollama_model)"})
                reply = bridge.brain.ask(str(body.get("kind") or "chat"), prompt=body.get("prompt"), wait=True)
                self._json(200, reply or {"error": "no reply"})
            elif path == "/send":
                ok = bridge.link.send(body)
                self._json(200 if ok else 503, {"ok": ok})
            elif path == "/debug/stats":
                seconds = float(body.pop("seconds", 30))
                bridge.set_override(body, seconds)
                self._json(200, {"ok": True, "seconds": seconds})
            else:
                self._json(404, {"error": "not found"})

    return Handler


def start_server(bridge: "Bridge") -> ThreadingHTTPServer:
    server = ThreadingHTTPServer((bridge.cfg.http_host, bridge.cfg.http_port), make_handler(bridge))
    server.daemon_threads = True
    threading.Thread(target=server.serve_forever, name="http", daemon=True).start()
    log.info("listening on http://%s:%d", bridge.cfg.http_host, bridge.cfg.http_port)
    return server
