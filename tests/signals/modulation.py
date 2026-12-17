# SPDX-License-Identifier: MIT
# ImSDR - copyright (c) 2026 Lukas Hosek
"""Modulators. All of them use the FFT on the whole signal, so a signal whose tones fit a whole number of times into
its length can be played in a loop without a jump."""
import numpy as np

from . import rds

PILOT = 19_000


def tone(frequency, seconds, sample_rate, amplitude=1.0):
	time = np.arange(round(seconds * sample_rate)) / sample_rate
	return amplitude * np.sin(2 * np.pi * frequency * time)


def upsample(signal, sample_count):
	"""Perfect interpolation of a signal, real or complex, that repeats"""
	if np.iscomplexobj(signal):
		return upsample(signal.real, sample_count) + 1j * upsample(signal.imag, sample_count)
	spectrum = np.zeros(sample_count // 2 + 1, complex)
	source = np.fft.rfft(signal)
	spectrum[:len(source)] = source
	return np.fft.irfft(spectrum, sample_count) * (sample_count / len(signal))


def pre_emphasis(audio, sample_rate, time_constant):
	frequency = np.fft.rfftfreq(len(audio), 1 / sample_rate)
	return np.fft.irfft(np.fft.rfft(audio) * (1 + 2j * np.pi * frequency * time_constant), len(audio))


def frequency_modulate(signal, sample_rate, deviation):
	"""signal is 1.0 at the full deviation, in Hz"""
	frequency = np.fft.rfftfreq(len(signal), 1 / sample_rate)
	spectrum = np.fft.rfft(signal)
	integral = np.zeros_like(spectrum)
	integral[1:] = spectrum[1:] / (2j * np.pi * frequency[1:])
	return np.exp(2j * np.pi * deviation * np.fft.irfft(integral, len(signal)))


def stereo_multiplex(left, right, sample_rate, rds_bits=None, pilot_level=0.09, rds_level=0.05):
	"""left and right at up to 1.0, with pre-emphasis already applied"""
	time = np.arange(len(left)) / sample_rate
	pilot_phase = 2 * np.pi * PILOT * time
	audio_level = 1 - pilot_level - (rds_level if rds_bits is not None else 0)
	signal = audio_level * ((left + right) / 2 + (left - right) / 2 * np.sin(2 * pilot_phase))
	signal += pilot_level * np.sin(pilot_phase)
	if rds_bits is not None:
		signal += rds_level * rds.baseband(rds_bits, len(left)) * np.sin(3 * pilot_phase)
	return signal


def morse_keying(text, dot_seconds, seconds, sample_rate, edge_seconds=0.005):
	"""0 to 1, with soft edges. The text repeats until the time is over"""
	codes = {"C": "-.-.", "Q": "--.-", "D": "-..", "E": ".", "T": "-", "S": "..."}
	units = []
	for letter in text:
		if letter == " ":
			units += [0] * 4
			continue
		for mark in codes[letter]:
			units += [1] * (3 if mark == "-" else 1) + [0]
		units += [0] * 2
	dot_samples = round(dot_seconds * sample_rate)
	sample_count = round(seconds * sample_rate)
	pattern = np.repeat(np.array(units, float), dot_samples)
	repetitions = sample_count // len(pattern)
	if repetitions == 0:
		raise ValueError("the signal is too short for the text")
	keying = np.zeros(sample_count)
	keying[:repetitions * len(pattern)] = np.tile(pattern, repetitions)
	edge = np.hanning(round(edge_seconds * sample_rate) + 2)[1:-1]
	return np.convolve(keying, edge / edge.sum(), "same")
