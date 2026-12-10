#!/usr/bin/env python3
"""The Hatch's web page on a computer: the page as the firmware serves it, in front of the firmware's own request
code and a pretend Hatch (tests/host/hatch_web/sim_main.cpp). For looking at the page and for the browser tests.

  python3 tests/hatch_web_sim.py [port [address]]      then open http://127.0.0.1:<port>/
"""
import http.server
import json
import pathlib
import shutil
import subprocess
import sys
import tempfile
import threading
import time
import urllib.parse

ROOT = pathlib.Path(__file__).resolve().parents[1]
WEB = ROOT / "esphome/components/hatch_web"
sys.path.insert(0, str(WEB))
import build_page  # noqa: E402


def build_sim(out_dir: pathlib.Path) -> pathlib.Path:
    libs = sorted(ROOT.glob("esphome/.esphome/build/*/managed_components/bblanchon__arduinojson/src/ArduinoJson.h"))
    if not libs:
        raise SystemExit("build the firmware once: the JSON library comes with a build")
    exe = out_dir / "hatch_web_sim"
    subprocess.run([shutil.which("c++"), "-std=c++20", "-O1", "-I", str(ROOT), "-I", str(WEB),
                    "-I", str(ROOT / "tests/host/hatch_web"), "-isystem", str(libs[0].parent),
                    str(ROOT / "tests/host/hatch_web/sim_main.cpp"), "-o", str(exe)], check=True)
    return exe


def serve(port: int, host: str = "127.0.0.1"):
    exe = build_sim(pathlib.Path(tempfile.mkdtemp(prefix="hatch-web-sim-")))
    sim = subprocess.Popen([str(exe)], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True, bufsize=1)
    lock = threading.Lock()
    html = build_page.page()
    page = html.encode("utf-8")
    tag = '"' + build_page.etag(html) + '"'

    # For the browser tests, the web server's own ways (a slow answer, a refusal, a count of the state's reads):
    # /__sim/slow?ms=N delays every /api/do; /__sim/refuse?op=X refuses the next X; /__sim/reads counts (and resets).
    test = {"slow": 0, "refuse": "", "reads": 0}

    def ask(post, path, query, body, **more):
        with lock:
            sim.stdin.write(json.dumps({"post": post, "path": path, "query": query, "body": body, **more}) + "\n")
            sim.stdin.flush()
            return json.loads(sim.stdout.readline())

    class Handler(http.server.BaseHTTPRequestHandler):
        def log_message(self, *args):
            pass

        def reply(self, status, kind, data):
            self.send_response(status)
            self.send_header("Content-Type", kind)
            self.send_header("Content-Length", str(len(data)))
            self.send_header("Cache-Control", "no-store")
            self.end_headers()
            self.wfile.write(data)

        def do_GET(self):
            url = urllib.parse.urlsplit(self.path)
            if url.path in ("/", "/index.html"):
                # As the Hatch serves it: a browser that already has this page is told so.
                if tag in (self.headers.get("If-None-Match") or ""):
                    self.send_response(304)
                    self.send_header("ETag", tag)
                    self.end_headers()
                    return None
                self.send_response(200)
                self.send_header("Content-Type", "text/html; charset=utf-8")
                self.send_header("Content-Length", str(len(page)))
                self.send_header("Cache-Control", "no-cache")
                self.send_header("ETag", tag)
                self.end_headers()
                self.wfile.write(page)
                return None
            q = urllib.parse.parse_qs(url.query)
            if url.path in ("/__sim/slow", "/__sim/refuse", "/__sim/reads"):
                if url.path == "/__sim/slow":
                    test["slow"] = int(q.get("ms", ["0"])[0])
                elif url.path == "/__sim/refuse":
                    test["refuse"] = q.get("op", [""])[0]
                reads, test["reads"] = test["reads"], 0 if url.path == "/__sim/reads" else test["reads"]
                return self.reply(200, "application/json", json.dumps({"ok": True, "reads": reads}).encode("utf-8"))
            if url.path == "/api/state":
                test["reads"] += 1
            r = ask(False, url.path, url.query, "")
            self.reply(r["status"], "application/json", r["body"].encode("utf-8"))

        def do_POST(self):
            url = urllib.parse.urlsplit(self.path)
            if url.path == "/api/upload":
                return self.upload(url)
            body = self.rfile.read(int(self.headers.get("Content-Length") or 0)).decode("utf-8")
            if url.path == "/api/do":
                time.sleep(test["slow"] / 1000)
                if test["refuse"] and json.loads(body or "{}").get("op") == test["refuse"]:
                    test["refuse"] = ""
                    return self.reply(400, "application/json", b'{"ok":false,"error":"Refused for the test"}')
            r = ask(True, url.path, url.query, body)
            self.reply(r["status"], "application/json", r["body"].encode("utf-8"))

    def upload(self, url):
        """A recording, the way the Hatch's web server takes one: asked about before the first byte, the bytes read
        in pieces (and here thrown away: the pretend Hatch keeps only the list), then finished or given up."""
        total = int(self.headers.get("Content-Length") or 0)
        if not (self.headers.get("Content-Type") or "").startswith("application/octet-stream"):
            self.rfile.read(total)
            return self.reply(415, "application/json", b'{"ok":false,"error":"Send the file itself"}')
        if total == 0:
            return self.reply(400, "application/json", b'{"ok":false,"error":"That file is empty"}')
        r = ask(True, url.path, url.query, "", upload=1, bytes=total)
        got = 0
        while got < total:
            piece = self.rfile.read(min(1460, total - got))
            if not piece:
                break
            got += len(piece)
        if r["status"] == 200:
            r = ask(True, url.path, "", "", upload=2 if got == total else 3)
        self.reply(r["status"], "application/json", r["body"].encode("utf-8"))

    Handler.upload = upload
    server = http.server.ThreadingHTTPServer((host, port), Handler)
    print(f"http://{host}:{server.server_address[1]}/", flush=True)
    try:
        server.serve_forever()
    finally:
        sim.kill()


if __name__ == "__main__":
    # A second argument is the address to listen on (0.0.0.0 to try the page from a phone on the same network).
    serve(int(sys.argv[1]) if len(sys.argv) > 1 else 8765, sys.argv[2] if len(sys.argv) > 2 else "127.0.0.1")
