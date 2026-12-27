"""A stand-in for Apple's music search and its cover images."""

import http.server
import json
import pathlib
import threading
import urllib.parse

PORT = 16080
COVER = (pathlib.Path(__file__).parent / "cover.jpg").read_bytes()
RESULTS = {
    "Dreams Fleetwood Mac": [("Some Tribute Band", "tribute"), ("Fleetwood Mac", "rumours")],
    "Missing Fleetwood Mac": [("Fleetwood Mac", "missing")],
    "Broken Fleetwood Mac": [("Fleetwood Mac", "broken")],
    "Carol Mary Mary": [("Amy Grant", "wrong")],
}


class Covers(http.server.BaseHTTPRequestHandler):
    searches = []
    images = []

    def do_GET(self):
        url = urllib.parse.urlparse(self.path)
        if url.path == "/search":
            term = urllib.parse.parse_qs(url.query)["term"][0]
            self.searches.append(term)
            found = [{"artistName": artist, "artworkUrl100": f"http://127.0.0.1:{PORT}/{name}/100x100bb.jpg"}
                     for artist, name in RESULTS.get(term, [])]
            self.reply("text/javascript", json.dumps({"resultCount": len(found), "results": found}).encode())
        else:
            self.images.append(url.path)
            name = url.path.split("/")[1]
            self.reply("image/jpeg", b"not a picture" if name == "broken" else COVER, 404 if name == "missing" else 200)

    def reply(self, kind, body, status=200):
        self.send_response(status)
        self.send_header("Content-Type", kind)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *_):
        pass


def serve():
    server = http.server.ThreadingHTTPServer(("127.0.0.1", PORT), Covers)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    return Covers
