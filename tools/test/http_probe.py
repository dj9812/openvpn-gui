# -*- coding: utf-8 -*-
"""Functional probe for http_relay:
 1. start an HTTP echo server on 127.0.0.1:18099 that echoes Host + XFF
 2. start the relay (127.0.0.1:18081 -> 127.0.0.1:18099) via the probe exe
 3. send two requests over one keep-alive connection through the relay
 4. verify both responses show the rewritten Host and the injected XFF
"""
import http.server
import socket
import subprocess
import sys
import threading

hits = []

class Echo(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"
    def do_GET(self):
        print("raw line:", repr(self.raw_requestline))
        hits.append((self.headers.get("Host", ""), self.headers.get("X-Forwarded-For", "")))
        body = ("host=%s xff=%s" % hits[-1]).encode()
        self.send_response(200)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)
    def log_message(self, *a):
        pass

srv = http.server.ThreadingHTTPServer(("127.0.0.1", 18099), Echo)
threading.Thread(target=srv.serve_forever, daemon=True).start()

probe = subprocess.run(["http_probe.exe"], capture_output=True, text=True, timeout=60)
if probe.stderr:
    print("--- relay debug ---")
    print(probe.stderr.strip())
    print("--- end debug ---")
print(probe.stdout.strip())

srv.shutdown()
ok = probe.returncode == 0 and "PASS" in probe.stdout
print("RESULT:", "PASS" if ok else "FAIL")
sys.exit(0 if ok else 1)
