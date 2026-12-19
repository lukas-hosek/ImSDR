# SPDX-License-Identifier: MIT
# ImSDR - copyright (c) 2026 Lukas Hosek
"""What a zero-IF receiver does to its signals, as its paths for I and Q differ a little"""
from dataclasses import dataclass

import numpy as np


@dataclass(frozen=True)
class Imbalance:
	"""How Q differs from I"""
	gain_db: float = 0
	phase_degrees: float = 0
	delay: float = 0 # in seconds

	def responses(self, frequency):
		"""What is left of the signal at this offset from the centre, and what is added to it of the conjugated signal
		from the other side"""
		gain = 10 ** (self.gain_db / 20) * np.exp(-2j * np.pi * np.asarray(frequency) * self.delay)
		phase = np.radians(self.phase_degrees)
		return (1 + gain * np.exp(1j * phase)) / 2, (1 - gain * np.exp(-1j * phase)) / 2

	def apply(self, samples, sample_rate):
		signal, image = self.responses(np.fft.fftfreq(len(samples), 1 / sample_rate))
		return np.fft.ifft(signal * np.fft.fft(samples) + image * np.fft.fft(np.conj(samples)))

	def line(self, frequency):
		"""What a balancer should find at this offset"""
		return self.responses(frequency)[1] / np.conj(self.responses(-np.asarray(frequency))[0])
