#!/usr/bin/env python3
"""Emit the Q16, 8-phase, 12-tap Lanczos interpolation ROM."""
import math
import sys


def sinc(x):
    return 1.0 if x == 0 else math.sin(math.pi*x)/(math.pi*x)


with open(sys.argv[1], 'w', encoding='ascii') as output:
    for phase in range(8):
        offsets = [tap-5+phase/8 for tap in range(12)]
        weights = [sinc(dx)*sinc(dx/6) if abs(dx) < 6 else 0 for dx in offsets]
        coeff = [round(h*65536/sum(weights)) for h in weights]
        coeff[5] += 65536-sum(coeff)
        word = sum((c & 0x3ffff) << (18*k) for k, c in enumerate(coeff))
        print(f'{word:054x}', file=output)
