#!/usr/bin/env python3
"""Serve repo/media/ to Safari on the S7 (or any browser) over HTTP.

Why not `python3 -m http.server`: its SimpleHTTPRequestHandler does not answer
Range requests.  iOS Safari's media stack sends `Range: bytes=0-1` before it
opens an <audio> element and treats a 200 reply as an unsupported stream; the
player then shows "error" even though the file is a valid AAC-LC track.  This
server answers 206/Content-Range, keeps HTTP/1.1 connections alive, sets the
right MIME types, and never lists a directory.

The audio tracks are 48 kHz on purpose: HakiosAudio.driver advertises exactly
HakiosAudio's 48 kHz, 16-bit stereo format (gpu/hakios-audio/hakios.audio.h).
44.1 kHz files are not wrong, but this removes one more conversion from the
path.  Each track also has an MP3 fallback and there is a 5 s PCM WAV tone for
isolating the speaker from the decoders.

Usage:
    tools/serve_media.py [--port 8080] [--bind 0.0.0.0] [--root DIR]
"""

from __future__ import annotations

import argparse
import html
import json
import mimetypes
import os
import posixpath
import re
import socket
import sys
import urllib.parse
from http import HTTPStatus
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

VERSION = "1.1"
RANGE_RE = re.compile(r"^bytes=(\d*)-(\d*)$")

EXTRA_TYPES = {
    ".m4a": "audio/mp4",
    ".mp3": "audio/mpeg",
    ".wav": "audio/wav",
    ".jpg": "image/jpeg",
    ".jpeg": "image/jpeg",
    ".html": "text/html; charset=utf-8",
    ".md": "text/markdown; charset=utf-8",
    ".css": "text/css; charset=utf-8",
    ".js": "text/javascript; charset=utf-8",
    ".json": "application/json",
}


class MediaHandler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"
    server_version = "herolte-media/" + VERSION
    root = "."

    # -- helpers ---------------------------------------------------------
    def _path_for(self, url_path: str) -> str | None:
        """Map a URL path below root; None if it escapes the root."""
        path = urllib.parse.unquote(url_path.split("?", 1)[0].split("#", 1)[0])
        path = posixpath.normpath(path)
        parts = [p for p in path.split("/") if p not in ("", ".")]
        if any(p == ".." for p in parts):
            return None
        full = os.path.realpath(os.path.join(self.root, *parts))
        root = os.path.realpath(self.root)
        if full != root and not full.startswith(root + os.sep):
            return None
        return full

    def _content_type(self, path: str) -> str:
        ext = os.path.splitext(path)[1].lower()
        if ext in EXTRA_TYPES:
            return EXTRA_TYPES[ext]
        return mimetypes.guess_type(path)[0] or "application/octet-stream"

    def _send_common(self, status: int, length: int, ctype: str, extra=None):
        self.send_response(status)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(length))
        self.send_header("Accept-Ranges", "bytes")
        self.send_header("Cache-Control", "no-cache")
        self.send_header("X-Content-Type-Options", "nosniff")
        for key, value in (extra or {}).items():
            self.send_header(key, value)
        self.end_headers()

    def _error(self, status: int, text: str):
        body = (text + "\n").encode("utf-8")
        self._send_common(status, len(body), "text/plain; charset=utf-8")
        if self.command != "HEAD":
            self.wfile.write(body)

    # -- GET / HEAD ------------------------------------------------------
    def do_HEAD(self):
        self._serve(send_body=False)

    def do_GET(self):
        self._serve(send_body=True)

    def _serve(self, send_body: bool):
        if self.path.rstrip("/") == "/health":
            body = json.dumps({"ok": True, "version": VERSION, "root": os.path.realpath(self.root)}).encode()
            self._send_common(HTTPStatus.OK, len(body), "application/json")
            if send_body:
                self.wfile.write(body)
            return

        path = self._path_for(self.path)
        if path is None:
            self._error(HTTPStatus.FORBIDDEN, "path outside the media directory")
            return
        if os.path.isdir(path):
            index = os.path.join(path, "index.html")
            if not os.path.isfile(index):
                self._error(HTTPStatus.NOT_FOUND, "directory listing is disabled")
                return
            path = index
        if not os.path.isfile(path):
            self._error(HTTPStatus.NOT_FOUND, "not found")
            return

        size = os.path.getsize(path)
        ctype = self._content_type(path)
        range_header = self.headers.get("Range")
        start, end = 0, size - 1
        partial = False
        if range_header:
            match = RANGE_RE.match(range_header.strip())
            if not match:
                self._error(HTTPStatus.REQUESTED_RANGE_NOT_SATISFIABLE, "bad range")
                return
            first, last = match.group(1), match.group(2)
            if first == "":
                # suffix range: last N bytes
                if last == "":
                    self._error(HTTPStatus.REQUESTED_RANGE_NOT_SATISFIABLE, "bad range")
                    return
                count = int(last)
                start = max(0, size - count)
                end = size - 1
            else:
                start = int(first)
                end = int(last) if last else size - 1
            if start >= size or end < start:
                self.send_response(HTTPStatus.REQUESTED_RANGE_NOT_SATISFIABLE)
                self.send_header("Content-Range", f"bytes */{size}")
                self.send_header("Content-Length", "0")
                self.end_headers()
                return
            end = min(end, size - 1)
            partial = True

        length = end - start + 1
        headers = {
            "Content-Disposition": "inline",
            "Last-Modified": self.date_time_string(int(os.path.getmtime(path))),
        }
        if partial:
            headers["Content-Range"] = f"bytes {start}-{end}/{size}"
        status = HTTPStatus.PARTIAL_CONTENT if partial else HTTPStatus.OK
        self._send_common(status, length, ctype, headers)
        if not send_body or self.command == "HEAD":
            return
        try:
            with open(path, "rb") as f:
                f.seek(start)
                remaining = length
                while remaining > 0:
                    chunk = f.read(min(256 * 1024, remaining))
                    if not chunk:
                        break
                    self.wfile.write(chunk)
                    remaining -= len(chunk)
        except (BrokenPipeError, ConnectionResetError, OSError):
            # Safari closes range probes and seeks all the time; not an error.
            pass

    # -- logging ---------------------------------------------------------
    def log_message(self, fmt, *args):
        sys.stderr.write("%s - %s\n" % (self.address_string(), fmt % args))


def main(argv=None):
    here = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--port", type=int, default=int(os.environ.get("PORT", "8080")))
    ap.add_argument("--bind", default=os.environ.get("BIND", "0.0.0.0"))
    ap.add_argument("--root", default=os.path.join(here, "media"))
    args = ap.parse_args(argv)

    root = os.path.realpath(args.root)
    if not os.path.isfile(os.path.join(root, "index.html")):
        ap.error(f"{root} has no index.html")
    MediaHandler.root = root
    httpd = ThreadingHTTPServer((args.bind, args.port), MediaHandler)
    httpd.daemon_threads = True
    try:
        ip = socket.gethostbyname(socket.gethostname())
    except OSError:
        ip = "<PC-IP>"
    print(f"herolte media server {VERSION}: {root}", flush=True)
    print(f"Open on the S7: http://{ip}:{args.port}/", flush=True)
    print("Ctrl-C to stop.", flush=True)
    try:
        httpd.serve_forever()
    except KeyboardInterrupt:
        pass
    finally:
        httpd.server_close()


if __name__ == "__main__":
    main()
