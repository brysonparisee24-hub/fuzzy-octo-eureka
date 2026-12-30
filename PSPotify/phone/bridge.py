#!/usr/bin/env python3
"""Runs on the phone (Termux). Talks HTTPS to Spotify, plain HTTP to the PSP."""
import base64, colorsys, hashlib, hmac, io, json, os, secrets, struct, sys, threading, time
import unicodedata, urllib.error, urllib.parse, urllib.request
from http.server import BaseHTTPRequestHandler, HTTPServer

try:
    from PIL import Image
except ImportError:
    Image = None

CONFIG = os.path.join(os.path.dirname(os.path.abspath(__file__)), "config.json")
REDIRECT = "http://127.0.0.1:8888/callback"
SCOPES = "user-read-playback-state user-modify-playback-state"
GREEN = (30, 215, 96)
cfg, token = {}, {"value": "", "expires": 0}
cache = {"time": 0, "data": None}
cover = {"url": None, "raw": b"", "rgb": GREEN, "id": "-"}


def save():
    with open(CONFIG, "w") as f:
        json.dump(cfg, f)
    os.chmod(CONFIG, 0o600)


def token_request(fields):
    fields["client_id"] = cfg["client_id"]
    req = urllib.request.Request("https://accounts.spotify.com/api/token",
                                 urllib.parse.urlencode(fields).encode())
    with urllib.request.urlopen(req, timeout=10) as r:
        d = json.load(r)
    token["value"], token["expires"] = d["access_token"], time.time() + d["expires_in"] - 60
    if d.get("refresh_token"):
        cfg["refresh_token"] = d["refresh_token"]
        save()


def login():
    verifier = secrets.token_urlsafe(64)
    state = secrets.token_urlsafe(16)
    challenge = base64.urlsafe_b64encode(hashlib.sha256(verifier.encode()).digest()).rstrip(b"=")
    url = "https://accounts.spotify.com/authorize?" + urllib.parse.urlencode({
        "client_id": cfg["client_id"], "response_type": "code", "redirect_uri": REDIRECT,
        "scope": SCOPES, "state": state, "code_challenge_method": "S256",
        "code_challenge": challenge.decode()})
    result = {}

    class Callback(BaseHTTPRequestHandler):
        def do_GET(self):
            q = urllib.parse.parse_qs(urllib.parse.urlparse(self.path).query)
            ok = q.get("state") == [state] and "code" in q
            if ok:
                result["code"] = q["code"][0]
            self.send_response(200 if ok else 400)
            self.end_headers()
            self.wfile.write(b"Logged in. Go back to Termux." if ok else b"Login failed.")

        def log_message(self, *a):
            pass

    server = HTTPServer(("127.0.0.1", 8888), Callback)
    print("\nOpen this link in your phone's browser:\n\n" + url + "\n")
    while "code" not in result:
        server.handle_request()
    server.server_close()
    token_request({"grant_type": "authorization_code", "code": result["code"],
                   "redirect_uri": REDIRECT, "code_verifier": verifier})


def api(method, path):
    if time.time() > token["expires"]:
        token_request({"grant_type": "refresh_token", "refresh_token": cfg["refresh_token"]})
    req = urllib.request.Request("https://api.spotify.com/v1/me/player" + path, method=method,
                                 data=None if method == "GET" else b"",
                                 headers={"Authorization": "Bearer " + token["value"]})
    with urllib.request.urlopen(req, timeout=8) as r:
        body = r.read()
    if method == "GET" and r.status == 200 and body:
        return json.loads(body)
    return None


def ascii_text(s):
    s = "".join(c for c in unicodedata.normalize("NFKD", s) if not unicodedata.combining(c))
    s = s.encode("ascii", "replace").decode()
    return " ".join(s.split())[:90]


def theme_colour(img):
    """Most common vivid colour in the cover, brightened so it reads on screen."""
    pixels = img.resize((32, 32)).tobytes()
    bins = {}
    for i in range(0, len(pixels), 3):
        r, g, b = pixels[i:i + 3]
        h, s, v = colorsys.rgb_to_hsv(r / 255, g / 255, b / 255)
        if s > 0.25 and v > 0.2:
            e = bins.setdefault(int(h * 12), [0, 0, 0, 0])
            weight = s * v
            e[0] += weight
            e[1] += r * weight
            e[2] += g * weight
            e[3] += b * weight
    if not bins:
        return (170, 170, 190)          # black and white cover
    w, r, g, b = max(bins.values())
    h, s, v = colorsys.rgb_to_hsv(r / w / 255, g / w / 255, b / w / 255)
    return tuple(int(c * 255) for c in colorsys.hsv_to_rgb(h, s, max(v, 0.85)))


