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


RANDOMIZER = randomizer(255)  # of CCSDS. Then it repeats


# Frames, or CADUs: the sync marker, and codewords that are interleaved byte by byte and randomized. AHRPT and LRPT have
# four of them, and so 1024 bytes

CADU_BITS = 8192
MARKER = np.frombuffer(bytes.fromhex("1ACFFC1D"), np.uint8)
ASM = np.unpackbits(MARKER)
ASM_END = int(np.packbits(np.r_[0, 0, ASM[-6:]].astype(np.uint8))[0])  # the encoder's state after the marker
ASM_BEGIN = int(np.packbits(np.r_[0, 0, ASM[:6]].astype(np.uint8))[0])  # and after its first 6 bits
# The coded marker, 1 for a 0 and -1 for a 1. Its first 6 bits depend on those before it
MARKER_SIGNS = 1 - 2 * np.array(encode(ASM)).astype(int)

ROUNDS = 6  # of decoding again with the codewords that are solved already
TOLERANCE = 0.03  # how much worse than the best path a frame may be
MARKER_AGREEMENT = 0.75  # from -1 to 1. True markers have 0.97 at 4 dB, noise that looks like one up to 0.7
# With more erasures, a codeword would turn up for any bytes at all, as too few check symbols are left to contradict it
MOST_ERASURES = 24
CLEAR_BITS = 4  # that have to contradict a frame more than the same one rotated, until it is clear which is right


@numba.njit(cache=True)
def rs_correct_frame(frame, erased, corrected):
	"""Corrects a frame that isn't randomized in place. erased: a flag for each of its bytes. corrected: for each of the
	codewords the number of corrected bytes, or -1. True if all are good."""
	good = True
	count = corrected.size
	for lane in range(count):
		word = frame[4 + lane::count].copy()
		where = np.flatnonzero(erased[4 + lane::count])
		corrected[lane] = rs_correct(word, where) if where.size <= MOST_ERASURES else -1
		if corrected[lane] < 0:
			good = False
			continue
		frame[4 + lane::count] = word
	return good


def make_cadus(count, rng, codewords=4):
	"""Frames with random content, one in seven of them fill, not randomized."""
	size = 4 + 255 * codewords
	frames = rng.integers(0, 256, (count, size), dtype=np.uint8)
	frames[:, :4] = MARKER
	fill = rng.random(count) < 1 / 7
	frames[fill, 10:size - 32 * codewords] = 0
	frames[:, 4] = 0x43
	frames[:, 5] = np.where(fill, 0x7F, 0x4A)
	frames[:, 6:9] = np.arange(count)[:, None] >> np.array([16, 8, 0]) & 255
	frames[:, 9] = 0
	for frame in frames:
		for lane in range(codewords):
			word = frame[4 + lane::codewords].copy()
			rs_encode(word)
			frame[4 + lane::codewords] = word
	return frames


def randomize(frames):
	"""Adds the randomizer, or removes it."""
	frames = frames.copy()
	frames[..., 4:] ^= RANDOMIZER[np.arange(frames.shape[-1] - 4) % 255]
	return frames


def modulate(frames, code=AHRPT):
	"""The symbols of whole frames in QPSK. For AHRPT, their number is a multiple of 3."""
	coded = encode(np.unpackbits(randomize(frames).ravel()))
	sent = 1 - 2 * puncture(*coded, code).astype(np.float32)
	return (sent[::2] + 1j * sent[1::2]).astype(np.complex64)


def frame_signs(data):
	"""What is sent for a frame and for the marker after it: 1 for a 0 and -1 for a 1."""
	return 1 - 2 * np.array(encode(np.r_[np.unpackbits(randomize(data)), ASM])).astype(int)


@dataclasses.dataclass
class Solved:
	data: np.ndarray | None  # corrected and not randomized
	corrected: np.ndarray  # bytes in each codeword, -1 where it failed
	es_n0: float = np.nan  # dB
	wrong: int = 0  # of the channel's bits after the marker
	received: int = 0  # how many there were

	def measure(self, soft, signs):
		agreement = (soft * signs)[:, 32:]
		agreement = agreement[soft[:, 32:] != 0]
		self.wrong, self.received = int((agreement < 0).sum()), agreement.size
		if agreement.size > 1000:
			self.es_n0 = 10 * np.log10(agreement.mean() ** 2 / agreement.var())


