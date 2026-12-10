#!/usr/bin/env python3
"""Stand-in for Hatch's time server on the PC's hotspot address.

    .venv-flasher\\Scripts\\python.exe -I -u flasher\\windows\\time_responder.py [--bind 192.168.137.1] [--port 80]

Waits (up to --wait seconds) until the hotspot address exists, then answers:
  GET /time...   200, text/plain; charset=UTF-8, body = current UTC as 2026-12-06T16:57:32.926Z (24 bytes)
  anything else  404
Every request is logged with a timestamp: client, request line, Host and User-Agent headers.
Its PID is written to %LOCALAPPDATA%\\HatchFlasher\\time-responder.pid, where hotspot-flash.ps1 "down" looks for it
to stop it; it also exits by itself once the hotspot address is gone. Run it unelevated.
"""
import argparse
import datetime
import http.server
import os
import pathlib
import socket
import struct
import sys
import threading
import time

# The one place both this script and hotspot-flash.ps1 know, wherever either was started from.
PID_DIR = pathlib.Path(os.environ.get("LOCALAPPDATA") or pathlib.Path.home()) / "HatchFlasher"
PID_FILE = PID_DIR / "time-responder.pid"


def now():
    return datetime.datetime.now().strftime("%H:%M:%S.%f")[:-3]


def log(*parts):
    print(now(), *parts, flush=True)


def address_present(address):
    try:
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as probe:
            probe.bind((address, 0))
        return True
    except OSError:
        return False


class Handler(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"
    server_version = "nginx"
    sys_version = ""

    def answer(self, body_allowed=True):
        log(f"{self.client_address[0]}:{self.client_address[1]}", repr(self.requestline),
            "Host:", repr(self.headers.get("Host")), "User-Agent:", repr(self.headers.get("User-Agent")),
            "other headers:", [k for k in self.headers.keys() if k.lower() not in ("host", "user-agent")])
        length = int(self.headers.get("Content-Length") or 0)
        if length:
            log("  request body:", repr(self.rfile.read(min(length, 2048))[:500]))
        if self.command == "GET" and self.path.split("?", 1)[0] == "/time":
            stamp = datetime.datetime.now(datetime.timezone.utc)
            body = (stamp.strftime("%Y-%m-%dT%H:%M:%S.") + f"{stamp.microsecond // 1000:03d}Z").encode()
            self.send_response(200)
            self.send_header("Content-Type", "text/plain; charset=UTF-8")
            log("  -> 200", body.decode())
        else:
            body = b"Not Found"
            self.send_response(404)
            self.send_header("Content-Type", "text/plain; charset=UTF-8")
            log("  -> 404")
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Connection", "keep-alive")
        self.end_headers()
        if body_allowed:
            self.wfile.write(body)

    def do_GET(self):
        self.answer()

    def do_POST(self):
        self.answer()

    def do_PUT(self):
        self.answer()

    def do_HEAD(self):
        self.answer(body_allowed=False)

    def log_message(self, *_args):
        pass


def dns_answer(query, address):
    """Answer one DNS query: every A question gets `address`; every other type gets an empty NOERROR reply."""
    if len(query) < 12:
        return None, None
    qid, flags, qdcount = struct.unpack_from(">HHH", query, 0)
    if flags & 0x8000 or qdcount < 1:
        return None, None
    offset, labels = 12, []
    while offset < len(query) and query[offset]:
        length = query[offset]
        if length & 0xC0:
            return None, None
        labels.append(query[offset + 1:offset + 1 + length].decode("ascii", "replace"))
        offset += 1 + length
    qtype, qclass = struct.unpack_from(">HH", query, offset + 1)
    question = query[12:offset + 5]
    is_a = qtype == 1 and qclass == 1
    header = struct.pack(">HHHHHH", qid, 0x8580 | (flags & 0x0100), 1, 1 if is_a else 0, 0, 0)
    answer = (b"\xc0\x0c" + struct.pack(">HHIH", 1, 1, 60, 4) + socket.inet_aton(address)) if is_a else b""
    return header + question + answer, (".".join(labels), qtype)


def serve_dns(address):
    """UDP 53 on the access point address: this PC is the answer to every name. Logs each question."""
    try:
        sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        sock.bind((address, 53))
    except OSError as exc:
        log(f"DNS: cannot listen on {address}:53 ({exc.__class__.__name__}: {exc.errno}); not answering DNS")
        return
    log(f"DNS: listening on {address}:53, answering every A question with {address}")
    while True:
        try:
            query, client = sock.recvfrom(2048)
            reply, question = dns_answer(query, address)
            if reply is None:
                log(f"DNS {client[0]}: unparsed query, {len(query)} bytes")
                continue
            sock.sendto(reply, client)
            log(f"DNS {client[0]}: {question[0]} type {question[1]} ->", address if question[1] == 1 else "(no data)")
        except OSError:
            return


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--bind", default="192.168.137.1")
    parser.add_argument("--port", type=int, default=80)
    parser.add_argument("--wait", type=int, default=180)
    parser.add_argument("--dns", action="store_true", help="also answer DNS on <bind>:53 (access point without Internet sharing)")
    args = parser.parse_args()

    PID_DIR.mkdir(parents=True, exist_ok=True)
    PID_FILE.write_text(str(os.getpid()), encoding="ascii")
    log(f"waiting up to {args.wait} s for {args.bind} to exist")
    deadline = time.time() + args.wait
    while not address_present(args.bind):
        if time.time() > deadline:
            log("address never appeared; exiting")
            PID_FILE.unlink(missing_ok=True)
            return 1
        time.sleep(0.5)
    server = http.server.ThreadingHTTPServer((args.bind, args.port), Handler)
    server.daemon_threads = True
    log(f"listening on {args.bind}:{args.port}")
    threading.Thread(target=server.serve_forever, daemon=True).start()
    if args.dns:
        threading.Thread(target=serve_dns, args=(args.bind,), daemon=True).start()
    while address_present(args.bind):
        time.sleep(2)
    log("hotspot address gone; exiting")
    PID_FILE.unlink(missing_ok=True)
    return 0


if __name__ == "__main__":
    sys.exit(main())
