# SPDX-License-Identifier: MIT
# ImSDR - copyright (c) 2026 Lukas Hosek
"""Decodes a second of a recording of Metop's AHRPT as an SDR with a narrower span would receive it, with and without an
equalizer. The recording has to be wide enough for the whole signal.

	.venv/bin/python tests/prototypes/ahrpt/narrow_span.py RECORDING.cs8 --start 60 --span rtl-2.4

It takes about 10 s and 2 GB of memory.
"""
import argparse

import numpy as np
from numpy.lib.stride_tricks import sliding_window_view
from scipy.signal import oaconvolve

import decode

RATE = 6e6

# The RTL-SDR with its tuner's filter at 2.8 MHz, from docs/rtl-sdr-investigation.md: the distance from the centre in
# MHz, and the level in dB. What is more than half the rate away folds into the span
RTL_SDR = {
	2.4: ([0, 0.5, 0.91, 1.01, 1.08, 1.2, 1.32, 1.39, 1.49, 1.6, 3],
		[0, -0.3, -1.5, -2.5, -4, -9, -18, -28, -39, -60, -90]),
	2.88: ([0, 0.7, 1.0, 1.09, 1.21, 1.3, 1.44, 1.58, 1.67, 1.79, 3],
		[0, -0.3, -1.5, -2.5, -4.5, -8, -14, -22, -30, -37, -90])}


def narrow(x, span):
	"""x with only what the span lets through, still at the old rate. "rtl-2.4", or a width in MHz for an ideal
	filter."""
	spectrum = np.fft.fft(x)
	frequency = np.fft.fftfreq(x.size, 1 / RATE)
	if not span.startswith("rtl-"):
		spectrum[np.abs(frequency) > float(span) * 1e6 / 2] = 0
		return np.fft.ifft(spectrum).astype(np.complex64)
	rate = float(span[4:])
	spectrum *= 10 ** (np.interp(np.abs(frequency) / 1e6, *RTL_SDR[rate]) / 20)
	size = round(x.size * rate * 1e6 / RATE)
	line = np.fft.fftfreq(x.size, 1 / x.size).astype(int)
	folded = np.zeros(x.size, complex)
	np.add.at(folded, ((line + size // 2) % size - size // 2) % x.size, spectrum)
	return np.fft.ifft(folded).astype(np.complex64)


def demodulate_halves(x):
	"""Like decode.demodulate(), but with two samples for each symbol, as the equalizer needs them."""
	carrier = decode.strongest_line(x[:1 << 20] ** 4, RATE, 0, 260e3) / 4
	x = x * np.exp(-2j * np.pi * carrier / RATE * np.arange(x.size)).astype(np.complex64)
	taps = np.arange(-20, 21)
	pulse = decode.root_raised_cosine(taps * decode.SYMBOL_RATE / RATE, decode.ROLL_OFF).astype(np.float32)
	power = np.abs(oaconvolve(x, pulse, mode="same")) ** 2
	symbol_rate = decode.strongest_line(power - power.mean(), RATE, decode.SYMBOL_RATE, 400)
	block = 32768
	blocks = x.size // block
	tone = power * np.exp(-2j * np.pi * symbol_rate / RATE * np.arange(x.size))
	phase = np.unwrap(np.angle(tone[:blocks * block].reshape(blocks, block).sum(1)))
	timing = np.polynomial.Polynomial.fit((np.arange(blocks) + 0.5) * block, phase, min(3, blocks - 1))
	k = np.arange(80, 2 * (int(x.size * symbol_rate / RATE) - 80)) / 2
	position = (k - timing(k * RATE / symbol_rate) / 2 / np.pi) * RATE / symbol_rate
	index = np.floor(position).astype(np.int64)
	fraction = np.round((position - index) * 256).astype(int)
	bank = np.array([decode.root_raised_cosine((taps - f / 256) * decode.SYMBOL_RATE / RATE, decode.ROLL_OFF)
		for f in range(257)], np.float32)
	y = np.empty(k.size, np.complex64)
	for first in range(0, k.size, 65536):
		part = slice(first, first + 65536)
		y[part] = np.einsum("ij,ij->i", x[index[part][:, None] + taps], bank[fraction[part]])

	# What is left of the carrier, from the symbols alone
	symbols = y[::2]
	rest = decode.strongest_line(symbols[:1 << 20] ** 4, symbol_rate, 0, 4e3) / 4
	turn = np.exp(-2j * np.pi * rest / symbol_rate * np.arange(symbols.size))
	blocks = symbols.size // 256
	# Each block with its neighbours: near the threshold, 256 symbols alone let the phase slip
	fourth = np.convolve(((symbols * turn)[:blocks * 256].reshape(blocks, 256) ** 4).sum(1), np.ones(8), mode="same")
	phase = np.unwrap(np.angle(-fourth)) / 4
	turn *= np.exp(-1j * np.interp(np.arange(symbols.size), (np.arange(blocks) + 0.5) * 256, phase))
	return y * np.repeat(turn, 2)[:y.size]


def equalize(y, reach=12, passes=3):
	"""The filter over 2 * reach symbols that brings the symbols closest to their own decisions."""
	count = y.size // 2
	windows = sliding_window_view(np.pad(y, 2 * reach), 4 * reach + 1)[::2][:count]
	training = slice(1000, 400_000)
	symbols = y[::2][:count]
	for _ in range(passes):
		decisions = np.sign(symbols[training].real) + 1j * np.sign(symbols[training].imag)
		a = windows[training]
		covariance = a.conj().T @ a
		covariance += 1e-3 * np.trace(covariance).real / len(covariance) * np.eye(len(covariance))
		symbols = windows @ np.linalg.solve(covariance, a.conj().T @ decisions).astype(np.complex64)
	return symbols


def describe(symbols):
	symbols = (symbols / np.sqrt(np.mean(np.abs(symbols) ** 2))).astype(np.complex64)
	(errors, es_n0), bits = decode.decode_symbols(symbols)
	frames, _ = decode.find_cadus(bits)
	good = (decode.correct_frames(frames) >= 0).all(1).sum() if len(frames) else 0
	return f"{es_n0:5.1f} dB, BER {errors:.1e}, {good:3d} of {len(frames)} frames good"


def main():
	parser = argparse.ArgumentParser(description="Decodes a recording of Metop's AHRPT through a narrower span")
	parser.add_argument("recording", help="8-bit I and Q at 6 MS/s")
	parser.add_argument("--start", type=float, default=0, help="seconds")
	parser.add_argument("--span", default="rtl-2.4", help="rtl-2.4, rtl-2.88, or the width of an ideal filter in MHz")
	arguments = parser.parse_args()
	x = decode.read_cs8(arguments.recording, arguments.start, int(RATE), RATE)
	y = demodulate_halves(narrow(x - x.mean(), arguments.span))
	print(f"{arguments.start:g} s, {arguments.span}: {describe(y[::2])}; equalized {describe(equalize(y))}")


if __name__ == "__main__":
	main()
