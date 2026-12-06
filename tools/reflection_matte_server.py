"""Step 24 real-glass set: the local matte page. Draw each shot's reflection matte by hand, frame by frame.

    .venv\\Scripts\\python.exe tools\\reflection_matte_server.py          then open http://127.0.0.1:8765

Serves tools/reflection_matte/index.html and the previews that tools/reflection_matte_prep.py wrote under the set
root, and saves what you draw to <root>/<label>/mattes/:
    fNNNNNN.png   the matte at the SOURCE size: 255 = reflection, 0 = not
    fNNNNNN.json  the polygons (source pixels), and "empty": true for a frame with no reflection
Local only (binds 127.0.0.1), standard library only. Labels are the only names it ever sees or shows.
"""
from __future__ import annotations

import argparse
import base64
import json
import re
from http import HTTPStatus
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]
PAGE = REPO / "tools" / "reflection_matte" / "index.html"
MAP = REPO / "configs" / "local" / "glass_shots_1_5.json"
LABEL = re.compile(r"^[gn]\d{2}$")
FRAME = re.compile(r"^\d{1,7}$")
PNG_HEAD = b"\x89PNG\r\n\x1a\n"


def default_root() -> Path:
    try:
        return Path(json.loads(MAP.read_text(encoding="utf-8"))["root"])
    except (OSError, KeyError, ValueError):
        return Path("G:/datasets/corpora/rudra_reflection_real_1_5")


class Handler(BaseHTTPRequestHandler):
    root: Path = default_root()

    def log_message(self, fmt, *args):   # quiet
        pass

    def _send(self, code: int, body: bytes, ctype: str) -> None:
        self.send_response(code)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        self.wfile.write(body)

    def _json(self, obj, code: int = 200) -> None:
        self._send(code, json.dumps(obj).encode(), "application/json")

    def _shot(self, label: str) -> dict | None:
        p = self.root / label / "shot.json"
        return json.loads(p.read_text(encoding="utf-8")) if p.exists() else None

    def _status(self, label: str, shot: dict) -> dict:
        out = {}
        for i in shot["frames"]:
            j = self.root / label / "mattes" / f"f{i:06d}.json"
            if j.exists():
                d = json.loads(j.read_text(encoding="utf-8"))
                out[str(i)] = "empty" if d.get("empty") else "done"
        return out

    def do_GET(self):
        parts = [p for p in self.path.split("?")[0].split("/") if p]
        if not parts:
            return self._send(200, PAGE.read_bytes(), "text/html; charset=utf-8")
        if parts == ["api", "shots"]:
            rows = []
            for d in sorted(self.root.glob("[gn][0-9][0-9]")):
                s = self._shot(d.name)
                if s:
                    st = self._status(d.name, s)
                    rows.append({"label": d.name, "kind": s["kind"], "category": s["category"], "bits": s["bits"],
                                 "n": len(s["frames"]), "done": len(st)})
            return self._json(rows)
        if len(parts) == 3 and parts[:2] == ["api", "shot"] and LABEL.match(parts[2]):
            s = self._shot(parts[2])
            if not s:
                return self._json({"error": "not prepared"}, 404)
            s.pop("source_hash", None)
            s["status"] = self._status(parts[2], s)
            return self._json(s)
        if len(parts) == 4 and parts[:2] == ["api", "matte"] and LABEL.match(parts[2]) and FRAME.match(parts[3]):
            j = self.root / parts[2] / "mattes" / f"f{int(parts[3]):06d}.json"
            return self._json(json.loads(j.read_text(encoding="utf-8")) if j.exists() else {"polys": []})
        if len(parts) == 3 and parts[0] == "img" and LABEL.match(parts[1]) and FRAME.match(parts[2]):
            p = self.root / parts[1] / "preview" / f"f{int(parts[2]):06d}.jpg"
            if p.exists():
                return self._send(200, p.read_bytes(), "image/jpeg")
        self._json({"error": "not found"}, 404)

    def do_POST(self):
        parts = [p for p in self.path.split("?")[0].split("/") if p]
        if not (len(parts) == 4 and parts[:2] == ["api", "matte"] and LABEL.match(parts[2]) and FRAME.match(parts[3])):
            return self._json({"error": "bad path"}, 400)
        label, frame = parts[2], int(parts[3])
        s = self._shot(label)
        if not s or frame not in s["frames"]:
            return self._json({"error": "frame not in this shot"}, 400)
        n = int(self.headers.get("Content-Length", "0"))
        if n <= 0 or n > 64 << 20:
            return self._json({"error": "size"}, 400)
        body = json.loads(self.rfile.read(n))
        png = base64.b64decode(body.get("png", "").split(",", 1)[-1] or b"")
        if not png.startswith(PNG_HEAD):
            return self._json({"error": "not a png"}, 400)
        d = self.root / label / "mattes"
        d.mkdir(parents=True, exist_ok=True)
        polys = [{"pts": [[float(x), float(y)] for x, y in p["pts"]], "sub": bool(p.get("sub"))}
                 for p in body.get("polys", []) if len(p.get("pts", [])) >= 3]
        empty = bool(body.get("empty")) and not polys
        (d / f"f{frame:06d}.png").write_bytes(png)
        (d / f"f{frame:06d}.json").write_text(json.dumps(
            {"label": label, "frame": frame, "w": s["w"], "h": s["h"], "empty": empty, "polys": polys}),
            encoding="utf-8")
        self._json({"ok": True, "status": "empty" if empty else "done"})


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--root", type=Path, default=None)
    ap.add_argument("--port", type=int, default=8765)
    a = ap.parse_args(argv)
    if a.root:
        Handler.root = a.root
    print(f"matte page: http://127.0.0.1:{a.port}   (set: {Handler.root})   Ctrl+C to stop")
    ThreadingHTTPServer(("127.0.0.1", a.port), Handler).serve_forever()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
