#!/usr/bin/env python3
"""
DYMO LabelWriter 550 Local Studio Server (zero third-party dependencies).
Talks directly to the printer via the native macOS IOKit USB helper (./dymo_usb).
"""
import base64
import http.server
import json
import os
import socketserver
import struct
import subprocess
import sys
import threading
import time
import uuid
from urllib.parse import urlparse

BASE_DIR = os.path.dirname(os.path.abspath(__file__))
USB_BIN = os.path.join(BASE_DIR, "dymo_usb")
INDEX_HTML = os.path.join(BASE_DIR, "index.html")
FONTS_DIR = os.path.join(BASE_DIR, "fonts")
ICONS_DIR = os.path.join(BASE_DIR, "icons")
SAVED_FILE = os.path.join(BASE_DIR, "saved_labels.json")
USB_LOCK = threading.Lock()
SAVED_LOCK = threading.Lock()

# Comprehensive DYMO LabelWriter SKU catalog (cross_mm = printhead axis, feed_mm = feed axis)
# Note: LabelWriter 550 printhead is 57 mm (672 dots at 300 DPI); max physical media width ~62 mm.
def _sku(name, cross_mm, feed_mm, category, use_case, layout="1-up", material="paper", aka="", each_mm=None, gap_mm=0.0):
    entry = {
        "name": name,
        "cross_mm": float(cross_mm),
        "feed_mm": float(feed_mm),
        "category": category,
        "layout": layout,
        "material": material,
        "use_case": use_case,
        "aka": aka,
    }
    if each_mm:
        entry["each_mm"] = each_mm
        entry["gap_mm"] = float(gap_mm)
    return entry


_SHIPPING_54 = _sku(
    "Shipping / Name Badge", 54, 101, "shipping",
    "Best all-rounder for multi-up cut-out parts sheets, parcels & badges",
    aka="S0722430 · 99014",
)
_SHIPPING_59 = _sku(
    "Large Shipping", 59, 102, "shipping",
    "Widest 550 shipping roll — extra width for multi-up cut-out grids",
    aka="30256 · 2112283",
)
_ADDR_28 = _sku(
    "Standard Address", 28, 89, "address",
    "Classic address strip — fits 1×2 or 1×3 drawer labels neatly",
    aka="S0722370 · 99010 · 30252",
)
_ADDR_36 = _sku(
    "Large Address", 36, 89, "address",
    "Taller address & medium storage-bin labels with room for icons",
    aka="S0722400 · 99012 · 30321",
)
_RETURN_25 = _sku(
    "Return Address / Small Bin", 25, 54, "address",
    "Single-bin sticker (no cutting), return address & QR asset tags",
    aka="S0722520 · 11352 · 30336",
)
_MP_32 = _sku(
    "Multi-Purpose Medium", 32, 57, "parts",
    "Popular single-drawer parts bin label, barcodes & component boxes",
    aka="S0722540 · 11354",
)
_MP_57_WIDE = _sku(
    "Multi-Purpose Wide", 57, 32, "parts",
    "Wide low-profile drawer fronts — prints landscape straight off the roll",
    aka="30334",
)
_MP_SQUARE = _sku(
    "Square Multi-Purpose", 25, 25, "parts",
    "Compact square sticker for QR codes, lid tops & tiny drawers",
    aka="30332",
)
_MP_TINY_1UP = _sku(
    "Small Multi-Purpose", 13, 25, "parts",
    "Ultra-compact single peel-off sticker for tiny organizer cells",
    aka="S0722530 · 11353",
)
_MP_2UP_TINY = _sku(
    "2-Up Micro Multi-Purpose", 54, 13, "parts",
    "Two 25×13 mm peel-off stickers side by side per row — zero cutting",
    layout="2-up", aka="30333", each_mm=[25.0, 13.0], gap_mm=3.0,
)
_MP_REM_19 = _sku(
    "Removable Multi-Purpose", 19, 51, "parts",
    "Peels off cleanly without residue — great for re-usable parts bins",
    material="removable", aka="S0722550 · 11355 · 30330",
)
_BADGE_41 = _sku(
    "Removable Name Badge", 41, 89, "shipping",
    "Clean-peel adhesive for temporary bin headers, kits & visitor badges",
    material="removable", aka="S0722560 · 11356",
)
_MINI_11 = _sku(
    "Mini / Cable Strip", 11, 54, "parts",
    "Skinny 11 mm strip for thin drawer lips, cable wraps & SMD trays",
    aka="S0722510 · 11351",
)
_CONT_54 = _sku(
    "Continuous Paper Roll", 54, 100, "parts",
    "Unbroken 54 mm roll (no pre-cut gaps) — print custom lengths & trim",
    layout="continuous", aka="S0722440 · 99015",
)
_FILE_12 = _sku(
    "Suspension File Tab", 12, 50, "filing",
    "Narrow hanging-file inserts and slim organizer rail strips",
    aka="S0722460 · 99017",
)
_FILE_14 = _sku(
    "File Folder Strip", 14, 87, "filing",
    "Long narrow strip for folder tabs, shelf edges & PCB racks",
    aka="30327",
)
_SPINE_38 = _sku(
    "Lever Arch Spine (Small)", 38, 190, "filing",
    "Long 190 mm binder spine or wide workbench drawer-bank header",
    aka="S0722470 · 99018",
)
_SPINE_59 = _sku(
    "Lever Arch Spine (Large)", 59, 190, "filing",
    "Wide 190 mm binder spine, tool-chest rail or tall cabinet label",
    aka="S0722480 · 99019",
)
_DUR_25_54 = _sku(
    "Durable Multi-Purpose Small", 25, 54, "durable",
    "Water, oil & tear-resistant poly — tough single-bin workshop stickers",
    material="durable", aka="1933081",
)
_DUR_57_32 = _sku(
    "Durable Multi-Purpose Wide", 57, 32, "durable",
    "Heavy-duty waterproof poly for rugged tool drawers & storage totes",
    material="durable", aka="1933083",
)
_DUR_59_102 = _sku(
    "Durable Large Shipping", 59, 102, "durable",
    "Waterproof poly sheet — ideal for cut-out workshop bin labels",
    material="durable", aka="1933084",
)
_DUR_25_89 = _sku(
    "Durable Shelf & Rack Strip", 25, 89, "durable",
    "Weatherproof poly strip for shelving, breaker panels & equipment",
    material="durable", aka="1933085",
)
_DUR_19_64 = _sku(
    "Durable Slim Bin Label", 19, 64, "durable",
    "Oil & moisture resistant slim poly for narrow drawer pulls",
    material="durable", aka="1933087",
)
_DUR_CONT_54 = _sku(
    "Durable Continuous Poly", 54, 100, "durable",
    "Continuous waterproof poly tape — cut any length for workshop gear",
    layout="continuous", material="durable", aka="1933086",
)
_XL_4X6 = _sku(
    "Extra Large Shipping (4×6 in)", 104, 159, "shipping",
    "Full-size courier shipping label (LabelWriter 5XL only)",
    aka="S0904980 · 1744907",
)

