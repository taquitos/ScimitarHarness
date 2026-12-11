#!/usr/bin/env python3
"""Generic HTTP/HTTPS LAN relay for ScimitarHarness (classic 68k MacTCP client).

Bridges plain HTTP/1.0 requests from a classic Macintosh on the local LAN to
any OpenAI-compatible HTTP or HTTPS backend (Ollama, llama.cpp, vLLM, LM Studio,
an SSH-tunneled local GPU server, or a remote HTTPS API), handling TLS and
optional Bearer authentication on the host side so classic 68k Macs never need
modern TLS or embedded API keys.

Optionally serves a paced MacBinary II download (`--serve-bin`) for over-the-air
deployment to classic Mac web browsers (e.g. Internet Explorer 3.x / Netscape).

Examples:
  # Local Ollama
  python3 relay/scimitar_relay.py --upstream http://127.0.0.1:11434

  # Authenticated local or tunneled server using key file
  python3 relay/scimitar_relay.py \\
    --upstream http://127.0.0.1:8080 \\
    --api-key-file ~/.config/my-llm/api-key \\
    --reasoning-effort none

  # Remote HTTPS OpenAI-compatible endpoint
  SCIMITAR_API_KEY=sk-... python3 relay/scimitar_relay.py \\
    --upstream https://api.openai.com

  # Also serve build/ScimitarHarness.bin over paced HTTP for OTA Mac install
  python3 relay/scimitar_relay.py \\
    --upstream http://127.0.0.1:11434 \\
    --serve-bin build/ScimitarHarness.bin
"""

from __future__ import annotations

import argparse
import http.client
import http.server
import json
import os
import socket
import socketserver
import ssl
import sys
import time
from pathlib import Path
from urllib.parse import urlparse


class ThreadingHTTPServer(socketserver.ThreadingMixIn, http.server.HTTPServer):
    daemon_threads = True
    allow_reuse_address = True