def solve_frame(soft, erased, codewords=4, code=AHRPT, rounds=ROUNDS):
	"""soft: C1 and C2 for each bit of a frame and of the marker after it, 0 where nothing was sent or received. erased:
	flags for the bytes that are missing."""
	size = 4 + 255 * codewords
	corrected, solved = np.full(codewords, -1), np.zeros(codewords, bool)
	result = Solved(None, corrected)
	if not has_markers(soft, 8 * size, code):
		return result
	soft = soft[:, :8 * size + 6]
	bits = np.empty(8 * size + 6, np.uint8)
	bits[:32] = ASM
	known, best = np.full(bits.size - 32, -1, np.int8), None
	data = np.empty(size, np.uint8)
	for _ in range(rounds):
		metric = viterbi(soft[0, 32:], soft[1, 32:], ASM_END, ASM_BEGIN, bits[32:], known)
		if best is None:
			best = metric
			result.measure(soft, 1 - 2 * np.array(encode(bits)).astype(int))
		received = randomize(np.packbits(bits[:8 * size]))
		now = np.zeros(codewords, int)
		rs_correct_frame(received, erased, now)
		news = (now >= 0) & ~solved
		corrected[news] = now[news]
		if not news.any():
			return result
		solved |= news
		for lane in np.flatnonzero(news):
			data[4 + lane::codewords] = received[4 + lane::codewords]
		if solved.all():
			break
		# The codewords that are solved are certain, and help with the bits between them
		certain = np.repeat(solved[np.arange(size - 4) % codewords], 8)
		known[:-6] = np.where(certain, np.unpackbits(randomize(data)[4:]).astype(np.int8), -1)
	data[:4] = MARKER
	if solved.all() and not is_periodic(data):
		# Coded again, it has to be about as close to what was received as the best path was
		signs = frame_signs(data)[:, :bits.size]
		if best - (soft * signs)[:, 32:].sum() < TOLERANCE * np.abs(soft[:, 32:]).sum():
			result.data = data
			result.measure(soft, signs)
	return result


