# SPDX-License-Identifier: MIT
# ImSDR - copyright (c) 2026 Lukas Hosek
"""Compares the frames that two builds got from the same signals: compare.py <before> <after>, of `frames`."""
import math
import sys


def read(path):
	lines = {}
	for line in open(path):
		case, seed, sent, wrong, all_, *good = line.split()
		lines[case, int(seed)] = int(sent), int(wrong), all_, set(good)
	return lines


before, after = read(sys.argv[1]), read(sys.argv[2])
assert before.keys() == after.keys()
print(f"{'':22}{'sent':>7}{'before':>8}{'after':>8}{'only before':>13}{'only after':>12}{'sigma':>7}{'wrong':>7}  identical")
fine = True
for case in dict.fromkeys(case for case, _ in before):
	pairs = [(before[key], after[key]) for key in before if key[0] == case]
	gone = sum(len(a[3] - b[3]) for a, b in pairs)
	new = sum(len(b[3] - a[3]) for a, b in pairs)
	wrong = sum(b[1] for _, b in pairs)
	sigma = (new - gone) / math.sqrt(new + gone) if new + gone else 0
	fine = fine and wrong == 0 and sigma > -2.5
	print(f"{case:22}{sum(a[0] for a, _ in pairs):7}{sum(len(a[3]) for a, _ in pairs):8}"
		f"{sum(len(b[3]) for _, b in pairs):8}{gone:13}{new:12}{sigma:7.1f}{wrong:7}  "
		f"{sum(a[2] == b[2] for a, b in pairs)}/{len(pairs)}")
print("fine" if fine else "NOT FINE")
sys.exit(not fine)