SKU_CATALOG = {
    # Shipping / Name Badge
    "S0722430": _SHIPPING_54,
    "99014":    _SHIPPING_54,
    "S0722420": _SHIPPING_54,
    "30256":    _SHIPPING_59,
    "2112283":  _SHIPPING_59,
    "S0722560": _BADGE_41,
    "11356":    _BADGE_41,
    # Parts & Multi-Purpose
    "S0722540": _MP_32,
    "11354":    _MP_32,
    "30334":    _MP_57_WIDE,
    "30332":    _MP_SQUARE,
    "30333":    _MP_2UP_TINY,
    "S0722530": _MP_TINY_1UP,
    "11353":    _MP_TINY_1UP,
    "S0722550": _MP_REM_19,
    "11355":    _MP_REM_19,
    "S0722510": _MINI_11,
    "11351":    _MINI_11,
    "S0722440": _CONT_54,
    "99015":    _CONT_54,
    # Address
    "S0722370": _ADDR_28,
    "99010":    _ADDR_28,
    "30252":    _ADDR_28,
    "30251":    _ADDR_28,
    "2112285":  _ADDR_28,
    "S0722400": _ADDR_36,
    "99012":    _ADDR_36,
    "30321":    _ADDR_36,
    "2112286":  _ADDR_36,
    "S0722520": _RETURN_25,
    "11352":    _RETURN_25,
    "30336":    _RETURN_25,
    "30330":    _MP_REM_19,
    # Durable
    "1933081":  _DUR_25_54,
    "1933083":  _DUR_57_32,
    "1933084":  _DUR_59_102,
    "1933085":  _DUR_25_89,
    "1933087":  _DUR_19_64,
    "1933086":  _DUR_CONT_54,
    # Filing & Specialty
    "S0722460": _FILE_12,
    "99017":    _FILE_12,
    "30327":    _FILE_14,
    "S0722470": _SPINE_38,
    "99018":    _SPINE_38,
    "S0722480": _SPINE_59,
    "99019":    _SPINE_59,
    # 5XL Extra Large (auto-filtered out for 550 / 550 Turbo)
    "S0904980": _XL_4X6,
    "1744907":  _XL_4X6,
}

