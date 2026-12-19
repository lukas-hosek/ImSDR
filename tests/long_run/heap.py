# SPDX-License-Identifier: MIT
# ImSDR - copyright (c) 2026 Lukas Hosek
"""Tells how much of a program's heap is in use, and how much is freed memory that glibc couldn't give back"""
import struct
from pathlib import Path

# Before each piece of memory, glibc notes its size. The lowest bits are flags: this one says that the piece before it
# is in use.
PREVIOUS_IN_USE = 1
FLAGS = 7
HEADER_BYTES = 16
SMALLEST_BYTES = 32
ATTEMPTS = 5


def measure_heap(pid):
	"""MB of the main heap, which is where the main thread's memory is, unless a piece got a mapping of its own.
	None if it can't be read: Linux lets only a parent process do it. The program isn't stopped, so the heap may change
	while it is read; then it is read again."""
	for _ in range(ATTEMPTS):
		heap = _read_heap(pid)
		if heap is None:
			return None
		pieces = _pieces(heap)
		if pieces is not None:
			free = [size for size, is_used in pieces if not is_used]
			return {
				"heap_mb": len(heap) / 2**20,
				"heap_used_mb": sum(size for size, is_used in pieces if is_used) / 2**20,
				"heap_free_mb": sum(free) / 2**20,
				"largest_free_mb": max(free, default=0) / 2**20,
			}
	return None


def _read_heap(pid):
	for line in Path(f"/proc/{pid}/maps").read_text().splitlines():
		if line.endswith("[heap]"):
			start, end = (int(address, 16) for address in line.split()[0].split("-"))
			break
	else:
		return None
	heap = bytearray()
	try:
		with open(f"/proc/{pid}/mem", "rb", buffering=0) as memory:
			memory.seek(start)
			while len(heap) < end - start:
				part = memory.read(end - start - len(heap))
				if not part:
					return None
				heap += part
	except OSError:
		return None
	return heap


def _pieces(heap):
	"""The size of each piece and whether it is in use, or None if they don't add up to the heap"""
	pieces = []
	position = 0
	while position < len(heap):
		size = struct.unpack_from("<Q", heap, position + 8)[0] & ~FLAGS
		following = position + size
		if size < SMALLEST_BYTES or following > len(heap):
			return None
		# The last piece is what is left of the heap for the next allocations
		is_used = following + HEADER_BYTES <= len(heap) and bool(
			struct.unpack_from("<Q", heap, following + 8)[0] & PREVIOUS_IN_USE)
		pieces.append((size, is_used))
		position = following
	return pieces
