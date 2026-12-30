# SPDX-License-Identifier: MIT
# ImSDR - copyright (c) 2026 Lukas Hosek
"""Reference for src/bitstream/: convolutional code, Reed-Solomon and randomizer, in both directions, with the numbers
of CCSDS and of Metop's AHRPT. Compiled by numba, so that it is fast enough for whole passes.

Soft bits are positive for a 0. A state of the encoder is its last 6 bits, the newest lowest.
"""
import collections
import dataclasses

import numba
import numpy as np


# Convolutional code: rate 1/2, constraint length 7

@dataclasses.dataclass(frozen=True)
class Code:
	"""first, second: the generators, with the newest bit highest. places: for each bit of a period of the puncturing,
	which of the bits that are sent its two coded ones are, or -1."""
	first: int = 0o171
	second: int = 0o133
	places: tuple = ((0, 1),)

	@property
	def sent_bits(self):
		return max(max(place) for place in self.places) + 1


PLAIN = Code()  # as LRPT has it
AHRPT = Code(places=((0, 1), (-1, 3), (2, -1)))  # C1 on I and C2 on Q, of two symbols for three bits


def encode(bits, state=0, code=PLAIN):
	"""C1 and C2 for every bit, not punctured."""
	history = np.concatenate([np.array([state >> k & 1 for k in range(5, -1, -1)], np.uint8), bits])
	return [np.bitwise_xor.reduce([history[6 - age:history.size - age] for age in range(7) if g >> (6 - age) & 1])
		for g in (code.first, code.second)]


