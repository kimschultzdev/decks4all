#!/usr/bin/env python3
# decks4all -- Copyright (C) 2026 Kim Schultz (@kimschultz.jpg, kimschultz.com.br)
# SPDX-License-Identifier: GPL-3.0-or-later -- see LICENSE
"""Makes assets/impulses/Large Church.wav, an impulse for RESPONSE. Everything in
it is calculated: noise that dies away sooner the higher it is, and the first
echoes of an imagined nave. No recording is used. Needs numpy.

    python3 tools/make_church.py "assets/impulses/Large Church.wav"
"""
import itertools, sys, wave
import numpy as np

RATE, SECS, SEED = 44100, 4.0, 1883
#         Hz     60 dB down after (s), energy per Hz (dB)
BANDS = [(63,    5.9,  3.0), (125,   5.9,  2.5), (250,  5.8,   2.0), (500,   5.6,   1.5), (1000, 5.2, 0.0),
         (2000,  4.1, -4.0), (4000,  2.8, -11.0), (8000, 1.9, -21.5), (16000, 1.4, -33.0)]
ROOM, SOURCE = (21.0, 52.0, 17.0), (9.3, 8.0, 2.1)          # m: width, length, height
EARS = ((11.2, 31.0, 1.8), (13.0, 31.0, 1.8))
KEPT, ECHOES = 0.8, 0.03                                    # per wall; energy of the echoes in all

n = int(RATE * SECS)
t = np.arange(n) / RATE
hz = np.fft.rfftfreq(2 * n, 1 / RATE)
rng = np.random.default_rng(SEED)
octave = np.log2(np.maximum(hz, 20) / 63)

def tail():
    """one ear: each octave of the noise with its own decay, cross-faded into the next"""
    noise, out = np.fft.rfft(rng.standard_normal(2 * n)), np.zeros(n)
    for k, (_, t60, db) in enumerate(BANDS):
        x = np.clip(octave - k, -1, 1)
        if k == 0: x = np.maximum(x, 0)                     # the ends reach on
        if k == len(BANDS) - 1: x = np.minimum(x, 0)
        g = np.cos(np.pi / 2 * x)
        shape = 10 ** (-3 * t / t60)
        shape /= np.sqrt((shape ** 2).sum())
        out += np.fft.irfft(noise * g, 2 * n)[:n] * shape * 10 ** (db / 20)
    return out * (1 - np.exp(-t / 0.09))                    # a large room fills slowly

def echoes(ear):
    """the walls as mirrors: every way with up to three reflections"""
    out, first = np.zeros(n), np.linalg.norm(np.subtract(SOURCE, ear))
    for i in itertools.product(range(-3, 4), repeat=3):
        hits = sum(map(abs, i))
        if not 1 <= hits <= 3: continue
        image = [k * L + (s if k % 2 == 0 else L - s) for k, L, s in zip(i, ROOM, SOURCE)]
        d = np.linalg.norm(np.subtract(image, ear))
        at, width = (d - first) / 343 * RATE, 6 * hits      # rough walls smear it
        a = np.arange(max(0, int(at) - 4 * width), min(n, int(at) + 4 * width))
        pulse = np.exp(-.5 * ((a - at) / width) ** 2) * rng.choice((-1, 1), len(a))
        out[a] += pulse * KEPT ** hits * first / d / np.sqrt(width)
    soft = 1 / np.sqrt(1 + (hz / 3000) ** 2)                # air and stone take the highs
    return np.fft.irfft(np.fft.rfft(out, 2 * n) * soft, 2 * n)[:n]

late = np.stack([tail(), tail()], 1)
early = np.stack([echoes(e) for e in EARS], 1)
x = late + early * np.sqrt(ECHOES * (late ** 2).sum() / (early ** 2).sum())
end = RATE // 2
x[-end:] *= (.5 + .5 * np.cos(np.pi * np.arange(end) / end))[:, None]
x *= .9 / abs(x).max()
v = np.round(x * 8388607).astype('<i4').reshape(-1, 1).view('u1').reshape(-1, 4)[:, :3]
with wave.open(sys.argv[1], 'wb') as f:
    f.setnchannels(2); f.setsampwidth(3); f.setframerate(RATE); f.writeframes(v.tobytes())
