# SPDX-License-Identifier: MIT
# ImSDR - copyright (c) 2026 Lukas Hosek
"""The frames of the recorded pass: pass.py <imsdr_dsp_tool> <recording> <output>, or of two outputs what differs:
pass.py --compare <before> <after>. Takes one to two minutes, with four pieces side by side."""
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

import numpy as np

RATE = 6_000_000
FRAME = np.dtype([("seconds", "<f8"), ("is_good", "<i4"), ("lost", "<i4"), ("pattern", "<i4"), ("corrected", "<i4", 4),
	("wrong_bits", "<i4"), ("received_bits", "<i4"), ("bytes", "u1", 1024)])
PIECES, OVERLAP = 32, RATE // 3


def decode(tool, recording, output):
	size = Path(recording).stat().st_size // 2

	def run(number):
		first = max(0, size * number // PIECES - OVERLAP)
		end = min(size, size * (number + 1) // PIECES + OVERLAP)
		result = subprocess.run([tool, "decode_metop_ahrpt", f"rate={RATE}", "offset=0", f"file={recording}",
			f"first={first}", f"count={end - first}"], capture_output=True, check=True, stdin=subprocess.DEVNULL)
		frames = np.frombuffer(result.stdout, FRAME)
		good = frames[frames["is_good"] == 1]
		return [(at + first / RATE, bytes(data)) for at, data in zip(good["seconds"], good["bytes"])]
	found = {}
	with ThreadPoolExecutor(4) as executor:
		for piece in executor.map(run, range(PIECES)):
			for seconds, data in piece:
				found.setdefault(data, seconds)
	np.savez(output, data=np.frombuffer(b"".join(found), "u1").reshape(-1, 1024), seconds=np.array(list(found.values())))
	print(len(found), "frames")


def compare(before, after):
	sets = []
	for path in before, after:
		file = np.load(path)
		sets.append(dict(zip(map(bytes, file["data"]), file["seconds"])))
	a, b = sets
	gone, new = [a[key] for key in a.keys() - b.keys()], [b[key] for key in b.keys() - a.keys()]
	print(f"{len(a)} -> {len(b)} frames, {len(gone)} only before, {len(new)} only after")
	for name, seconds in ("only before", gone), ("only after", new):
		inside = [s for s in seconds if 32 < s < 800]
		print(f"  {name}: {len(inside)} of them between 32 and 800 s")
	satellites = {(data[4] & 0x3F) << 2 | data[5] >> 6 for data in b}
	print("  spacecraft", satellites, "" if satellites == {13} else "WRONG FRAMES")


if sys.argv[1] == "--compare":
	compare(*sys.argv[2:4])
else:
	decode(*sys.argv[1:4])
