# SPDX-License-Identifier: MIT
# ImSDR - copyright (c) 2026 Lukas Hosek
"""Raw samples of an Airspy R2 in memory, through the system's libairspy. Never touches the Bias-T."""
import ctypes
import os
import time

import numpy as np

FOLDER = os.environ.get("AIRSPY_SPURS", "/dev/shm/airspy-spurs") # recordings are large, and belong into memory
ADC_RATES = {12: 24e6, 10: 20e6, 6: 12e6, 2.5: 5e6}
REQUESTS = {12: 24_000_000, 10: 10_000_000, 6: 12_000_000, 2.5: 2_500_000} # with a sample type for real samples
RAW = 5


class Transfer(ctypes.Structure):
	_fields_ = [("device", ctypes.c_void_p), ("context", ctypes.c_void_p), ("samples", ctypes.c_void_p),
		("count", ctypes.c_int), ("lost", ctypes.c_uint64), ("type", ctypes.c_int)]


Callback = ctypes.CFUNCTYPE(ctypes.c_int, ctypes.POINTER(Transfer))


def unpack(data):
	"""8 samples of 12 bits from each 3 words, around 0"""
	a, b, c = data.view("<u4").reshape(-1, 3).T
	samples = np.empty((len(a), 8), np.int16)
	for i, value in enumerate((a >> 20, a >> 8, a << 4 | b >> 28, b >> 16, b >> 4, b << 8 | c >> 24, c >> 12, c)):
		samples[:, i] = value & 0xfff
	return samples.reshape(-1) - 2048


class R2:
	def __init__(self, rate, frequency=100e6, gains=(0, 0, 0), packing=True):
		self.library = ctypes.CDLL("libairspy.so.0")
		self.library.airspy_start_rx.argtypes = [ctypes.c_void_p, Callback, ctypes.c_void_p]
		self.device = ctypes.c_void_p()
		self._check(self.library.airspy_open(ctypes.byref(self.device)))
		self.packing = packing
		self.call("set_sample_type", RAW)
		self.call("set_packing", int(packing))
		self.set_rate(rate)
		self.tune(frequency)
		self.call("set_lna_agc", 0)
		self.call("set_mixer_agc", 0)
		self.set_gains(*gains)

	def __enter__(self):
		return self

	def __exit__(self, *_):
		self.call("close")

	@staticmethod
	def _check(result):
		if result != 0:
			raise RuntimeError(f"libairspy: {result}")

	def call(self, name, *values):
		self._check(getattr(self.library, "airspy_" + name)(self.device, *map(ctypes.c_uint32, values)))

	def set_rate(self, rate):
		"""Also at the same rate, this can bring the clock of the ADC into another state"""
		self.rate = rate
		self.call("set_samplerate", REQUESTS[rate])

	def tune(self, frequency):
		self.call("set_freq", int(frequency))

	def set_gains(self, lna, mixer, vga):
		self.call("set_lna_gain", lna)
		self.call("set_mixer_gain", mixer)
		self.call("set_vga_gain", vga)

	def record(self, seconds, meanwhile=None):
		"""Real samples of 12 bits as int16, without the first transfer. meanwhile(self) runs while it receives."""
		per_sample = 1.5 if self.packing else 2
		size = int(seconds * ADC_RATES[self.rate] * per_sample) // 24576 * 24576
		data = np.empty(size, np.uint8)
		self.received = -1 # bytes
		self.reported = [] # what libairspy says it has lost: (place in the recording, samples)

		def take(transfer):
			transfer = transfer.contents
			if self.received >= 0:
				if transfer.lost:
					self.reported.append((int(self.received / per_sample), transfer.lost))
				count = min(int(transfer.count * per_sample), size - self.received)
				ctypes.memmove(data.ctypes.data + self.received, transfer.samples, count)
				self.received += count
			else:
				self.received = 0
			return 0

		callback = Callback(take)
		self._check(self.library.airspy_start_rx(self.device, callback, None))
		if meanwhile:
			meanwhile(self)
		end = time.monotonic() + seconds + 3
		while self.received < size and time.monotonic() < end:
			time.sleep(0.005)
		self.call("stop_rx")
		assert self.received == size, "samples are missing"
		return unpack(data) if self.packing else data.view("<i2") - 2048


def load(name):
	return np.load(f"{FOLDER}/{name}.npy", mmap_mode="r")


def save(name, samples):
	os.makedirs(FOLDER, exist_ok=True)
	np.save(f"{FOLDER}/{name}.npy", samples)
