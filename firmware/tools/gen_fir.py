#!/usr/bin/env python3
"""Makes src/fir_table.h: the 64 kHz low-pass used to go between 64 kHz and 16 kHz audio."""
import numpy as np

FS, TAPS = 64000, 64
CUT = 7600.0
n = np.arange(TAPS) - (TAPS - 1) / 2
h = 2 * CUT / FS * np.sinc(2 * CUT / FS * n) * np.kaiser(TAPS, 5.0)
# Each of the four interpolation phases gets the same gain, so a constant input stays constant.
for p in range(4):
    h[p::4] /= h[p::4].sum() * 4
q = np.round(h * 4 * 32768).astype(int)      # stored with a gain of 4 for interpolation
for p in range(4):
    q[p::4][np.argmax(np.abs(q[p::4]))] += 32768 - q[p::4].sum()
print("/* Made by tools/gen_fir.py. Low-pass at 64 kHz, gain 4 (Q15 per phase). */")
print("static const int16_t fir_table[64] = {")
for i in range(0, TAPS, 8):
    print("    " + " ".join(f"{v}," for v in q[i:i + 8]))
print("};")
H = np.abs(np.fft.rfft(q / 4 / 32768, 4096))
f = np.fft.rfftfreq(4096, 1 / FS)
import sys
for x in (300, 3400, 5000, 6000, 7000, 8000, 9000, 10000, 12000):
    print(f"{x} Hz: {20*np.log10(H[np.argmin(abs(f-x))]):.1f} dB", file=sys.stderr)
