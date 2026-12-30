# SPDX-License-Identifier: MIT
# ImSDR - copyright (c) 2026 Lukas Hosek
"""Decodes a piece of a recording of Metop's AHRPT to CADUs, with every parameter of docs/metop-ahrpt-stream.md.

	.venv/bin/python tests/prototypes/ahrpt/decode.py RECORDING.cs8 --start 289 --seconds 1 [--output FILE.cadu]

It works on whole blocks instead of with loops: a piece of about a second at a time takes about 1 GB of memory.
"""
import argparse
import collections

import numpy as np
from scipy.signal import oaconvolve

SYMBOL_RATE = 7e6 / 3
ROLL_OFF = 0.6
ASM = np.unpackbits(np.frombuffer(bytes.fromhex("1ACFFC1D"), np.uint8))
CADU_BITS = 8192


def read_cs8(path, start, count, sample_rate):
	raw = np.fromfile(path, np.int8, 2 * count, offset=2 * round(start * sample_rate)).astype(np.float32)
	return (raw[::2] + 1j * raw[1::2]).astype(np.complex64)


# Demodulation

def root_raised_cosine(t, roll_off):
	"""The pulse at the times t, in symbols."""
	t = np.where(np.abs(t) < 1e-6, 1e-6, t)
	x = 4 * roll_off * t
	singular = np.abs(np.abs(x) - 1) < 1e-5
	with np.errstate(divide="ignore", invalid="ignore"):
		pulse = (np.sin(np.pi * t * (1 - roll_off)) + x * np.cos(np.pi * t * (1 + roll_off))) \
			/ (np.pi * t * (1 - x * x))
	angle = np.pi / 4 / roll_off
	limit = roll_off / np.sqrt(2) * ((1 + 2 / np.pi) * np.sin(angle) + (1 - 2 / np.pi) * np.cos(angle))
	return np.where(singular, limit, pulse)


def strongest_line(signal, rate, center, span):
	"""The frequency of the strongest spectral line within span of center."""
	size = signal.size
	spectrum = np.abs(np.fft.fft(signal * np.hanning(size).astype(np.float32)))
	frequency = np.fft.fftfreq(size, 1 / rate)
	near = np.flatnonzero(np.abs(frequency - center) < span)
	peak = near[np.argmax(spectrum[near])]
	a, b, c = np.log(spectrum[[peak - 1, peak, (peak + 1) % size]])
	return frequency[peak] + 0.5 * (a - c) / (a - 2 * b + c) * rate / size


def demodulate(x, sample_rate, roll_off=ROLL_OFF):
	"""QPSK symbols on the diagonals, turned by an unknown multiple of 90 degrees, the carrier's offset and the
	symbol rate."""
	# The fourth power removes the modulation and leaves a line at four times the offset
	carrier = strongest_line(x[:1 << 20] ** 4, sample_rate, 0, 260e3) / 4
	x = x * np.exp(-2j * np.pi * carrier / sample_rate * np.arange(x.size)).astype(np.complex64)

	# The power of the filtered signal has a line at the symbol rate, whose phase is the timing
	taps = np.arange(-20, 21)
	pulse = root_raised_cosine(taps * SYMBOL_RATE / sample_rate, roll_off).astype(np.float32)
	power = np.abs(oaconvolve(x, pulse, mode="same")) ** 2
	symbol_rate = strongest_line(power - power.mean(), sample_rate, SYMBOL_RATE, 400)
	block = 32768
	blocks = x.size // block
	tone = power * np.exp(-2j * np.pi * symbol_rate / sample_rate * np.arange(x.size))
	phase = np.unwrap(np.angle(tone[:blocks * block].reshape(blocks, block).sum(1)))
	timing = np.polynomial.Polynomial.fit((np.arange(blocks) + 0.5) * block, phase, min(3, blocks - 1))
	k = np.arange(20, int(x.size * symbol_rate / sample_rate) - 40)
	position = (k - timing(k * sample_rate / symbol_rate) / 2 / np.pi) * sample_rate / symbol_rate

	# The matched filter, evaluated only at the symbols, with 256 positions between two samples
	index = np.floor(position).astype(np.int64)
	fraction = np.round((position - index) * 256).astype(int)
	bank = np.array([root_raised_cosine((taps - f / 256) * SYMBOL_RATE / sample_rate, roll_off)
		for f in range(257)], np.float32)
	y = np.empty(k.size, np.complex64)
	for first in range(0, k.size, 65536):
		part = slice(first, first + 65536)
		y[part] = np.einsum("ij,ij->i", x[index[part][:, None] + taps], bank[fraction[part]])
	y /= np.sqrt(np.mean(np.abs(y) ** 2))

	# What is left of the carrier's offset, and its phase in blocks of 256 symbols
	rest = strongest_line(y[:1 << 20] ** 4, symbol_rate, 0, 4e3) / 4
	y *= np.exp(-2j * np.pi * rest / symbol_rate * np.arange(y.size)).astype(np.complex64)
	blocks = y.size // 256
	y = y[:blocks * 256]
	phase = np.unwrap(np.angle(-(y.reshape(blocks, 256) ** 4).sum(1))) / 4
	y *= np.exp(-1j * np.interp(np.arange(y.size), (np.arange(blocks) + 0.5) * 256, phase)).astype(np.complex64)
	return y, carrier + rest, symbol_rate