def solve_broken(before, after, frames, codewords=4, code=AHRPT, rounds=ROUNDS, cuts=32):
	"""Frames between two markers when bits are missing between them, all at one place. before, after: C1 and C2 of the
	same bits, those that were received from the first marker to the last one, that one included. The one has the right
	timing before the break, and the other after it. frames: how many were sent. For each of them what was solved, and
	how many of the received bits come before the break."""
	size = 8 * (4 + 255 * codewords)
	present = before.shape[1] - 32
	hole = frames * size - present
	index = np.arange(present + 6)
	ends = before[:, :present + 6], after[:, :present + 6]
	decoded = np.zeros((2, present + 6), np.uint8)
	decoded[0, :32] = ASM
	viterbi(ends[0][0, 32:], ends[0][1, 32:], ASM_END, -1, decoded[0, 32:])
	viterbi(ends[1][0], ends[1][1], -1, ASM_BEGIN, decoded[1])

	def signs_of_frame(n, data):
		"""What was sent on both sides if this is a frame, with the markers beside it. 0 beyond them"""
		signs = np.zeros((2, 2, present + 6), int)
		for side, offset in enumerate((-n * size, hole - n * size)):
			inside = (index + offset >= 6) & (index + offset < size + 32)
			signs[side][:, inside] = frame_signs(data)[:, index[inside] + offset]
		return signs

	def contradict(signs):
		"""How much was received on both sides that contradicts what was sent, for each bit"""
		return [np.maximum(-end * sign, 0).sum(0)[:present] for end, sign in zip(ends, signs)]

	def find_change(signs):
		"""Up to there the one side fits better, and from there on the other"""
		against = contradict(signs)
		levels = [np.abs(end).sum(0)[:present] for end in ends]
		both_known = np.all([sign.any(0)[:present] for sign in signs], 0)
		advantage = 2 * (against[1] - against[0]) + np.where(both_known, levels[0] - levels[1], 0)
		return int(np.argmax(np.cumsum(advantage))) + 1

	def solve_part(n, change):
		first, last = n * size, (n + 1) * size
		soft = np.concatenate([before[:, :change], np.zeros((2, hole), before.dtype), after[:, change:]], axis=1)
		missing = np.zeros(soft.shape[1], bool)
		missing[max(0, change - 4):change + hole + 4] = True
		return solve_frame(soft[:, first:last + 32], np.packbits(missing[first:last]) != 0, codewords, code, rounds)

	def solve_and_compare(n, change):
		"""If whole bytes are missing near one end of a frame, it can be taken for one that has them missing near the
		other end, with all bytes between them out of place. That is a valid frame too, see rotate(). The better one of
		the two counts, or none if that isn't clear"""
		solved = solve_part(n, change)
		step = np.lcm(8, len(code.places))
		by = (hole + step // 2) // step * step // 8
		if solved.data is None or by == 0 or abs(hole - 8 * by) > 1 or by >= size // 8 - 4:
			return solved, change
		signs = signs_of_frame(n, solved.data)
		own, own_change = contradict(signs), find_change(signs)
		clear = CLEAR_BITS * int(np.abs(before).sum() // np.count_nonzero(before))
		at = index[:present]
		others, changes, advantages = [], [], []
		for places in (-by, by):
			for inverted in (False, True):
				others.append(rotate(solved.data, places, inverted))
				signs = signs_of_frame(n, others[-1])
				other = contradict(signs)
				changes.append(find_change(signs))
				# Between their changes, both have the same bytes for what was received, but on the timing of different
				# sides. That one side is better there says nothing about the frame
				first, last = (own_change, changes[-1]) if places < 0 else (changes[-1], own_change)
				differs = (at < max(first, n * size + 38)) | (at >= min(last, (n + 1) * size - hole))
				advantages.append(int(np.where(at < changes[-1], *other)[differs].sum()
					- np.where(at < own_change, *own)[differs].sum()))
		best = int(np.argmin(advantages))
		if advantages[best] >= clear:
			return solved, change
		if advantages[best] <= -clear:
			other = solve_part(n, changes[best])
			if other.data is not None and np.array_equal(other.data, others[best]):
				return other, changes[best]
		solved.data = None
		return solved, change

	change = find_change([1 - 2 * np.array(encode(side)).astype(int) for side in decoded])
	found = [solve_and_compare(n, change) for n in range(frames)]
	# Some losses look like nothing but a few other bits, such as one of exactly two symbols. Reed-Solomon corrects 64
	# bytes in a row, so it is enough to try a change at every 32nd
	for n in range(frames):
		first, last = n * size, (n + 1) * size
		for cut in range(first, min(last, present) + 1, 8 * cuts) if found[n][0].data is None else ():
			moved = np.r_[decoded[0, :cut], np.zeros(hole, np.uint8), decoded[1, cut:]]
			missing = np.zeros(moved.size, bool)
			missing[cut:cut + hole] = hole > 16
			data = randomize(np.packbits(moved[first:last]))
			unknown = np.packbits(missing[first:last]) != 0
			if not rs_correct_frame(data, unknown, np.zeros(codewords, int)):
				continue
			# The frame itself then tells where exactly it is
			data[:4] = MARKER
			solved = solve_and_compare(n, find_change(signs_of_frame(n, data)))
			if solved[0].data is not None:
				found[n] = solved
				break
	return found


def rotate(data, by, inverted):
	"""The frame for which the same bytes would be sent, but each so many places later, the last ones first, and perhaps
	inverted. Its codewords are right too, as those of Reed-Solomon and the randomizer stay valid like this."""
	sent = randomize(data)
	sent[4:] = np.roll(sent[4:], by) ^ (255 if inverted else 0)
	return randomize(sent)


def is_periodic(data):
	"""Whether the bits that were sent repeat after 96. Most such patterns are codewords without any errors, for example
	when all of a codeword's symbols are the same. No signal at all gives bits that repeat after 1, and a strong
	carrier, because of the puncturing, after 3. A satellite never sends them."""
	sent = randomize(data)[4:]
	return np.mean(sent[12:] == sent[:-12]) > 0.5


def has_markers(soft, frame_bits, code):
	"""Whether the markers at both ends of a frame are there and the right way up. One that is mostly missing doesn't
	count, but then the other has to be complete."""
	signs = MARKER_SIGNS[:, 6:]
	complete = signs.shape[1] * code.sent_bits // len(code.places)
	received = []
	for at in (0, frame_bits):
		marker = soft[:, at + 6:at + 32]
		count = np.count_nonzero(marker)
		if count > complete // 2:
			received.append(count)
			if (marker * signs).sum() < MARKER_AGREEMENT * np.abs(marker).sum():
				return False
	return max(received, default=0) >= complete
