#!/usr/bin/env python3
"""Serve the patched Vial Web build with WebAssembly thread headers."""

import http.server
import pathlib


class Handler(http.server.SimpleHTTPRequestHandler):
    def end_headers(self):
        self.send_header("Cross-Origin-Opener-Policy", "same-origin")
        self.send_header("Cross-Origin-Embedder-Policy", "require-corp")
        self.send_header("Cross-Origin-Resource-Policy", "same-origin")
        self.send_header("Cache-Control", "no-store")
        super().end_headers()


if __name__ == "__main__":
    root = pathlib.Path(__file__).resolve().parent.parent / "vial-web-6095"
    server = http.server.ThreadingHTTPServer(
        ("127.0.0.1", 8766),
        lambda *args, **kwargs: Handler(*args, directory=root, **kwargs),
    )
    print("Serving patched Vial Web at http://127.0.0.1:8766/")
    server.serve_forever()
