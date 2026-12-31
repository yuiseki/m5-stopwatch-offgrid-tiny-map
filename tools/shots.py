#!/usr/bin/env python3
"""Takes pictures of the screen over USB, without resetting the board.

  tools/shots.py PORT OUTDIR step [step ...]

A step is a serial command ("center 35.681 139.767", "zoom 14", "pan -20 0", ...), or
  +NAME   wait until every tile is there, then save OUTDIR/NAME.rgb565
  =NAME   save at once
Each picture is 468 x 468, big-endian RGB565, and takes about a second.
"""
import base64, os, re, select, subprocess, sys, time, zlib

port, out, steps = sys.argv[1], sys.argv[2], sys.argv[3:]
os.makedirs(out, exist_ok=True)
subprocess.run(["stty", "-F", port, "0", "raw", "-echo", "-hupcl", "clocal"], check=True)
fd = os.open(port, os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)

def ask(cmd, end, limit):
    while select.select([fd], [], [], 0)[0]: os.read(fd, 65536)
    os.write(fd, cmd.encode() + b"\n")
    b, t = bytearray(), time.time() + limit
    while time.time() < t:
        if select.select([fd], [], [], 0.05)[0]: b += os.read(fd, 65536)
        if re.search(end, b[-300:]): return b        # only the tail: reading must keep up
    sys.exit("no answer to %r: %r" % (cmd, bytes(b[-200:])))

def picture():
    b = ask("shot", rb"ESPREC1_END", 20)
    b = bytes(b[b.index(b"ESPREC1 "):b.index(b"ESPREC1_END")])
    head, body = b.split(b"\n", 1)
    w, h, n = (int(re.search(k + rb"=(\d+)", head)[1]) for k in (b"w", b"h", b"nbytes"))
    try: d = base64.b64decode(b"".join(body.split()))
    except ValueError: return None
    crc = zlib.crc32(b"w=%d|h=%d|fmt=rgb565be|pack=spi_be|nbytes=%d|" % (w, h, n) + d)
    return d if len(d) == n and crc == int(re.search(rb"crc=(\w+)", head)[1], 16) else None

def save(name):
    for _ in range(4):                      # a computer that is busy for a moment loses a few bytes
        d = picture()
        if d: break
        print("damaged, again:", name)
    else: sys.exit("damaged four times: " + name)
    open(os.path.join(out, name + ".rgb565"), "wb").write(d)

for s in steps:
    if s[0] == "+":
        t = time.time() + 20
        while b"waiting 0\n" not in ask("waiting", rb"ok waiting \d+\n", 3):
            if time.time() > t: sys.exit("tiles are still missing: " + s)
            time.sleep(0.05)
    if s[0] in "+=": save(s[1:])
    else: ask(s, rb"(ok|err) .*\n", 3)
