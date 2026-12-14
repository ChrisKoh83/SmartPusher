#!/usr/bin/env python3
"""MDI-Icon -> SmartPusher-.bin (128x64, 1 Bit, LSB-first) und Upload.

Aufruf:  mdi2bin.py <icon-name> [--size 56] [--thresh 110] [--upload http://192.168.80.176]
Beispiel: mdi2bin.py lightbulb
"""
import os, re, sys, urllib.request, argparse
from PIL import Image, ImageDraw, ImageFont

CACHE = "/tmp/mdi_cache"
TTF_URL = "https://cdn.jsdelivr.net/npm/@mdi/font@latest/fonts/materialdesignicons-webfont.ttf"
CSS_URL = "https://cdn.jsdelivr.net/npm/@mdi/font@latest/css/materialdesignicons.css"

import ssl
SSL_CTX = ssl._create_unverified_context()  # Framework-Python hat keine CA-Bundles; Icons sind oeffentliche Dateien

def ensure_cache():
    os.makedirs(CACHE, exist_ok=True)
    for name, url in (("mdi.ttf", TTF_URL), ("mdi.css", CSS_URL)):
        p = os.path.join(CACHE, name)
        if not os.path.exists(p):
            print("lade", name)
            data = urllib.request.urlopen(url, timeout=60, context=SSL_CTX).read()
            open(p, "wb").write(data)

def codepoint(icon):
    css = open(os.path.join(CACHE, "mdi.css"), encoding="utf-8").read()
    m = re.search(r"\.mdi-%s::before\s*\{\s*content:\s*\"\\([0-9A-Fa-f]+)\"" % re.escape(icon), css)
    if not m:
        raise SystemExit(f"Icon '{icon}' nicht gefunden")
    return chr(int(m.group(1), 16))

def render(icon, size=56, canvas=(128, 64), thresh=110):
    ensure_cache()
    scale = 4
    f = ImageFont.truetype(os.path.join(CACHE, "mdi.ttf"), size * scale)
    img = Image.new("L", (canvas[0] * scale, canvas[1] * scale), 0)
    d = ImageDraw.Draw(img)
    ch = codepoint(icon)
    # Glyph zentriert: Bounding-Box ermitteln
    box = d.textbbox((0, 0), ch, font=f)
    gw, gh = box[2] - box[0], box[3] - box[1]
    x = (img.width - gw) / 2 - box[0]
    y = (img.height - gh) / 2 - box[1]
    d.text((x, y), ch, fill=255, font=f)
    small = img.resize(canvas, Image.LANCZOS)
    bw = small.point(lambda v: 255 if v >= thresh else 0, mode="1")
    return bw

def to_bin(bw):
    w, h = bw.size
    px = bw.load()
    out = bytearray([w, h])
    for yy in range(h):
        for xb in range(w // 8):
            b = 0
            for bit in range(8):
                if px[xb * 8 + bit, yy]:
                    b |= (1 << bit)   # LSB-first, wie renderImageScreen es liest
            out.append(b)
    return bytes(out)

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("icon")
    ap.add_argument("--size", type=int, default=56)
    ap.add_argument("--thresh", type=int, default=110)
    ap.add_argument("--out")
    ap.add_argument("--upload", help="Basis-URL, z. B. http://192.168.80.176")
    ap.add_argument("--show", action="store_true", help="nach dem Upload direkt anzeigen (MQTT)")
    ap.add_argument("--broker", default=os.environ.get("SP_BROKER", "192.168.80.49"))
    ap.add_argument("--mqtt-user", default=os.environ.get("SP_USER", "homeassistant"))
    ap.add_argument("--mqtt-pass", default=os.environ.get("SP_PWD"))
    ap.add_argument("--prefix", default=os.environ.get("SP_PREFIX", "SmartPusher"))
    ap.add_argument("--preview", action="store_true")
    a = ap.parse_args()

    bw = render(a.icon, a.size, thresh=a.thresh)
    if a.preview:
        for yy in range(0, 64, 3):
            print("".join("#" if bw.getpixel((x, yy)) else "." for x in range(0, 128, 2)))
    data = to_bin(bw)
    name = (a.out or f"{a.icon}.bin")
    open("/tmp/" + name, "wb").write(data)
    print(f"{name}: {len(data)} Byte (128x64, 1bpp)")

    if a.upload:
        boundary = "----spboundary"
        body = (f"--{boundary}\r\nContent-Disposition: form-data; name=\"file\"; filename=\"{name}\"\r\n"
                f"Content-Type: application/octet-stream\r\n\r\n").encode() + data + f"\r\n--{boundary}--\r\n".encode()
        req = urllib.request.Request(a.upload.rstrip("/") + "/upload", data=body, method="POST",
                                     headers={"Content-Type": f"multipart/form-data; boundary={boundary}"})
        r = urllib.request.urlopen(req, timeout=30)
        try:
            print("Upload:", r.status, r.read()[:60])
        except Exception:
            print("Upload: gesendet")

    if a.show:
        import paho.mqtt.client as mqtt
        if not a.mqtt_pass:
            raise SystemExit("--show braucht --mqtt-pass oder SP_PWD")
        img_name = name[:-4] if name.endswith(".bin") else name
        c = mqtt.Client(mqtt.CallbackAPIVersion.VERSION2)
        c.username_pw_set(a.mqtt_user, a.mqtt_pass)
        c.connect(a.broker, 1883, 30)
        c.loop_start()
        c.publish(f"{a.prefix}/image", img_name, qos=1).wait_for_publish(5)
        c.loop_stop(); c.disconnect()
        print(f"angezeigt: {a.prefix}/image = {img_name}")

if __name__ == "__main__":
    main()
