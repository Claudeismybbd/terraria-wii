"""Pack Terraria's sound effects (Content/Sounds/*.xnb, XNA SoundEffect = PCM WAV data) into
sounds.pak for the Wii: mono, 32 kHz, signed 16-bit big-endian, each 32-byte aligned (ASND plays them).

Format (big-endian): "TVSF" u32 count, count x { u32 rate, u32 samples, u32 offset }, data.
Entry i is SFX_NAMES[i]; a missing file gets samples = 0. The C side (sound.c) has the same list.
Usage: python3 -I make_sfx.py <Sounds dir> <out.pak>
"""
import os
import struct
import sys
from math import gcd

import numpy as np

SFX_NAMES = (["Dig_0", "Dig_1", "Dig_2", "Player_Hit_0", "Player_Hit_1", "Player_Hit_2"]
             + [f"Item_{i}" for i in range(1, 22)]
             + [f"NPC_Hit_{i}" for i in range(1, 4)] + [f"NPC_Killed_{i}" for i in range(1, 6)]
             + ["Player_Killed", "Grass", "Grab", "Door_Opened", "Door_Closed", "Menu_Open", "Menu_Close",
                "Menu_Tick", "Shatter", "Zombie_0", "Zombie_1", "Zombie_2", "Roar_0", "Roar_1",
                "Double_Jump", "Run", "Coins", "Splash_0", "Splash_1", "Female_Hit_0", "Female_Hit_1",
                "Female_Hit_2", "Tink_0", "Tink_1", "Tink_2", "Unlock", "Drown", "Chat", "MaxMana"])


OUT_RATE = 32000


def resample(x, up, down):
    """Change the rate by up/down through a low-pass filter (the same as scipy's resample_poly)."""
    m = max(up, down)
    half = 10 * m
    k = np.arange(-half, half + 1)
    h = np.sinc(k / m) * np.kaiser(2 * half + 1, 5.0)
    h *= up / h.sum()
    n = -(-len(x) * up // down)
    t = np.arange(n) * down                           # each output sample's place on the fine grid
    first = -((half - t) // up)                       # the first input sample the filter reaches
    out = np.zeros(n)
    for j in range(2 * half // up + 1):
        i = first + j
        d = t - i * up + half
        ok = (i >= 0) & (i < len(x)) & (d >= 0) & (d <= 2 * half)
        out[ok] += x[i[ok]] * h[d[ok]]
    return out


def read_xnb(path):
    d = open(path, "rb").read()
    j = d.find(b"Reader\x00")
    i = d.find(b"\x12\x00\x00\x00", j)
    tag, ch, rate, avg, ba, bits = struct.unpack("<HHIIHH", d[i + 4:i + 20])
    assert tag == 1 and bits == 16, path
    n = struct.unpack("<I", d[i + 22:i + 26])[0]
    a = np.frombuffer(d[i + 26:i + 26 + n], dtype="<i2").astype(np.int32)
    if ch == 2:
        a = (a[0::2] + a[1::2]) // 2
    if rate > OUT_RATE:                      # smaller for the Wii's memory (filtered resampling)
        g = gcd(OUT_RATE, rate)
        a = resample(a.astype(np.float64), OUT_RATE // g, rate // g).round().astype(np.int32)
        rate = OUT_RATE
    return rate, np.clip(a, -32768, 32767).astype(">i2").tobytes()


src, out = sys.argv[1], sys.argv[2]
head = bytearray(b"TVSF" + struct.pack(">I", len(SFX_NAMES)))
data_start = (8 + 12 * len(SFX_NAMES) + 31) & ~31
blob = bytearray()
missing = []
for name in SFX_NAMES:
    p = os.path.join(src, name + ".xnb")
    if not os.path.exists(p) or os.path.getsize(p) == 0:
        head += struct.pack(">III", 0, 0, 0)
        missing.append(name)
        continue
    rate, pcm = read_xnb(p)
    head += struct.pack(">III", rate, len(pcm) // 2, data_start + len(blob))
    blob += pcm + b"\0" * ((-len(pcm)) % 32)
head += b"\0" * (data_start - len(head))
open(out, "wb").write(head + blob)
print(f"{len(SFX_NAMES)} sounds, {len(head) + len(blob)} bytes, missing: {missing}")
