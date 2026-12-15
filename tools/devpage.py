"""Work on the page without redeploying: serves web/index.html on :8081, passes everything else to the VM on :8080."""
import http.server, urllib.request, pathlib, sys
P = pathlib.Path(__file__).resolve().parent.parent/'web/index.html'
class H(http.server.BaseHTTPRequestHandler):
    def log_message(self, *a): pass
    def do_GET(self):
        if self.path == '/': b = P.read_bytes(); self.send_response(200); self.send_header('Content-Type', 'text/html'); self.end_headers(); self.wfile.write(b); return
        self.go('GET')
    def do_POST(self): self.go('POST')
    def go(self, m):
        try: r = urllib.request.urlopen(urllib.request.Request('http://localhost:8080'+self.path, method=m))
        except Exception as e: self.send_error(502, str(e)); return
        self.send_response(r.status); self.send_header('Content-Type', r.headers['Content-Type']); self.end_headers()
        try:
            while (b := r.read1(65536)): self.wfile.write(b); self.wfile.flush()
        except (BrokenPipeError, ConnectionResetError): pass
http.server.ThreadingHTTPServer(('127.0.0.1', 8081), H).serve_forever()