def convert_cover(data):
    img = Image.open(io.BytesIO(data)).convert("RGB").resize((128, 128))
    px = img.tobytes()
    raw = b"".join(struct.pack("<H", (px[i] >> 3) << 11 | (px[i+1] >> 2) << 5 | px[i+2] >> 3)
                   for i in range(0, len(px), 3))
    return raw, theme_colour(img)


def load_cover(url):
    if url == cover["url"]:
        return
    cover.update(url=url, raw=b"", rgb=GREEN, id="-")
    if not url or Image is None:
        return
    try:
        with urllib.request.urlopen(url, timeout=8) as r:
            raw, rgb = convert_cover(r.read())
        cover.update(raw=raw, rgb=rgb, id=hashlib.md5(url.encode()).hexdigest()[:12])
    except Exception as e:
        print("cover failed:", e)
        cover["url"] = None


def reply(playing, title, artist, progress, duration, volume, status):
    fields = [int(playing), ascii_text(title), ascii_text(artist), progress, duration, volume,
              *cover["rgb"], cover["id"], ascii_text(status)]
    return ("\n".join(map(str, fields)) + "\n").encode()


def status(note=""):
    if not cache["data"] or time.time() - cache["time"] > 1.5:
        cache.update(data=api("GET", "?additional_types=episode") or {}, time=time.time())
    d = cache["data"]
    item = d.get("item")
    if not item:
        load_cover(None)
        return reply(0, "Nothing playing", "Press play in Spotify", 0, 0, -1, note)
    album = item.get("album") or item.get("show") or {}
    images = item.get("images") or album.get("images") or []
    load_cover(images[min(1, len(images) - 1)]["url"] if images else None)
    artists = ", ".join(a["name"] for a in item.get("artists", [])) or album.get("name", "")
    device = d.get("device") or {}
    volume = device.get("volume_percent")
    if not device.get("supports_volume", True) or volume is None:
        volume = -1
    return reply(d.get("is_playing", False), item.get("name", ""), artists,
                 d.get("progress_ms") or 0, item.get("duration_ms", 0), volume,
                 note or "Playing on " + device.get("name", "your phone"))


def command(name):
    note = ""
    try:
        status()
        d = cache["data"]
        if name == "toggle":
            api("PUT", "/pause" if d.get("is_playing") else "/play")
        elif name in ("next", "prev"):
            api("POST", "/next" if name == "next" else "/previous")
        else:
            volume = (d.get("device") or {}).get("volume_percent")
            if volume is not None:
                volume = max(0, min(100, volume + (10 if name == "volup" else -10)))
                api("PUT", "/volume?volume_percent=%d" % volume)
        time.sleep(0.4)                 # give Spotify a moment to update
        cache["time"] = 0
    except urllib.error.HTTPError as e:
        note = {403: "Spotify refused (Premium? volume?)",
                404: "Open Spotify and press play once"}.get(e.code, "Spotify error %d" % e.code)
    return status(note)


class Handler(BaseHTTPRequestHandler):
    timeout = 10

    def do_GET(self):
        parts = self.path.strip("/").split("/")
        if len(parts) != 2 or not hmac.compare_digest(parts[0].encode(), cfg["key"].encode()):
            return self.send_error(403)
        name = parts[1]
        try:
            if name == "art":
                body = cover["raw"]
            elif name == "s":
                body = status()
            elif name in ("toggle", "next", "prev", "volup", "voldown"):
                body = command(name)
            else:
                return self.send_error(404)
        except Exception as e:
            print("error:", e)
            body = reply(0, "Phone app error", "", 0, 0, -1, str(e))
        self.send_response(200)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *a):          # keeps the key out of the log
        pass


def main():
    if os.path.exists(CONFIG):
        with open(CONFIG) as f:
            cfg.update(json.load(f))
    if "client_id" not in cfg:
        cfg["client_id"] = input("Spotify Client ID: ").strip()
    cfg.setdefault("key", secrets.token_hex(8))
    save()
    if "refresh_token" not in cfg or "--login" in sys.argv:
        login()
    if Image is None:
        print("Pillow not installed: no album art or colour changes.")
    print("\nPut this line in server.txt on the PSP:\n\n    auto " + cfg["key"] + "\n")
    print("Running. Leave this open.")
    HTTPServer(("0.0.0.0", 8080), Handler).serve_forever()


if __name__ == "__main__":
    main()
