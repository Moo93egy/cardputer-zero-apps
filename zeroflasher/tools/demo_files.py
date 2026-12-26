#!/usr/bin/env python3
"""Makes demo firmware (not runnable, but well-formed) for the screenshots and the VM test.
Usage: demo_files.py <folder>"""
import hashlib, os, random, struct, sys

def image(chip, payload):
    head = struct.pack("<BBBBI", 0xE9, 1, 2, 0x3F, 0x403C9000) + struct.pack("<BBBBHBHH4xB", 0xEE, 0, 0, 0, chip, 0, 0, 99, 1)
    body = struct.pack("<II", 0x3C000020, len(payload)) + payload
    checksum = 0xEF
    for b in payload:
        checksum ^= b
    data = head + body
    data += bytes(15 - len(data) % 16) + bytes([checksum])
    return data + hashlib.sha256(data).digest()

def program(chip, name, version, size, seed):
    text = lambda s, n: s.encode().ljust(n, b"\0")
    desc = struct.pack("<II8x", 0xABCD5432, 0) + text(version, 32) + text(name, 32) + text("09:41:00", 16) + text("Dec 20 2026", 16) + text("v5.5.1", 32)
    desc = desc.ljust(256, b"\0")
    r = random.Random(seed)
    words = [r.randbytes(16) for _ in range(2000)]
    return image(chip, desc + b"".join(r.choice(words) for _ in range(size // 16)))

def table(rows):
    out = b""
    for kind, sub, at, size, label in rows:
        out += struct.pack("<HBBII16sI", 0x50AA, kind, sub, at, size, label.encode(), 0)
    out += b"\xEB\xEB" + b"\xFF" * 14 + hashlib.md5(out).digest()
    return out.ljust(0xC00, b"\xFF")

out = sys.argv[1]
def save(name, data):
    path = os.path.join(out, name)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as f:
        f.write(data)

S3 = 9
rows = [(1, 2, 0x9000, 0x5000, "nvs"), (1, 0, 0xE000, 0x2000, "otadata"), (0, 0x10, 0x10000, 0x140000, "app0"),
        (0, 0x11, 0x150000, 0x140000, "app1"), (1, 0x82, 0x290000, 0x160000, "spiffs"), (1, 3, 0x3F0000, 0x10000, "coredump")]
boot = image(S3, random.Random(1).randbytes(18000))
app = program(S3, "weather-station", "1.4.0", 640 * 1024, 2)
save("weather-station/bootloader.bin", boot)
save("weather-station/partitions.bin", table(rows))
save("weather-station/boot_app0.bin", (struct.pack("<I", 1) + b"\xFF" * 24 + struct.pack("<I", 0x4743989A)).ljust(0x2000, b"\xFF"))
save("weather-station/firmware.bin", app)
save("blinky-esp32c3.bin", program(5, "blinky", "0.2", 180 * 1024, 3))
whole = bytearray(b"\xFF" * 0x10000)
whole[0:len(boot)] = boot
t = table(rows)
whole[0x8000:0x8000 + len(t)] = t
save("lamp-full-image.bin", bytes(whole) + program(S3, "desk-lamp", "2.1", 420 * 1024, 4))
