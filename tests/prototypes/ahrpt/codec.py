# SPDX-License-Identifier: MIT
# ImSDR - copyright (c) 2026 Lukas Hosek
"""The codes of Metop's AHRPT, fast enough for whole passes: frames to channel bits, and soft channel bits to frames.

A frame, or CADU, has 1024 bytes and begins with the sync marker. Soft bits are positive for a 0.
"""
import numba
import numpy as np

import decode

CADU_BITS = 8192
ASM = decode.ASM.astype(np.uint8)
ASM_END = int(np.packbits(np.r_[0, 0, ASM[-6:]].astype(np.uint8))[0])  # the encoder's state after the marker
ASM_BEGIN = int(np.packbits(np.r_[0, 0, ASM[:6]].astype(np.uint8))[0])  # and after its first 6 bits
RANDOMIZER = decode.randomizer(1020)

# The two generators both have their first and their last tap, so the branches of a butterfly differ only in their sign
SIGN1, SIGN2 = (np.array([1 - 2 * int(decode.PARITY[(p << 1) & g]) for p in range(32)], np.int8)
	for g in (decode.G1, decode.G2))


# Convolutional code

def encode(bits, state=0):
	"""C1 and C2 for every bit, not punctured."""
	history = np.concatenate([np.array([state >> k & 1 for k in range(5, -1, -1)], np.uint8), bits])
	return [np.bitwise_xor.reduce([history[6 - j:history.size - j] for j in range(7) if g >> j & 1])
		for g in (decode.G1, decode.G2)]


def puncture(c1, c2):
	"""QPSK symbols of bits whose number is a multiple of 3."""
	c1, c2 = (1 - 2 * c.reshape(-1, 3).astype(np.float32) for c in (c1, c2))
	symbols = np.empty((len(c1), 2), np.complex64)
	symbols[:, 0] = c1[:, 0] + 1j * c2[:, 0]
	symbols[:, 1] = c1[:, 2] + 1j * c2[:, 1]
	return symbols.ravel()


@numba.njit(fastmath=True, cache=True)
def viterbi(c1, c2, start, end, bits, prior=np.zeros(0, np.float32)):
	"""Decodes one stretch into bits. start and end: the encoder's states there, or -1 if unknown. prior: for each bit,
	how much is known of it beforehand, positive for a 0. The final metric."""
	count = c1.size
	decisions = np.empty((count, 64), np.uint8)
	old, new = np.zeros(64, np.float32), np.empty(64, np.float32)
	if start >= 0:
		old[:] = -1e9
		old[start] = 0
	removed = 0.0
	for t in range(count):
		if t % 64 == 63:
			# In a long stretch, the metrics would become so large that rounding hides what sets the paths apart
			highest = old.max()
			old -= highest
			removed += highest
		a, b = c1[t], c2[t]
		row = decisions[t]
		for j in range(32):
			metric = a * SIGN1[j] + b * SIGN2[j]
			low, high = old[j], old[j + 32]
			first, second = low + metric, high - metric
			row[2 * j] = second > first
			new[2 * j] = max(first, second)
			first, second = low - metric, high + metric
			row[2 * j + 1] = second > first
			new[2 * j + 1] = max(first, second)
		if prior.size:
			for j in range(32):
				new[2 * j] += prior[t]
				new[2 * j + 1] -= prior[t]
		old, new = new, old
	state = end if end >= 0 else np.argmax(old)
	metric = removed + old[state]
	for t in range(count - 1, -1, -1):
		bits[t] = state & 1
		state = state >> 1 | decisions[t, state] << 5
	return metric


# Reed-Solomon

EXP = np.tile(decode.EXP[:255], 9).astype(np.uint8)
LOG = decode.LOG.astype(np.int64)
FROM_DUAL, TO_DUAL = decode.FROM_DUAL, decode.TO_DUAL
FIRST_ROOT, ROOT_STEP, CHECKS = 112, 11, 32


@numba.njit(cache=True)
def gf(a, b):
	return EXP[LOG[a] + LOG[b]] if a and b else np.uint8(0)


def _generator():
	polynomial = [1]
	for j in range(CHECKS):
		root = int(EXP[ROOT_STEP * (FIRST_ROOT + j) % 255])
		polynomial = [a ^ int(gf(b, root)) for a, b in zip(polynomial + [0], [0] + polynomial)]
	return np.array(polynomial, np.uint8)


GENERATOR = _generator()


@numba.njit(cache=True)
def rs_encode(frame):
	"""Fills in the check symbols of a CADU that isn't randomized."""
	for lane in range(4):
		rest = np.zeros(CHECKS, np.uint8)
		for i in range(223):
			factor = FROM_DUAL[frame[4 + 4 * i + lane]] ^ rest[0]
			for k in range(CHECKS - 1):
				rest[k] = rest[k + 1] ^ gf(factor, GENERATOR[k + 1])
			rest[CHECKS - 1] = gf(factor, GENERATOR[CHECKS])
		for k in range(CHECKS):
			frame[4 + 4 * (223 + k) + lane] = TO_DUAL[rest[k]]