# Convolutional code: rate 1/2, constraint length 7. The newest bit is the lowest, so 171 and 133 octal are reversed

G1, G2 = 0x4F, 0x6D
PARITY = np.array([bin(v).count("1") & 1 for v in range(128)])
STATES = np.arange(64)
PREVIOUS = STATES >> 1, (STATES >> 1) | 32
EXPECTED = [[(1 - 2 * PARITY[((p << 1) | (STATES & 1)) & g]).astype(np.float32) for g in (G1, G2)] for p in PREVIOUS]


def depuncture(y, shift):
	"""Two symbols carry three bits: I has C1(1) and C1(3), Q has C2(1) and C2(2)."""
	y = y[shift:]
	pairs = y[:y.size // 2 * 2].reshape(-1, 2)
	missing = np.zeros(len(pairs), np.float32)
	c1 = np.stack([pairs[:, 0].real, missing, pairs[:, 1].real], 1).ravel()
	c2 = np.stack([pairs[:, 0].imag, pairs[:, 1].imag, missing], 1).ravel()
	return c1, c2


def viterbi(c1, c2, segment=2048, overlap=160):
	"""Soft decisions, positive for a 0. All segments are decoded at once, each with an overlap at both ends."""
	count = (c1.size + segment - 1) // segment
	steps = segment + 2 * overlap
	index = np.arange(count)[:, None] * segment + np.arange(steps)
	padding = overlap, count * segment - c1.size + overlap
	c1, c2 = (np.pad(c, padding)[index].T for c in (c1, c2))
	metric = np.zeros((count, 64), np.float32)
	decisions = np.empty((steps, count, 8), np.uint8)
	for t in range(steps):
		a, b = (metric[:, p] + c1[t][:, None] * e1 + c2[t][:, None] * e2 for p, (e1, e2) in zip(PREVIOUS, EXPECTED))
		second = b > a
		metric = np.where(second, b, a)
		if t % 64 == 0:
			metric -= metric.max(1, keepdims=True)
		decisions[t] = np.packbits(second, axis=1)
	state = metric.argmax(1)
	bits = np.empty((steps, count), np.uint8)
	for t in range(steps - 1, -1, -1):
		bits[t] = state & 1
		second = (decisions[t, np.arange(count), state >> 3] >> (7 - (state & 7))) & 1
		state = (state >> 1) | (second.astype(np.int64) << 5)
	return bits[overlap:overlap + segment].T.ravel()[:index.shape[0] * segment]


def encode(bits):
	history = np.concatenate([np.zeros(6, np.uint8), bits])
	return [np.bitwise_xor.reduce([history[6 - j:history.size - j] for j in range(7) if g >> j & 1])
		for g in (G1, G2)]


def channel_quality(c1, c2, bits):
	"""The share of received bits that differ from the decoded ones, encoded again, and Es/N0 in dB."""
	agreement = []
	for received, sent in zip((c1, c2), encode(bits[:c1.size])):
		agreement.append((received * (1.0 - 2.0 * sent))[received != 0])
	agreement = np.concatenate(agreement)
	return np.mean(agreement < 0), 10 * np.log10(agreement.mean() ** 2 / agreement.var())


def decode_symbols(y):
	"""Tries the two phases and the two positions of the puncturing. The ASM tells the other two phases."""
	def attempt(symbols, quarter_turns, shift):
		c1, c2 = depuncture((symbols * 1j ** quarter_turns).astype(np.complex64), shift)
		bits = viterbi(c1, c2)
		return channel_quality(c1, c2, bits), bits[:c1.size]
	choices = [(turns, shift) for turns in (0, 1) for shift in (0, 1)]
	best = min(choices, key=lambda c: attempt(y[:40000], *c)[0][0])
	return attempt(y, *best)


# Frames

def randomizer(size):
	"""x^8 + x^7 + x^5 + x^3 + 1, all ones at the first bit after the ASM."""
	register, bits = [1] * 8, []
	for _ in range(8 * size):
		bits.append(register[0])
		register = register[1:] + [register[0] ^ register[3] ^ register[5] ^ register[7]]
	return np.packbits(np.array(bits, np.uint8))


def find_cadus(bits):
	"""Frames without the randomizer, and the position of their first bits."""
	match = np.correlate(2.0 * bits - 1, 2.0 * ASM - 1, "valid")
	found = np.flatnonzero(np.abs(match) >= 20)
	if not found.size:
		return np.empty((0, 1024), np.uint8), found
	first = np.bincount(found % CADU_BITS, minlength=CADU_BITS).argmax()
	start = np.arange(first, bits.size - CADU_BITS + 1, CADU_BITS)
	inverted = match[start].sum() < 0
	frames = np.packbits(bits[start[:, None] + np.arange(CADU_BITS)] ^ inverted, axis=1)
	frames[:, 4:] ^= randomizer(1020)
	# Reed-Solomon doesn't cover the marker
	frames[:, :4] = np.packbits(ASM)
	return frames, start


# Reed-Solomon (255, 223): x^8 + x^7 + x^2 + x + 1, roots a^(11 j) for j = 112..143, symbols in the dual basis

EXP = np.zeros(510, np.int64)
LOG = np.zeros(256, np.int64)
value = 1
for power in range(255):
	EXP[power] = EXP[power + 255] = value
	LOG[value] = power
	value = value << 1 ^ (0x187 if value & 128 else 0)
MULTIPLY = np.zeros((256, 256), np.uint8)
MULTIPLY[1:, 1:] = EXP[LOG[1:, None] + LOG[None, 1:]]
TO_DUAL = np.array([np.bitwise_xor.reduce([row for k, row in enumerate(
	(0x7B, 0xAF, 0x99, 0xFA, 0x86, 0xEC, 0xEF, 0x8D)) if v >> k & 1] or [0]) for v in range(256)], np.uint8)
FROM_DUAL = np.argsort(TO_DUAL).astype(np.uint8)
ROOT_POWERS = EXP[11 * np.arange(112, 144)[:, None] * np.arange(254, -1, -1) % 255]


def multiply(a, b):
	return int(MULTIPLY[a, b])


def power_of(exponent):
	return int(EXP[exponent % 255])


def correct_codeword(word, syndromes):
	"""Corrects a codeword in place. The number of corrected symbols, or -1 if there are too many errors."""
	locator, previous = [1] + [0] * 32, [1] + [0] * 32
	length, gap, last = 0, 1, 1
	for n in range(32):
		discrepancy = int(syndromes[n])
		for i in range(1, length + 1):
			discrepancy ^= multiply(locator[i], syndromes[n - i])
		if discrepancy == 0:
			gap += 1
			continue
		before = locator[:]
		factor = multiply(discrepancy, power_of(-LOG[last]))
		for i in range(33 - gap):
			locator[i + gap] ^= multiply(factor, previous[i])
		if 2 * length <= n:
			length, previous, last, gap = n + 1 - length, before, discrepancy, 1
		else:
			gap += 1
	if length > 16:
		return -1

	def evaluate(polynomial, exponent):
		return int(np.bitwise_xor.reduce([multiply(c, power_of(exponent * i)) for i, c in enumerate(polynomial)]))

	exponents = 11 * np.arange(254, -1, -1)
	errors = [i for i, x in enumerate(exponents) if evaluate(locator[:length + 1], -x) == 0]
	if len(errors) != length:
		return -1
	evaluator = [int(np.bitwise_xor.reduce([multiply(locator[j], syndromes[i - j])
		for j in range(min(i, length) + 1)])) for i in range(32)]
	derivative = [locator[i] if i % 2 else 0 for i in range(1, length + 1)]
	for i in errors:
		x = exponents[i]
		size = multiply(evaluate(evaluator, -x), power_of(-LOG[evaluate(derivative, -x)]))
		word[i] ^= multiply(size, power_of(x * (1 - 112)))
	return length


def correct_frames(frames):
	"""Corrects the frames in place. Corrected symbols of each of the four codewords, -1 where it failed."""
	words = FROM_DUAL[frames[:, 4:].reshape(-1, 255, 4).transpose(0, 2, 1).reshape(-1, 255)]
	syndromes = np.stack([np.bitwise_xor.reduce(MULTIPLY[words, row[None]], axis=1) for row in ROOT_POWERS], 1)
	corrected = np.zeros(len(words), int)
	for i in np.flatnonzero(syndromes.any(1)):
		corrected[i] = correct_codeword(words[i], syndromes[i])
	frames[:, 4:] = TO_DUAL[words].reshape(-1, 4, 255).transpose(0, 2, 1).reshape(-1, 1020)
	return corrected.reshape(-1, 4)


def main():
	parser = argparse.ArgumentParser(description="Decodes a piece of a recording of Metop's AHRPT to CADUs")
	parser.add_argument("recording", help="8-bit I and Q, as the HackRF delivers them")
	parser.add_argument("--rate", type=float, default=6e6, help="samples per second")
	parser.add_argument("--start", type=float, default=0, help="seconds")
	parser.add_argument("--seconds", type=float, default=1)
	parser.add_argument("--output", help="writes the good frames, derandomised and corrected")
	arguments = parser.parse_args()

	x = read_cs8(arguments.recording, arguments.start, int(arguments.seconds * arguments.rate), arguments.rate)
	y, carrier, symbol_rate = demodulate(x, arguments.rate)
	(errors, es_n0), bits = decode_symbols(y)
	frames, _ = find_cadus(bits)
	corrected = correct_frames(frames)
	good = (corrected >= 0).all(1)
	print(f"Carrier {carrier:+.0f} Hz, {symbol_rate:.1f} symbols/s, Es/N0 {es_n0:.1f} dB, "
		f"{100 * errors:.2f} % of the channel bits wrong")
	print(f"{len(frames)} frames, {good.sum()} good, {corrected[corrected > 0].sum()} symbols corrected")
	spacecraft = collections.Counter(((frames[good, 4] & 63).astype(int) << 2 | frames[good, 5] >> 6).tolist())
	channels = collections.Counter((frames[good, 5] & 63).tolist())
	print(f"Spacecraft {dict(spacecraft)}, virtual channels {dict(sorted(channels.items()))}")
	if arguments.output:
		frames[good].tofile(arguments.output)


if __name__ == "__main__":
	main()
