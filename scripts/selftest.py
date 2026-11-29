#!/usr/bin/env python3
"""Drives the helper over stdin/stdout with synthetic swipes. Usage: selftest.py HELPER"""
import math, random, subprocess, sys, time

ROWS = ['qwertyuiop', 'asdfghjkl', 'zxcvbnm']
OFFSETS = [0.0, 0.25, 0.75]  # Gboard tablet stagger, in key widths
keys = {}
for r, (row, off) in enumerate(zip(ROWS, OFFSETS)):
    for i, c in enumerate(row):
        keys[c] = ((off + i + 0.5) / 10.0, (r + 0.5) / 3.0)
rng = random.Random(2)

def swipe(word, noise=0.01):
    pts = [keys[c] for c in word]
    pts = [p for i, p in enumerate(pts) if i == 0 or p != pts[i - 1]]
    tg = [(x + rng.gauss(0, noise * 2), y + rng.gauss(0, noise * 4)) for x, y in pts]
    out, t = [], 0.0
    for (x0, y0), (x1, y1) in zip(tg, tg[1:]):
        n = max(4, int(math.hypot(x1 - x0, y1 - y0) / 0.012))
        for i in range(n):
            s = 0.5 - 0.5 * math.cos(math.pi * i / n)
            out.append((x0 + (x1 - x0) * s, y0 + (y1 - y0) * s, t)); t += 16
    out.append((*tg[-1], t))
    return ' '.join(f'{x:.4f},{y:.4f},{t:.0f}' for x, y, t in out)

t0 = time.perf_counter()
p = subprocess.Popen([sys.argv[1]], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True, bufsize=1)
def ask(line):
    p.stdin.write(line + '\n'); p.stdin.flush(); return p.stdout.readline().rstrip('\n')
print('start:', p.stdout.readline().strip(), f'({(time.perf_counter() - t0) * 1000:.0f} ms)')
print('layout:', ask('LAYOUT\t' + '\t'.join(f'{c} {x:.4f} {y:.4f}' for c, (x, y) in keys.items())))
print('bad layout:', ask('LAYOUT\ta 0.1 0.1\ta 0.2 0.2'))
print('bad points:', ask('SWIPE\t\tnonsense'))
words = 'hello keyboard gnome swipe typing extension tablet quick brown jumps computer thanks working linux great'.split()
ok = 0
for w in words:
    t = time.perf_counter(); r = ask(f'SWIPE\t\t{swipe(w)}'); ms = (time.perf_counter() - t) * 1000
    got = r.split('\t')[1:]; ok += bool(got) and got[0] == w
    print(f'  {w:10s} {" ".join(got):55s} {ms:5.1f} ms')
print(f'top-1: {ok}/{len(words)}')
print('context "i said" hello:', ask(f'SWIPE\ti said\t{swipe("hello")}'))
print('rank teh:', ask('RANK\tteh\tthe\tth\teh\tteth\ttech'))
print('rank dont:', ask('RANK\tdont\tfont\tdint\tdon\tdot'))
print('rank jump:', ask('RANK\tjump'))
print(ask('PING')); ask('QUIT'); print('exit', p.wait(5))