def make_handler(
    upstream_scheme: str,
    upstream_host: str,
    upstream_port: int,
    upstream_prefix: str,
    api_key: str,
    default_model: str,
    reasoning_effort: str,
    sse_pace_s: float,
    serve_bin_path: Path | None,
    insecure_tls: bool,
):
    ssl_ctx = None
    if upstream_scheme == "https":
        ssl_ctx = ssl.create_default_context()
        if insecure_tls:
            ssl_ctx.check_hostname = False
            ssl_ctx.verify_mode = ssl.CERT_NONE

    class RelayHandler(http.server.BaseHTTPRequestHandler):
        protocol_version = "HTTP/1.0"

        def setup(self):
            super().setup()
            try:
                self.connection.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
            except OSError:
                pass

        def log_message(self, fmt, *args):
            sys.stdout.write(f"[scimitar-relay] {self.address_string()} {fmt % args}\n")
            sys.stdout.flush()

        def _send_simple(self, status: int, content_type: str, body: bytes):
            self.send_response(status)
            self.send_header("Content-Type", content_type)
            self.send_header("Content-Length", str(len(body)))
            self.send_header("Connection", "close")
            self.end_headers()
            self.wfile.write(body)
            self.wfile.flush()

        def _serve_download(self) -> bool:
            if serve_bin_path is None:
                return False
            filename = serve_bin_path.name
            if self.path == "/":
                html = (
                    f"<html><head><title>ScimitarHarness</title></head>"
                    f"<body><h1>ScimitarHarness</h1>"
                    f"<p><a href=\"/{filename}\">Download {filename}</a></p>"
                    f"</body></html>"
                ).encode("ascii", "replace")
                self._send_simple(200, "text/html", html)
                return True
            if self.path == f"/{filename}":
                if not serve_bin_path.is_file():
                    self._send_simple(404, "text/plain", b"Binary not found\n")
                    return True
                data = serve_bin_path.read_bytes()
                self.send_response(200)
                self.send_header("Content-Type", "application/macbinary")
                self.send_header("Content-Length", str(len(data)))
                self.send_header("Connection", "close")
                self.end_headers()
                self.wfile.flush()
                # Paced 1 KiB chunks prevent RX drops on constrained NAT queues
                for offset in range(0, len(data), 1024):
                    self.wfile.write(data[offset : offset + 1024])
                    self.wfile.flush()
                    time.sleep(0.06)
                return True
            return False

        def _maybe_patch_body(self, req_body: bytes) -> bytes:
            if not req_body or (not default_model and not reasoning_effort):
                return req_body
            try:
                obj = json.loads(req_body.decode("utf-8"))
            except Exception:
                return req_body
            if not isinstance(obj, dict):
                return req_body
            changed = False
            if default_model and (not obj.get("model") or obj.get("model") == "local-model"):
                obj["model"] = default_model
                changed = True
            if reasoning_effort and "reasoning_effort" not in obj:
                obj["reasoning_effort"] = reasoning_effort
                changed = True
            if not changed:
                return req_body
            return json.dumps(obj, separators=(",", ":")).encode("utf-8")

        def _forward(self, method: str):
            if method == "GET" and self._serve_download():
                return

            if not self.path.startswith("/v1/"):
                self._send_simple(
                    404,
                    "application/json",
                    b'{"error":"only /v1/* endpoints are relayed"}\n',
                )
                return

            content_len = int(self.headers.get("Content-Length", "0") or "0")
            req_body = self.rfile.read(content_len) if content_len > 0 else b""
            if method == "POST":
                req_body = self._maybe_patch_body(req_body)

            headers = {
                "Host": (
                    f"{upstream_host}:{upstream_port}"
                    if upstream_port not in (80, 443)
                    else upstream_host
                ),
                "Connection": "close",
            }
            # Prefer host-configured API key; otherwise forward client Authorization
            if api_key:
                headers["Authorization"] = f"Bearer {api_key}"
            elif self.headers.get("Authorization"):
                headers["Authorization"] = self.headers["Authorization"]

            ctype = self.headers.get("Content-Type")
            if ctype:
                headers["Content-Type"] = ctype
            if req_body:
                headers["Content-Length"] = str(len(req_body))

            target_path = f"{upstream_prefix}{self.path}" if upstream_prefix else self.path

            if upstream_scheme == "https":
                conn = http.client.HTTPSConnection(
                    upstream_host, upstream_port, timeout=120, context=ssl_ctx
                )
            else:
                conn = http.client.HTTPConnection(
                    upstream_host, upstream_port, timeout=120
                )

            try:
                conn.request(
                    method,
                    target_path,
                    body=req_body if req_body else None,
                    headers=headers,
                )
                resp = conn.getresponse()

                self.send_response(resp.status, resp.reason)
                resp_ctype = resp.getheader("Content-Type", "application/octet-stream")
                self.send_header("Content-Type", resp_ctype)
                self.send_header("Cache-Control", "no-cache")
                self.send_header("Connection", "close")
                self.end_headers()
                self.wfile.flush()

                if "text/event-stream" in resp_ctype:
                    while True:
                        line = resp.readline()
                        if not line:
                            break
                        self.wfile.write(line)
                        self.wfile.flush()
                        if sse_pace_s > 0:
                            time.sleep(sse_pace_s)
                else:
                    while True:
                        chunk = resp.read(1024)
                        if not chunk:
                            break
                        self.wfile.write(chunk)
                        self.wfile.flush()
                        if sse_pace_s > 0:
                            time.sleep(max(sse_pace_s, 0.03))
            except Exception as exc:
                err = json.dumps({"error": f"relay upstream error: {exc}"}).encode("utf-8") + b"\n"
                try:
                    self._send_simple(502, "application/json", err)
                except OSError:
                    pass
            finally:
                conn.close()

        def do_GET(self):
            self._forward("GET")

        def do_POST(self):
            self._forward("POST")

    return RelayHandler


