# LayerForge - banner audio generator
# Copyright (c) 2024 MikePinku - MIT License
#
# Synthesizes meta/audio.wav: the ~2.9 second jingle Home Menu plays when the
# cursor lands on the app banner. Chiptune-flavoured synth in A minor
# (Am - F - C - G), square-wave arp + triangle bass + noise ticks, stereo
# with a 12 ms Haas delay on the arp for width.
#
# Usage:  python tools/gen_audio.py     (run from the repository root)

import math
import struct
import wave

RATE = 44100
# Home Menu hard limit: banner audio (BCWAV) must be 3 seconds or less, or
# the banner fails to load (and can outright crash Home Menu with a prefetch
# abort). 16 eighths at 0.16 s (187 BPM) + tail stays safely under that.
EIGHTH = 0.16

A4, C5, E5, A5 = 440.00, 523.25, 659.26, 880.00
F5, G4, G5 = 698.46, 392.00, 783.99
B4, D5 = 493.88, 587.33
A2, F2, C3, G2, E2 = 110.00, 87.31, 130.81, 97.999, 82.41

# 16 eighth notes: Am | F | C | G
ARP = [A4, C5, E5, A5,
       A4, C5, F5, A5,
       G4, C5, E5, G5,
       G4, B4, D5, G5]
BASS = [A2, F2, C3, G2]  # one per quarter (2 eighths)

total = EIGHTH * len(ARP) + 0.28  # + tail for the last note release
n_total = int(total * RATE)
L = [0.0] * n_total
R = [0.0] * n_total

def add(buf, start, samples):
    i0 = int(start * RATE)
    for i, v in enumerate(samples):
        j = i0 + i
        if 0 <= j < n_total:
            buf[j] += v

def env(i, n, a=0.004, rel=0.05):
    # simple percussive envelope: fast attack, exponential decay, click-free tail
    t = i / RATE
    if t < a:
        return t / a
    if i > n - int(rel * RATE):
        return max(0.0, (n - i) / (rel * RATE))
    return math.exp(-3.5 * t)

def square(freq, dur, duty=0.25, gain=1.0):
    n = int(dur * RATE)
    return [gain * env(i, n) * (1.0 if (i * freq / RATE) % 1.0 < duty else -1.0)
            for i in range(n)]

def tri(freq, dur, gain=1.0):
    n = int(dur * RATE)
    out = []
    for i in range(n):
        ph = (i * freq / RATE) % 1.0
        v = 4.0 * ph - 1.0 if ph < 0.5 else 3.0 - 4.0 * ph
        out.append(gain * env(i, n) * v)
    return out

def noise_tick(dur=0.03, gain=0.25):
    n = int(dur * RATE)
    seed = 12345
    out = []
    for i in range(n):
        seed = (seed * 1103515245 + 12345) & 0x7FFFFFFF
        out.append(gain * env(i, n, a=0.001, rel=0.02) * (seed / 0x3FFFFFFF - 1.0))
    return out

# ---- arpeggio (square + detuned triangle, right channel delayed 12 ms) ----
for k, f in enumerate(ARP):
    t0 = k * EIGHTH
    dur = EIGHTH * 0.95
    s = square(f, dur, gain=0.30)
    s2 = tri(f * 1.004, dur, gain=0.10)
    voice = [a + b for a, b in zip(s, s2)]
    add(L, t0, voice)
    add(R, t0 + 0.012, voice)  # Haas widening

# ---- bass (triangle + sine sub, centred) ----
for k, f in enumerate(BASS):
    t0 = k * EIGHTH * 2
    b = tri(f, EIGHTH * 1.9, gain=0.34)
    sub = [0.5 * env(i, len(b)) * math.sin(2 * math.pi * (f / 2) * i / RATE)
           for i in range(len(b))]
    mix = [x + y for x, y in zip(b, sub)]
    add(L, t0, mix)
    add(R, t0, mix)

# ---- noise ticks on every eighth (drive) ----
for k in range(len(ARP)):
    t = noise_tick()
    add(L, k * EIGHTH, t)
    add(R, k * EIGHTH, t)

# ---- final hit: sustained A minor + sparkle on A6 ----
t_end = len(ARP) * EIGHTH
for f in (A4, C5, E5):
    chord = tri(f, 0.45, gain=0.22)
    add(L, t_end, chord)
    add(R, t_end, chord)
spark = square(A5 * 2, 0.18, duty=0.5, gain=0.12)
add(L, t_end + 0.06, spark)
add(R, t_end + 0.06, spark)

# ---- normalize to -1.5 dBFS, then edge fades ----
peak = max(max(map(abs, L)), max(map(abs, R)))
g = (0.84 / peak) if peak > 0 else 1.0
fade_in, fade_out = int(0.01 * RATE), int(0.08 * RATE)
frames = []
for i in range(n_total):
    g2 = g
    if i < fade_in:
        g2 *= i / fade_in
    if i >= n_total - fade_out:
        g2 *= (n_total - i) / fade_out
    frames.append((int(max(-1, min(1, L[i] * g2)) * 32767),
                   int(max(-1, min(1, R[i] * g2)) * 32767)))

pcm = b"".join(struct.pack("<hh", l, r) for l, r in frames)
with wave.open("meta/audio.wav", "wb") as w:
    w.setnchannels(2)
    w.setsampwidth(2)
    w.setframerate(RATE)
    w.writeframes(pcm)
print(f"meta/audio.wav written: {len(pcm)} bytes, {n_total / RATE:.2f} s, peak {20 * math.log10(peak * g):.1f} dBFS")