PRINT_STATUS_NAMES = {
    0: "Idle",
    1: "Printing",
    2: "Error",
    3: "Cancel",
    4: "Waking up",
    5: "Locked by another host",
}

BAY_STATUS_NAMES = {
    0: "Unknown",
    1: "Cover open",
    2: "No labels loaded",
    3: "Labels not inserted properly",
    4: "Media present (status unknown)",
    5: "Roll empty",
    6: "Media OK (critically low)",
    7: "Media OK (low)",
    8: "Media OK",
    9: "Paper jam",
    10: "Non-genuine / counterfeit roll (RFID rejected)",
}

MODEL_BY_PID = {
    "0x0028": {"name": "DYMO LabelWriter 550", "max_head_dots": 672, "max_cross_mm": 57.0, "max_media_mm": 62.0},
    "0x0029": {"name": "DYMO LabelWriter 550 Turbo", "max_head_dots": 672, "max_cross_mm": 57.0, "max_media_mm": 62.0},
    "0x002a": {"name": "DYMO LabelWriter 5XL", "max_head_dots": 1248, "max_cross_mm": 105.7, "max_media_mm": 106.0},
}


def run_usb(args, stdin_bytes=None, timeout=25):
    with USB_LOCK:
        proc = subprocess.run(
            [USB_BIN] + args,
            input=stdin_bytes,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            timeout=timeout,
        )
    return proc.returncode, proc.stdout.decode("utf-8", errors="replace"), proc.stderr.decode("utf-8", errors="replace")


def parse_kv(text):
    out = {}
    for line in text.splitlines():
        if "=" in line:
            k, v = line.split("=", 1)
            out[k.strip()] = v.strip()
    return out


def decode_status_hex(hex_str):
    raw = bytes.fromhex(hex_str)
    if len(raw) < 29:
        return {"raw_hex": hex_str, "error": "short status frame"}
    p_status = raw[0]
    job_id = struct.unpack_from("<I", raw, 1)[0]
    label_idx = struct.unpack_from("<H", raw, 5)[0]
    head_status = raw[8]
    density = raw[9]
    bay_status = raw[10]
    sku_raw = raw[11:23]
    sku = sku_raw.split(b"\x00", 1)[0].decode("ascii", errors="ignore").strip()
    error_id = struct.unpack_from("<I", raw, 23)[0]
    remaining = struct.unpack_from("<H", raw, 27)[0]
    media_info = SKU_CATALOG.get(sku)
    return {
        "print_status": p_status,
        "print_status_text": PRINT_STATUS_NAMES.get(p_status, f"Unknown ({p_status})"),
        "job_id": job_id,
        "label_index": label_idx,
        "head_status": head_status,
        "density": density,
        "bay_status": bay_status,
        "bay_status_text": BAY_STATUS_NAMES.get(bay_status, f"Unknown ({bay_status})"),
        "ready": (p_status in (0, 4)) and (bay_status in (6, 7, 8)) and (error_id == 0),
        "sku": sku,
        "media": media_info,
        "error_id": error_id,
        "remaining_labels": remaining,
        "raw_hex": hex_str,
    }


def decode_version_hex(hex_str):
    raw = bytes.fromhex(hex_str)
    if len(raw) < 32:
        return {"raw_hex": hex_str}
    hw = raw[0:16].split(b"\x00", 1)[0].decode("utf-8", errors="ignore").strip()
    fw_kind = raw[16:20].decode("ascii", errors="ignore").strip()
    fw_maj = raw[20:24].decode("ascii", errors="ignore").strip()
    fw_min = raw[24:28].decode("ascii", errors="ignore").strip()
    fw_date = raw[28:32].decode("ascii", errors="ignore").strip()
    return {
        "hardware": hw,
        "firmware": f"{fw_kind} {fw_maj}.{fw_min} ({fw_date})",
    }


def get_printer_status():
    rc, stdout, stderr = run_usb(["info"])
    if rc != 0:
        return {
            "connected": False,
            "error": stderr.strip() or f"dymo_usb exited with {rc}",
        }
    kv = parse_kv(stdout)
    pid = kv.get("PID", "").lower()
    model = MODEL_BY_PID.get(pid, {"name": f"DYMO Printer ({pid})", "max_head_dots": 672, "max_cross_mm": 57.0, "max_media_mm": 62.0})
    max_media_mm = model.get("max_media_mm", model["max_cross_mm"] + 5.0)
    compat_catalog = {
        sku: meta for sku, meta in SKU_CATALOG.items()
        if meta["cross_mm"] <= max_media_mm
    }
    result = {
        "connected": True,
        "pid": pid,
        "serial": kv.get("SERIAL", ""),
        "model": model["name"],
        "max_head_dots": model["max_head_dots"],
        "max_cross_mm": model["max_cross_mm"],
        "max_media_mm": max_media_mm,
        "catalog": compat_catalog,
    }
    if "STATUS_HEX" in kv:
        result["status"] = decode_status_hex(kv["STATUS_HEX"])
    if "VERSION_HEX" in kv:
        result["version"] = decode_version_hex(kv["VERSION_HEX"])
    return result


