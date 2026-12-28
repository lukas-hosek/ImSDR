# SPDX-License-Identifier: MIT
# ImSDR - copyright (c) 2026 Lukas Hosek
"""One experiment with the suppressor: try_all.py <experiment> <recording> <megasamples/s>. The experiments are levels,
remains, drift, start, losses, stations, steps, carriers and real_losses."""
import sys
from pathlib import Path

import numpy as np
from scipy.signal import oaconvolve

from r2 import load

sys.path.insert(0, str(Path(__file__).parents[2]))
from reference.front_end import halfband
from reference import pattern_suppressor
from reference.pattern_suppressor import PERIOD, WINDOW, PatternSuppressor

STRONGEST_LINES = 12 # at multiples of 1/12 of the rate


def to_iq(real):
	"""As dsp::RealToIqConverter12Bit does it: ci16, in which a step of the ADC has 8 units"""
	shifted = real.astype(np.complex64) * np.tile(np.array([1, 1j, -1, -1j], np.complex64), len(real) // 4)
	result = oaconvolve(shifted, halfband(0.95 / 4).astype(np.float32))[:len(real):2] * 16
	return np.rint(result.astype(np.complex64).view(np.float32)).astype(np.int16).reshape(-1, 2)


def spectrum(samples, size=98304):
	"""dBFS of the ADC, as the average power in each bin; a line reads its own level. Whole MHz lie on bins."""
	window = np.blackman(size).astype(np.float32)
	pieces = samples[:len(samples) // size * size].astype(np.float32).reshape(-1).view(np.complex64).reshape(-1, size)
	power = (np.abs(np.fft.fft(pieces * window / window.sum(), axis=1)) ** 2).mean(0)
	return 10 * np.log10(np.fft.fftshift(power) / 16384 ** 2 + 1e-30)


def report(name, before, after, rate):
	usable = slice(int(0.025 * 98304), int(0.975 * 98304))
	frequency = (np.arange(98304) / 98304 - 0.5) * rate / 1e6
	texts = []
	for samples in (before, after):
		level = spectrum(samples)[usable]
		peak = level.argmax()
		texts.append(f"{level[peak]:.1f} at {frequency[usable][peak]:+.4f} MHz, noise {np.median(level):.2f},"
			f" {int((level > np.median(level) + 6).sum())} bins 6 dB above it")
	print(f"{name}: {texts[0]}  ->  {texts[1]}")


def levels(name, rate):
	samples = to_iq(np.array(load(name)))
	after = PatternSuppressor(rate * 1e6).process(samples)
	half = len(after) // 2
	report(name, samples[half:len(after)], after[half:], rate * 1e6)


def remains(name, rate):
	"""The strongest lines that are left, and what is left of those that the pattern has"""
	samples = to_iq(np.array(load(name)))
	after = PatternSuppressor(rate * 1e6).process(samples)
	half = len(after) // 2
	before, level = spectrum(samples[half:len(after)]), spectrum(after[half:])
	frequency = (np.arange(98304) / 98304 - 0.5) * rate
	usable = np.abs(frequency) < 0.475 * rate
	peaks = [i for i in np.flatnonzero(usable)
		if level[i] == level[i - 200:i + 201].max() and level[i] > np.median(level) + 6]
	peaks.sort(key=lambda i: -level[i])
	print(f"{name}: left", " ".join(f"{frequency[i]:+.3f}:{level[i]:.0f}" for i in peaks[:9]))
	whole = 49152 + np.round(np.arange(-5, 6) * 98304 / rate).astype(int)
	whole = whole[(np.abs(whole - 49152) < 0.475 * 98304)]
	print("   whole MHz:", " ".join(
		f"{frequency[i]:+.0f}:{before[i - 1:i + 2].max():.0f}>{level[i - 1:i + 2].max():.0f}" for i in whole))
	place = frequency * PERIOD / rate
	near = usable & (np.abs(place - np.round(place)) < 0.01) & (np.abs(np.arange(98304)[:, None] - whole).min(1) > 3)
	print(f"   between them, on multiples of {rate * 1e6 / PERIOD:.0f} Hz: strongest {before[near].max():.0f}"
		f" > {level[near].max():.0f}")


def drift(name, rate):
	"""Which time constant follows the lines best"""
	samples = to_iq(np.array(load(name)))
	for time_constant in (0.1, 0.3, 1, 3):
		pattern_suppressor.TIME_CONSTANT = time_constant
		after = PatternSuppressor(rate * 1e6).process(samples)
		level = spectrum(after[len(after) // 2:])
		whole = 49152 + np.arange(-5, 6) * 8192 # bins
		print(name, time_constant, "s: strongest line at a whole MHz", round(level[whole].max(), 1), "average of the 11",
			round(10 * np.log10((10 ** (level[whole] / 10)).mean()), 1), "noise", round(np.median(level), 2))


def start(name, rate):
	samples = to_iq(np.array(load(name)))
	piece = WINDOW * PERIOD * 2
	after = PatternSuppressor(rate * 1e6).process(samples[:piece * 40])
	usable = slice(int(0.025 * piece), int(0.975 * piece))
	levels = [spectrum(after[i * piece:(i + 1) * piece])[usable] for i in range(39)]
	places = [0, 1, 2, 3, 4, 8, 16, 38]
	print(name, "strongest line per", round(piece / rate / 1e3, 1), "ms:", [round(float(levels[i].max())) for i in places],
		"noise:", [round(float(np.median(levels[i])), 1) for i in places])


def losses(name, rate):
	"""Pieces of any length taken out at random"""
	samples = to_iq(np.array(load(name)))[:9_000_000]
	random = np.random.default_rng(2)
	found, late, more, missed = 0, [], 0, []
	for _ in range(20):
		at, lost = int(random.integers(3_000_000, 5_000_000)), int(random.integers(1, 6000))
		suppressor = PatternSuppressor(rate * 1e6)
		suppressor.process(np.concatenate([samples[:at], samples[at + lost:]]))
		times = [window * WINDOW * PERIOD - at for window in suppressor.restarts] # when a new table is there
		found += any(time > 0 for time in times)
		more += max(0, len(times) - 1)
		missed += [] if any(time > 0 for time in times) else [lost % STRONGEST_LINES]
		late += [min(time for time in times if time > 0) / rate / 1e3] if any(time > 0 for time in times) else []
	suppressor = PatternSuppressor(rate * 1e6)
	suppressor.process(samples)
	print(f"{name}: found {found} of 20, new pattern after {np.median(late):.1f} ms, at most {max(late):.1f};"
		f" further restarts {more}, without a loss {len(suppressor.restarts)}; not found, modulo 12: {missed}")


def station(length, rate, offset, level_db, seed=3):
	"""A strong FM station with slow noise as its sound, and 75 kHz of deviation"""
	random = np.random.default_rng(seed)
	audio = np.convolve(random.standard_normal(length // 400 + 64), np.hanning(16), "same")
	audio = np.interp(np.arange(length) / 400, np.arange(len(audio)), audio / audio.std() / 2)
	phase = 2 * np.pi * np.cumsum(np.clip(audio, -1, 1) * 75e3 / rate + offset / rate)
	return 16384 * 10 ** (level_db / 20) * np.stack([np.cos(phase), np.sin(phase)], 1)


def stations(name, rate):
	"""A strong station right on a line, beside one, and on three: nothing may be added to the rest of the span"""
	samples = to_iq(np.array(load(name)))[:12_000_000]
	fs = rate * 1e6
	frequency = (np.arange(98304) / 98304 - 0.5) * fs
	for text, places in (
			("on the +2 MHz line", [2e6]), ("100 kHz beside it", [2.1e6]), ("on +2, 0 and -2", [2e6, 0, -2e6])):
		loud = np.rint(samples + sum(station(len(samples), fs, place, -12 - 4 * len(places), i)
			for i, place in enumerate(places))).astype(np.int16)
		suppressor = PatternSuppressor(fs)
		after = suppressor.process(loud)
		quiet = np.abs(frequency) < 0.475 * fs
		for place in places:
			quiet &= np.abs(frequency - place) > 400e3

		def rest(part):
			level = spectrum(part)[quiet]
			return f"{level.max():.1f}/{np.median(level):.2f}"
		n = len(after)
		print(f"{name}, station {text}: {len(suppressor.restarts)} restarts; strongest line/noise elsewhere, before"
			f" {rest(loud[n // 2:n])}, after {rest(after[n // 2:])}; from 16 to 115 ms before {rest(loud[196608:1376256])},"
			f" after {rest(after[196608:1376256])}")


def steps(name, rate):
	"""Something loud begins in the middle: what a restart that isn't needed does to the rest of the span"""
	samples = to_iq(np.array(load(name)))[:12_000_000]
	fs, half = rate * 1e6, 5_898_240 + 20_000
	loud = to_iq(np.array(load("highest")))[:12_000_000]
	frequency = (np.arange(98304) / 98304 - 0.5) * fs
	for text, second, places in (("three stations", np.rint(samples + sum(station(len(samples), fs, place, -22, i)
			for i, place in enumerate((2e6, 0, -2e6)))).astype(np.int16), (2e6, 0, -2e6)), ("highest gain", loud, ())):
		quiet = np.abs(frequency) < 0.475 * fs
		for place in places + ((-1.3e6,) if not places else ()):
			quiet &= np.abs(frequency - place) > 400e3
		both = np.concatenate([samples[:half], second[half:]])
		suppressor = PatternSuppressor(fs)
		after = suppressor.process(both)
		first = half // 98304 + 1 # pieces of 8 ms
		texts = []
		for i in (first, first + 1, first + 2, first + 4, first + 10, first + 40):
			levels = [spectrum(part[i * 98304:(i + 1) * 98304])[quiet] for part in (both, after)]
			texts.append(f"{levels[0].max():.0f}>{levels[1].max():.0f} ({np.median(levels[1]) - np.median(levels[0]):+.2f})")
		print(f"{name}, then {text}: restarts {[w - half // 49152 for w in suppressor.restarts]} windows later;"
			f" strongest line elsewhere per 8 ms, before>after (change of the noise): {' '.join(texts)}")


def carriers(name, rate):
	"""What is left of a steady carrier near a line that the pattern can contain"""
	samples = to_iq(np.array(load(name)))[:14_000_000]
	fs = rate * 1e6
	n = np.arange(len(samples))
	for distance in (0, 0.1, 0.3, 1, 3, 10, 100, 900):
		phase = 2 * np.pi * (712 * fs / PERIOD + distance) / fs * n
		wave = np.exp(1j * phase)
		loud = np.rint(samples + 26 * np.stack([wave.real, wave.imag], 1)).astype(np.int16) # -56 dBFS
		after = PatternSuppressor(fs).process(loud)
		half = len(after) * 2 // 3
		z = after[half:, 0] + 1j * after[half:, 1]
		left = np.abs(np.mean(z * wave[half:len(after)].conj())) / 26
		print(f"{name}: carrier {distance} Hz beside a multiple of {fs / PERIOD:.1f} Hz: {20 * np.log10(left):.2f} dB")


def real_losses(name, rate):
	samples = to_iq(np.array(load(name)))
	suppressor = PatternSuppressor(rate * 1e6)
	after = suppressor.process(samples)
	size = WINDOW * PERIOD
	usable = slice(int(0.025 * size), int(0.975 * size))
	before, left = (np.array([spectrum(part[i:i + size], size)[usable].max()
		for i in range(0, len(after) - size + 1, size)]) for part in (samples, after))
	print(name, len(after) // size, "windows, restarts at", suppressor.restarts)
	print(f"windows with a line above -80 dBFS: {(before > -80).sum()} -> {(left > -80).sum()}, at",
		np.flatnonzero(left > -80))
	# By how much the pattern moved from one part between two gaps to the next, in real samples from 0 to 23
	edges = [0] + suppressor.restarts + [len(after) // size]
	folds = [samples[(a + 1) * size:(b - 2) * size].reshape(-1, STRONGEST_LINES, 2).mean(0)
		for a, b in zip(edges, edges[1:]) if b - a > 8]
	lines = [np.fft.fft(fold[:, 0] + 1j * fold[:, 1]) for fold in folds]
	turn = np.exp(2j * np.pi * np.outer(np.arange(STRONGEST_LINES), np.arange(STRONGEST_LINES)) / STRONGEST_LINES)
	print("moved by, in IQ samples of 12:", [int(np.abs(b - a * turn).sum(1).argmin()) for a, b in zip(lines, lines[1:])])


globals()[sys.argv[1]](sys.argv[2], float(sys.argv[3]))