def main() -> int:
    parser = argparse.ArgumentParser(
        description="Generic HTTP/HTTPS LAN relay for ScimitarHarness (68k MacTCP)"
    )
    parser.add_argument(
        "--bind",
        default=os.environ.get("SCIMITAR_BIND", "0.0.0.0"),
        help="Interface to listen on (default: 0.0.0.0)",
    )
    parser.add_argument(
        "--port",
        type=int,
        default=int(os.environ.get("SCIMITAR_PORT", "18006")),
        help="TCP port to listen on (default: 18006)",
    )
    parser.add_argument(
        "--upstream",
        default=os.environ.get("SCIMITAR_UPSTREAM_URL", "http://127.0.0.1:11434"),
        help="Upstream OpenAI-compatible base URL, e.g. http://127.0.0.1:11434 or https://api.openai.com",
    )
    parser.add_argument(
        "--api-key",
        default=os.environ.get("SCIMITAR_API_KEY", ""),
        help="Optional Bearer API key (or set SCIMITAR_API_KEY)",
    )
    parser.add_argument(
        "--api-key-file",
        default=os.environ.get("SCIMITAR_API_KEY_FILE", ""),
        help="Optional path to file containing Bearer API key (or set SCIMITAR_API_KEY_FILE)",
    )
    parser.add_argument(
        "--default-model",
        default=os.environ.get("SCIMITAR_DEFAULT_MODEL", ""),
        help="Override model name when client sends empty or 'local-model'",
    )
    parser.add_argument(
        "--reasoning-effort",
        default=os.environ.get("SCIMITAR_REASONING_EFFORT", ""),
        help="Optional reasoning_effort to inject if omitted by client (e.g. none, low)",
    )
    parser.add_argument(
        "--pace-ms",
        type=int,
        default=int(os.environ.get("SCIMITAR_PACE_MS", "15")),
        help="Milliseconds to pace between SSE lines for small NAT RX queues (default: 15)",
    )
    parser.add_argument(
        "--serve-bin",
        default=os.environ.get("SCIMITAR_SERVE_BIN", ""),
        help="Optional path to ScimitarHarness.bin to serve over paced HTTP at /",
    )
    parser.add_argument(
        "--insecure-tls",
        action="store_true",
        help="Disable TLS certificate verification for self-signed HTTPS upstreams",
    )
    args = parser.parse_args()

    parsed = urlparse(args.upstream)
    if parsed.scheme not in ("http", "https") or not parsed.hostname:
        print(f"[scimitar-relay] invalid --upstream URL: {args.upstream}", file=sys.stderr)
        return 2

    upstream_port = parsed.port or (443 if parsed.scheme == "https" else 80)
    upstream_prefix = parsed.path.rstrip("/")
    if upstream_prefix.endswith("/v1"):
        upstream_prefix = upstream_prefix[:-3]

    api_key = args.api_key.strip()
    if not api_key and args.api_key_file:
        key_path = Path(args.api_key_file).expanduser()
        if not key_path.is_file():
            print(f"[scimitar-relay] API key file not found: {key_path}", file=sys.stderr)
            return 2
        api_key = key_path.read_text(encoding="utf-8").strip()

    serve_bin_path = Path(args.serve_bin).expanduser() if args.serve_bin else None

    handler = make_handler(
        upstream_scheme=parsed.scheme,
        upstream_host=parsed.hostname,
        upstream_port=upstream_port,
        upstream_prefix=upstream_prefix,
        api_key=api_key,
        default_model=args.default_model.strip(),
        reasoning_effort=args.reasoning_effort.strip(),
        sse_pace_s=max(0, args.pace_ms) / 1000.0,
        serve_bin_path=serve_bin_path,
        insecure_tls=args.insecure_tls,
    )

    server = ThreadingHTTPServer((args.bind, args.port), handler)
    print(
        f"[scimitar-relay] Listening on http://{args.bind}:{args.port} -> "
        f"{parsed.scheme}://{parsed.hostname}:{upstream_port}{upstream_prefix} "
        f"(auth={'configured' if api_key else 'passthrough/none'}"
        f"{', ota=' + serve_bin_path.name if serve_bin_path else ''})",
        flush=True,
    )
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass
    finally:
        server.server_close()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