def load_saved_labels():
    with SAVED_LOCK:
        if not os.path.isfile(SAVED_FILE):
            return []
        try:
            with open(SAVED_FILE, "r", encoding="utf-8") as f:
                data = json.load(f)
            return data if isinstance(data, list) else []
        except Exception:
            return []


def write_saved_labels(items):
    with SAVED_LOCK:
        tmp = SAVED_FILE + ".tmp"
        with open(tmp, "w", encoding="utf-8") as f:
            json.dump(items, f, indent=2, ensure_ascii=False)
        os.replace(tmp, SAVED_FILE)


class LabelStudioHandler(http.server.BaseHTTPRequestHandler):
    def log_message(self, format, *args):
        sys.stderr.write(f"[dymo-studio] {self.address_string()} - {format % args}\n")

    def send_json(self, code, payload):
        body = json.dumps(payload).encode("utf-8")
        self.send_response(code)
        self.send_header("Content-Type", "application/json; charset=utf-8")
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self):
        parsed = urlparse(self.path)
        if parsed.path in ("/", "/index.html"):
            try:
                with open(INDEX_HTML, "rb") as f:
                    body = f.read()
                self.send_response(200)
                self.send_header("Content-Type", "text/html; charset=utf-8")
                self.send_header("Content-Length", str(len(body)))
                self.send_header("Cache-Control", "no-store")
                self.end_headers()
                self.wfile.write(body)
            except FileNotFoundError:
                self.send_json(404, {"error": "index.html not found"})
        elif parsed.path.startswith("/fonts/"):
            rel = os.path.basename(parsed.path[len("/fonts/"):])
            fpath = os.path.join(FONTS_DIR, rel)
            if not rel or not os.path.isfile(fpath):
                self.send_json(404, {"error": "Font not found"})
                return
            ctype = "text/css; charset=utf-8" if rel.endswith(".css") else (
                "font/woff2" if rel.endswith(".woff2") else "font/ttf"
            )
            with open(fpath, "rb") as f:
                body = f.read()
            self.send_response(200)
            self.send_header("Content-Type", ctype)
            self.send_header("Content-Length", str(len(body)))
            self.send_header("Cache-Control", "public, max-age=86400")
            self.end_headers()
            self.wfile.write(body)
        elif parsed.path == "/icons/icons.json":
            fpath = os.path.join(ICONS_DIR, "icons.json")
            if not os.path.isfile(fpath):
                self.send_json(200, {})
                return
            with open(fpath, "rb") as f:
                body = f.read()
            self.send_response(200)
            self.send_header("Content-Type", "application/json; charset=utf-8")
            self.send_header("Content-Length", str(len(body)))
            self.send_header("Cache-Control", "public, max-age=86400")
            self.end_headers()
            self.wfile.write(body)
        elif parsed.path == "/api/saved":
            items = load_saved_labels()
            items.sort(key=lambda x: x.get("updated_at", 0), reverse=True)
            self.send_json(200, {"items": items})
        elif parsed.path == "/api/status":
            self.send_json(200, get_printer_status())
        else:
            self.send_json(404, {"error": "Not found"})

    def do_POST(self):
        parsed = urlparse(self.path)
        length = int(self.headers.get("Content-Length", "0"))
        raw_body = self.rfile.read(length) if length > 0 else b"{}"
        try:
            data = json.loads(raw_body.decode("utf-8")) if raw_body else {}
        except Exception as e:
            self.send_json(400, {"error": f"Invalid JSON: {e}"})
            return

        if parsed.path == "/api/print":
            try:
                width_lines = int(data["width_lines"])
                height_dots = int(data["height_dots"])
                copies = int(data.get("copies", 1))
                density = int(data.get("density", 100))
                mode = str(data.get("mode", "graphics"))
                if mode not in ("text", "graphics"):
                    mode = "graphics"
                raster = base64.b64decode(data["raster_b64"])
            except Exception as e:
                self.send_json(400, {"error": f"Bad print payload: {e}"})
                return

            bpl = (height_dots + 7) // 8
            expected = width_lines * bpl
            if len(raster) != expected:
                self.send_json(400, {"error": f"Raster size mismatch: got {len(raster)}, expected {expected}"})
                return

            rc, stdout, stderr = run_usb(
                ["print", str(width_lines), str(height_dots), str(copies), str(density), mode],
                stdin_bytes=raster,
                timeout=45,
            )
            if rc != 0:
                self.send_json(500, {"ok": False, "error": stderr.strip() or stdout.strip() or f"Exit {rc}"})
                return

            # Refresh status after print so UI gets updated remaining label count
            status = get_printer_status()
            self.send_json(200, {"ok": True, "copies": copies, "printer": status})

        elif parsed.path == "/api/feed":
            rc, stdout, stderr = run_usb(["feed"])
            if rc != 0:
                self.send_json(500, {"ok": False, "error": stderr.strip() or f"Exit {rc}"})
                return
            self.send_json(200, {"ok": True, "printer": get_printer_status()})

        elif parsed.path == "/api/saved":
            name = str(data.get("name", "")).strip()
            state = data.get("state")
            tab = str(data.get("tab", "grid"))
            summary = str(data.get("summary", ""))
            if not name or not isinstance(state, dict):
                self.send_json(400, {"ok": False, "error": "Name and state required"})
                return
            items = load_saved_labels()
            now = int(time.time())
            existing = next((x for x in items if x.get("name", "").lower() == name.lower()), None)
            if existing:
                existing["name"] = name
                existing["tab"] = tab
                existing["summary"] = summary
                existing["state"] = state
                existing["updated_at"] = now
                saved_entry = existing
            else:
                saved_entry = {
                    "id": uuid.uuid4().hex[:10],
                    "name": name,
                    "tab": tab,
                    "summary": summary,
                    "state": state,
                    "updated_at": now,
                }
                items.append(saved_entry)
            write_saved_labels(items)
            items.sort(key=lambda x: x.get("updated_at", 0), reverse=True)
            self.send_json(200, {"ok": True, "entry": saved_entry, "items": items})

        elif parsed.path == "/api/saved/rename":
            target_id = str(data.get("id", "")).strip()
            new_name = str(data.get("name", "")).strip()
            if not target_id or not new_name:
                self.send_json(400, {"ok": False, "error": "ID and new name required"})
                return
            items = load_saved_labels()
            target = next((x for x in items if x.get("id") == target_id), None)
            if not target:
                self.send_json(404, {"ok": False, "error": "Saved label not found"})
                return
            conflict = next(
                (x for x in items if x.get("id") != target_id and x.get("name", "").lower() == new_name.lower()),
                None,
            )
            if conflict:
                self.send_json(409, {"ok": False, "error": f'A saved label named "{new_name}" already exists'})
                return
            target["name"] = new_name
            target["updated_at"] = int(time.time())
            write_saved_labels(items)
            items.sort(key=lambda x: x.get("updated_at", 0), reverse=True)
            self.send_json(200, {"ok": True, "entry": target, "items": items})

        elif parsed.path == "/api/saved/delete":
            target_id = str(data.get("id", "")).strip()
            items = load_saved_labels()
            new_items = [x for x in items if x.get("id") != target_id]
            write_saved_labels(new_items)
            new_items.sort(key=lambda x: x.get("updated_at", 0), reverse=True)
            self.send_json(200, {"ok": True, "items": new_items})

        elif parsed.path == "/api/recover":
            hard = bool(data.get("hard", False))
            args = ["recover", "--hard"] if hard else ["recover"]
            rc, stdout, stderr = run_usb(args)
            if rc != 0:
                self.send_json(500, {"ok": False, "error": stderr.strip() or f"Exit {rc}"})
                return
            self.send_json(200, {"ok": True, "printer": get_printer_status()})

        else:
            self.send_json(404, {"error": "Not found"})


class ReusableTCPServer(socketserver.ThreadingMixIn, socketserver.TCPServer):
    allow_reuse_address = True
    daemon_threads = True


def main():
    if len(sys.argv) > 1 and sys.argv[1] == "status":
        print(json.dumps(get_printer_status(), indent=2))
        return

    port = int(os.environ.get("DYMO_PORT", "8750"))
    host = "127.0.0.1"
    with ReusableTCPServer((host, port), LabelStudioHandler) as httpd:
        print(f"DYMO Label Studio running at http://{host}:{port}", flush=True)
        try:
            httpd.serve_forever()
        except KeyboardInterrupt:
            print("\nShutting down.", flush=True)


if __name__ == "__main__":
    main()