@numba.njit(cache=True)
def rs_correct(word, erased):
	"""Corrects a codeword in place, in the ordinary basis. erased: the positions known to be bad. The number of
	corrected symbols, or -1."""
	syndromes = np.zeros(CHECKS, np.uint8)
	for j in range(CHECKS):
		root = ROOT_STEP * (FIRST_ROOT + j) % 255
		value = np.uint8(0)
		for symbol in word:
			value = (EXP[LOG[value] + root] if value else np.uint8(0)) ^ symbol
		syndromes[j] = value
	if not syndromes.any():
		return 0
	erasures = erased.size
	if erasures > CHECKS:
		return -1

	# Berlekamp and Massey, beginning with the locator of the erasures
	locator = np.zeros(CHECKS + 1, np.uint8)
	locator[0] = 1
	for position in erased:
		x = ROOT_STEP * (254 - position) % 255
		for i in range(CHECKS, 0, -1):
			if locator[i - 1]:
				locator[i] ^= EXP[LOG[locator[i - 1]] + x]
	previous = locator.copy()
	length = erasures
	for n in range(erasures, CHECKS):
		discrepancy = np.uint8(0)
		for i in range(min(n, CHECKS) + 1):
			discrepancy ^= gf(locator[i], syndromes[n - i])
		previous[1:] = previous[:-1].copy()
		previous[0] = 0
		if discrepancy == 0:
			continue
		update = locator.copy()
		for i in range(CHECKS + 1):
			update[i] ^= gf(discrepancy, previous[i])
		if 2 * length <= n + erasures:
			length = n + 1 + erasures - length
			inverse = 255 - LOG[discrepancy]
			for i in range(CHECKS + 1):
				previous[i] = EXP[LOG[locator[i]] + inverse] if locator[i] else 0
		locator = update
	degree = 0
	for i in range(CHECKS + 1):
		if locator[i]:
			degree = i
	if degree != length or 2 * (length - erasures) + erasures > CHECKS:
		return -1

	# Chien and Forney
	evaluator = np.zeros(CHECKS, np.uint8)
	for i in range(CHECKS):
		for k in range(min(i, degree) + 1):
			evaluator[i] ^= gf(locator[k], syndromes[i - k])
	found = 0
	fixes = np.zeros((CHECKS, 2), np.int64)
	for position in range(255):
		x = ROOT_STEP * (254 - position) % 255
		inverse = (255 - x) % 255
		value = np.uint8(0)
		for i in range(degree + 1):
			if locator[i]:
				value ^= EXP[(LOG[locator[i]] + inverse * i) % 255]
		if value:
			continue
		top, bottom = np.uint8(0), np.uint8(0)
		for i in range(CHECKS):
			if evaluator[i]:
				top ^= EXP[(LOG[evaluator[i]] + inverse * i) % 255]
		for i in range(1, degree + 1, 2):
			if locator[i]:
				bottom ^= EXP[(LOG[locator[i]] + inverse * (i - 1)) % 255]
		if bottom == 0 or found == CHECKS:
			return -1
		fixes[found, 0] = position
		fixes[found, 1] = EXP[(LOG[top] + 255 - LOG[bottom] + x * (1 - FIRST_ROOT) % 255) % 255] if top else 0
		found += 1
	if found != degree:
		return -1
	for i in range(found):
		word[fixes[i, 0]] ^= np.uint8(fixes[i, 1])
	return found


# With more erasures, a codeword would turn up for any bytes at all, as too few check symbols are left to contradict it.
# And where next to nothing was received, the Viterbi decoder returns zeros, which the randomizer turns into a codeword
MOST_ERASURES = 24


@numba.njit(cache=True)
def rs_correct_frame(frame, erased, corrected):
	"""Corrects a derandomized CADU in place. erased: a flag for each of the 1024 bytes. corrected: for each of the four
	codewords the number of corrected symbols, or -1. True if all are good."""
	word = np.empty(255, np.uint8)
	good = True
	for lane in range(4):
		for i in range(255):
			word[i] = FROM_DUAL[frame[4 + 4 * i + lane]]
		where = np.flatnonzero(erased[4 + lane::4])
		corrected[lane] = rs_correct(word, where) if where.size <= MOST_ERASURES else -1
		if corrected[lane] < 0:
			good = False
			continue
		for i in range(255):
			frame[4 + 4 * i + lane] = TO_DUAL[word[i]]
	return good


# Whole frames

def make_cadus(count, rng):
	"""Frames with random content, one in seven of them fill, not randomized."""
	frames = rng.integers(0, 256, (count, 1024), dtype=np.uint8)
	frames[:, :4] = np.frombuffer(bytes.fromhex("1ACFFC1D"), np.uint8)
	fill = rng.random(count) < 1 / 7
	frames[fill, 10:896] = 0
	frames[:, 4] = 0x43
	frames[:, 5] = np.where(fill, 0x7F, 0x4A)
	frames[:, 6:9] = np.arange(count)[:, None] >> np.array([16, 8, 0]) & 255
	frames[:, 9] = 0
	for frame in frames:
		rs_encode(frame)
	return frames


def randomize(frames):
	"""Adds the randomizer, or removes it."""
	frames = frames.copy()
	frames[:, 4:] ^= RANDOMIZER
	return frames


def modulate(frames):
	"""The symbols of whole frames, whose number is a multiple of 3."""
	bits = np.unpackbits(randomize(frames).ravel())
	return puncture(*encode(bits))
