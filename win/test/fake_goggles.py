#!/usr/bin/env python3
"""Plays a numbered H.264 clip to the app as if it were the goggles, and measures the delay to /video.

  1. python fake_goggles.py clip.h264 --seconds 20 [--port 9003] [--url http://127.0.0.1:8080/video]
  2. start the app with:  --goggles 127.0.0.1:9003

Delay = last packet of a frame sent -> that frame readable at /video. It leaves out the camera, radio, goggles
and viewer. "whole image" is for viewers that use Content-Length, "next boundary" for those that wait for the
separator that ends an image."""
import argparse, io, re, socket, statistics, struct, threading, time, urllib.parse
from PIL import Image

ap = argparse.ArgumentParser()
ap.add_argument('clip'); ap.add_argument('--port', type=int, default=9003)
ap.add_argument('--url', default='http://127.0.0.1:8080/video'); ap.add_argument('--seconds', type=float, default=20)
ap.add_argument('--fps', type=float, default=30); ap.add_argument('--save', help='write one received image here')
ap.add_argument('--log', help='write "frame,milliseconds since 1970" for each frame sent, to compare with a browser')
ap.add_argument('--no-viewer', action='store_true'); ap.add_argument('--wait', type=float, default=20)
a = ap.parse_args()
now = time.perf_counter
AUD = b'\0\0\0\1\x09'
data = open(a.clip, 'rb').read()
pos = [m.start() for m in re.finditer(re.escape(AUD), data)]
assert len(pos) > 10, 'the clip needs access unit delimiters'
# each burst ends with the next frame's delimiter, so the decoder can finish the frame at once
end = [p + 6 for p in pos[1:]] + [len(data)]
start = [0] + end[:-1]
frames = [data[s:e] for s, e in zip(start, end)]
sent, clock, stop = {}, [], threading.Event()


def packet(kind, session, seq, body):
    n = 0x14 + len(body)
    h = bytearray(0x14)
    struct.pack_into('<HHH', h, 0, n | 0x8000, session, seq)
    h[6] = kind
    for b in h[:7]: h[7] ^= b
    return bytes(h) + body


def goggles():
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.bind(('127.0.0.1', a.port)); s.setblocking(False)
    try: s.ioctl(0x9800000C, False)      # ignore "port unreachable" when the app closes
    except (OSError, ValueError, AttributeError): pass
    app = session = None; seq = 0xff98; i = 0; due = now()
    while not stop.is_set():
        try:
            while True:
                d, who = s.recvfrom(4096)
                if len(d) == 48 and d[6] == 0:
                    ses = struct.unpack_from('<H', d, 2)[0]
                    if ses != session:
                        app, session, i, seq, due = who, ses, 0, 0xff98, now() + .1
                    s.sendto(packet(0, session, 0, b''), who)
        except BlockingIOError: pass
        except ConnectionResetError: pass
        t = now()
        if app is None or t < due - .002: time.sleep(.001); continue
        while now() < due: pass
        f = frames[i % len(frames)]
        for k in range(0, len(f), 1400):
            s.sendto(packet(2, session, seq, f[k:k + 1400]), app); seq = (seq + 8) & 0xffff
        sent.setdefault(i % len(frames), []).append(now()); clock.append((i % len(frames), time.time() * 1e3))
        i += 1; due += 1 / a.fps


got = []


def viewer():
    u = urllib.parse.urlparse(a.url)
    t0 = now()
    while not stop.is_set():
        try: c = socket.create_connection((u.hostname, u.port), 1); break
        except OSError:
            if now() - t0 > a.wait: print('no server at', a.url); stop.set(); return
            time.sleep(.2)
    c.settimeout(1)
    c.sendall(f'GET {u.path} HTTP/1.1\r\nHost: {u.netloc}\r\n\r\n'.encode())
    buf = bytearray(); pending = None
    def more():
        while not stop.is_set():
            try: d = c.recv(1 << 20)
            except TimeoutError: continue
            if not d: stop.set(); return False
            buf.extend(d); return True
        return False
    while not stop.is_set():
        while (m := re.search(rb'Content-Length: (\d+)\r\n\r\n', bytes(buf[:4000]))) is None:
            if pending and b'--imlink' in buf[:4000]: got.append((*pending, now())); pending = None
            if not more(): return
        if pending: got.append((*pending, now())); pending = None
        n = int(m[1]); e = m.end() + n
        while len(buf) < e:
            if not more(): return
        pending = (bytes(buf[m.end():e]), now()); del buf[:e]


def number(img):
    g = img.convert('L'); k = img.width / 1440
    return sum(1 << b for b in range(12) if g.getpixel((int((100 + b * 110) * k), int(50 * k))) > 128)


ts = [threading.Thread(target=goggles, daemon=True)]
if not a.no_viewer: ts.append(threading.Thread(target=viewer, daemon=True))
for t in ts: t.start()
t0 = now()
while now() - t0 < a.seconds and not stop.is_set(): time.sleep(.1)
stop.set(); time.sleep(.3)
if a.log: open(a.log, 'w').writelines(f'{n},{t:.2f}\n' for n, t in clock)
if a.no_viewer: raise SystemExit
whole, bound, seen, size = [], [], [], []
for j, t1, t2 in got[30:]:                # the first second is start-up
    im = Image.open(io.BytesIO(j)); size.append(len(j)); n = number(im)
    before = [t for t in sent.get(n, []) if t <= t1]
    if not before: continue
    seen.append((t1, n)); whole.append((t1 - before[-1]) * 1e3); bound.append((t2 - before[-1]) * 1e3)
if not whole: raise SystemExit(f'no measurable frames ({len(got)} received)')
q = lambda v, p: sorted(v)[min(len(v) - 1, int(p * len(v)))]
span = seen[-1][0] - seen[0][0]
skipped = sum(((y[1] - x[1]) % len(frames)) - 1 for x, y in zip(seen, seen[1:]) if y[1] != x[1])
print(f'{len(seen)} frames in {span:.1f} s = {(len(seen) - 1) / span:.1f} fps, {skipped} skipped, {im.width}x{im.height}, '
      f'{statistics.mean(size) / 1024:.0f} KB each')
for name, v in (('whole image  ', whole), ('next boundary', bound)):
    print(f'delay, {name}: median {q(v, .5):.1f} ms, 95% {q(v, .95):.1f} ms, max {max(v):.1f} ms')
if a.save: open(a.save, 'wb').write(got[-1][0])