def puncture(c1, c2, code):
	"""What is sent of whole periods, in the order in which it is sent."""
	period = len(code.places)
	sent = np.empty((len(c1) // period, code.sent_bits), c1.dtype)
	for k, places in enumerate(code.places):
		for c, place in zip((c1, c2), places):
			if place >= 0:
				sent[:, place] = c[k::period]
	return sent.ravel()


def depuncture(received, shift, count, code):
	"""C1 and C2 of count bits, 0 where they weren't sent. received begins with a period, and the first bit is number
	shift of it."""
	period = len(code.places)
	bit = np.arange(shift, shift + count)
	out = np.zeros((2, count), received.dtype)
	for row, places in zip(out, zip(*code.places)):
		place = np.array(places)[bit % period]
		row[:] = np.where(place >= 0, received[bit // period * code.sent_bits + np.maximum(place, 0)], 0)
	return out


def branch_signs(generator):
	"""For the older states without the oldest bit, and a new bit 0: 1 if the coded bit is a 0, otherwise -1."""
	return np.array([1 - 2 * (sum(state >> (age - 1) & generator >> (6 - age) for age in range(1, 6)) & 1)
		for state in range(32)], np.int8)


SIGN1, SIGN2 = branch_signs(PLAIN.first), branch_signs(PLAIN.second)


@numba.njit(cache=True)
def viterbi(c1, c2, start, end, bits, known=np.zeros(0, np.int8), sign1=SIGN1, sign2=SIGN2):
	"""Decodes one stretch into bits. start and end: the encoder's states there, or -1 if unknown. known: bits that are
	certain beforehand, or -1. The sum of all soft bits, negative where they contradict the result."""
	count = c1.size
	decisions = np.empty((count, 64), np.uint8)
	old, new = np.zeros(64), np.empty(64)
	if start >= 0:
		old[:] = -1e12
		old[start] = 0
	for t in range(count):
		a, b = np.float64(c1[t]), np.float64(c2[t])
		row = decisions[t]
		for j in range(32):
			# Both generators have the oldest and the newest bit, so the four branches differ only in their sign
			metric = a * sign1[j] + b * sign2[j]
			low, high = old[j], old[j + 32]
			first, second = low + metric, high - metric
			row[2 * j] = second > first
			new[2 * j] = max(first, second)
			first, second = low - metric, high + metric
			row[2 * j + 1] = second > first
			new[2 * j + 1] = max(first, second)
		if known.size and known[t] >= 0:
			new[1 - known[t]::2] = -1e12
		old, new = new, old
	state = end if end >= 0 else np.argmax(old)
	metric = old[state]
	for t in range(count - 1, -1, -1):
		bits[t] = state & 1
		state = state >> 1 | decisions[t, state] << 5
	return metric


# Reed-Solomon with codewords of 255 bytes

Rs = collections.namedtuple("Rs", "exp log first_root root_step checks to_sent from_sent generator")


def make_rs(polynomial, first_root, root_step, checks, sent_as=tuple(1 << k for k in range(8))):
	"""polynomial: of the field. The roots are a^(root_step * (first_root + j)). sent_as: the byte that is sent for a^0,
	a^1, ..."""
	exp, log = np.zeros(255, np.int64), np.zeros(256, np.int64)
	value = 1
	for power in range(255):
		exp[power], log[value] = value, power
		value = value << 1 ^ (polynomial if value & 128 else 0)
	to_sent = np.array([np.bitwise_xor.reduce([row for k, row in enumerate(sent_as) if v >> k & 1] or [0])
		for v in range(256)], np.uint8)
	exp = np.tile(exp, 9).astype(np.uint8)  # long enough for sums of logarithms
	generator = [1]
	for j in range(checks):
		root = int(exp[root_step * (first_root + j) % 255])
		generator = [a ^ int(multiply(exp, log, b, root)) for a, b in zip(generator + [0], [0] + generator)]
	return Rs(exp, log, first_root, root_step, checks, to_sent, np.argsort(to_sent).astype(np.uint8),
		np.array(generator, np.uint8))


@numba.njit(cache=True)
def multiply(exp, log, a, b):
	return exp[log[a] + log[b]] if a and b else np.uint8(0)


CCSDS = make_rs(0x187, 112, 11, 32, (0x7B, 0xAF, 0x99, 0xFA, 0x86, 0xEC, 0xEF, 0x8D))  # in the dual basis


@numba.njit(cache=True)
def rs_encode(word, rs=CCSDS):
	"""Fills in the check bytes of a codeword."""
	rest = np.zeros(rs.checks, np.uint8)
	for i in range(255 - rs.checks):
		factor = rs.from_sent[word[i]] ^ rest[0]
		for k in range(rs.checks - 1):
			rest[k] = rest[k + 1] ^ multiply(rs.exp, rs.log, factor, rs.generator[k + 1])
		rest[rs.checks - 1] = multiply(rs.exp, rs.log, factor, rs.generator[rs.checks])
	for k in range(rs.checks):
		word[255 - rs.checks + k] = rs.to_sent[rest[k]]


@numba.njit(cache=True)
def rs_correct(sent, erased, rs=CCSDS):
	"""Corrects a codeword in place. erased: the positions known to be bad. The number of corrected bytes, or -1."""
	EXP, LOG, CHECKS, STEP = rs.exp, rs.log, rs.checks, rs.root_step
	word = np.empty(255, np.uint8)
	for i in range(255):
		word[i] = rs.from_sent[sent[i]]
	syndromes = np.zeros(CHECKS, np.uint8)
	for j in range(CHECKS):
		root = STEP * (rs.first_root + j) % 255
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
		x = STEP * (254 - position) % 255
		for i in range(CHECKS, 0, -1):
			if locator[i - 1]:
				locator[i] ^= EXP[LOG[locator[i - 1]] + x]
	previous = locator.copy()
	length = erasures
	for n in range(erasures, CHECKS):
		discrepancy = np.uint8(0)
		for i in range(min(n, CHECKS) + 1):
			discrepancy ^= multiply(EXP, LOG, locator[i], syndromes[n - i])
		previous[1:] = previous[:-1].copy()
		previous[0] = 0
		if discrepancy == 0:
			continue
		update = locator.copy()
		for i in range(CHECKS + 1):
			update[i] ^= multiply(EXP, LOG, discrepancy, previous[i])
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
			evaluator[i] ^= multiply(EXP, LOG, locator[k], syndromes[i - k])
	found = 0
	fixes = np.zeros((CHECKS, 2), np.int64)
	for position in range(255):
		x = STEP * (254 - position) % 255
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
		fixes[found, 1] = EXP[(LOG[top] + 255 - LOG[bottom] + x * (1 - rs.first_root) % 255) % 255] if top else 0
		found += 1
	if found != degree:
		return -1
	for i in range(found):
		sent[fixes[i, 0]] = rs.to_sent[word[fixes[i, 0]] ^ np.uint8(fixes[i, 1])]
	return found


# Randomizer

def randomizer(size, polynomial=0x1A9):
	"""The first bytes of the sequence of a polynomial of degree 8, which begins with ones."""
	register, bits = [1] * 8, []
	for _ in range(8 * size):
		bits.append(register[0])
		register = register[1:] + [sum(register[k] for k in range(8) if polynomial >> k & 1) & 1]
	return np.packbits(np.array(bits, np.uint8))


# Frames of 1024 bytes, or CADUs: the sync marker, and four codewords that are interleaved and randomized

CADU_BITS = 8192
MARKER = np.frombuffer(bytes.fromhex("1ACFFC1D"), np.uint8)
ASM = np.unpackbits(MARKER)
ASM_END = int(np.packbits(np.r_[0, 0, ASM[-6:]].astype(np.uint8))[0])  # the encoder's state after the marker
ASM_BEGIN = int(np.packbits(np.r_[0, 0, ASM[:6]].astype(np.uint8))[0])  # and after its first 6 bits
RANDOMIZER = randomizer(1020)

# With more erasures, a codeword would turn up for any bytes at all, as too few check symbols are left to contradict it
MOST_ERASURES = 24


@numba.njit(cache=True)
def rs_correct_frame(frame, erased, corrected):
	"""Corrects a derandomized CADU in place. erased: a flag for each of the 1024 bytes. corrected: for each of the four
	codewords the number of corrected bytes, or -1. True if all are good."""
	good = True
	for lane in range(4):
		word = frame[4 + lane::4].copy()
		where = np.flatnonzero(erased[4 + lane::4])
		corrected[lane] = rs_correct(word, where) if where.size <= MOST_ERASURES else -1
		if corrected[lane] < 0:
			good = False
			continue
		frame[4 + lane::4] = word
	return good


def make_cadus(count, rng):
	"""Frames with random content, one in seven of them fill, not randomized."""
	frames = rng.integers(0, 256, (count, 1024), dtype=np.uint8)
	frames[:, :4] = MARKER
	fill = rng.random(count) < 1 / 7
	frames[fill, 10:896] = 0
	frames[:, 4] = 0x43
	frames[:, 5] = np.where(fill, 0x7F, 0x4A)
	frames[:, 6:9] = np.arange(count)[:, None] >> np.array([16, 8, 0]) & 255
	frames[:, 9] = 0
	for frame in frames:
		for lane in range(4):
			word = frame[4 + lane::4].copy()
			rs_encode(word)
			frame[4 + lane::4] = word
	return frames


def randomize(frames):
	"""Adds the randomizer, or removes it."""
	frames = frames.copy()
	frames[:, 4:] ^= RANDOMIZER
	return frames


def modulate(frames):
	"""The symbols of whole frames of AHRPT, whose number is a multiple of 3."""
	coded = encode(np.unpackbits(randomize(frames).ravel()))
	sent = 1 - 2 * puncture(*coded, AHRPT).astype(np.float32)
	return (sent[::2] + 1j * sent[1::2]).astype(np.complex64)
