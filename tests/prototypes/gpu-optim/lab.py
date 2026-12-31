# SPDX-License-Identifier: MIT
# ImSDR - copyright (c) 2026 Lukas Hosek
"""Describes ways to calculate a line of the spectrum to the lab (Lab.cpp), and compares their results with numpy"""
import pathlib
import re
import subprocess
import tempfile

import numpy as np

HERE = pathlib.Path(__file__).parent
ROOT = HERE.parents[2]
BUILD = ROOT / "build" / "gpu-optim"
# Those of the app before the optimization
APP_SHADERS = HERE / "shaders"
RING = 1 << 21
WORK = 1 << 20
RATE = 20e6


def compile_shader(path, **defines):
	name = "-".join([path.stem, *(f"{key}{value}" for key, value in defines.items())])
	output = BUILD / f"{name}.spv"
	subprocess.run(["glslc", "--target-env=vulkan1.3", "-O", "-I", str(HERE / "shaders"),
		*(f"-D{key}={value}" for key, value in defines.items()), str(path), "-o", str(output)], check=True)
	return output


def blackman_harris(size):
	angle = 2 * np.pi * np.arange(size) / size
	return sum((-1) ** term * factor * np.cos(term * angle)
		for term, factor in enumerate([0.35875, 0.48829, 0.14128, 0.01168]))


def window_table(size, entries):
	values = blackman_harris(entries)
	return np.stack([values, np.roll(values, -1) - values], axis=1).astype(np.float32)


def two_levels(size):
	fine = np.exp(-2j * np.pi * np.arange(512) / size)
	coarse = np.exp(-2j * np.pi * np.arange(512) * 512 / size)
	return np.concatenate([fine, coarse]).astype(np.complex64)


def roots(size, count=None):
	return np.exp(-2j * np.pi * np.arange(count or size) / size).astype(np.complex64)


class Line:
	"""count transforms of one size, 75% overlapping, whose powers are added up in the buffer sum"""

	def __init__(self, size, count=None, hop=None, parts=1):
		"""parts: the sums are in so many parts, one after another in the buffer"""
		self.parts = parts
		self.size = size
		self.hop = hop or size // 4
		self.count = count or max((1 << 18) // self.hop, 1)
		random = np.random.default_rng(1)
		self.samples = ((random.normal(size=RING) + 1j * random.normal(size=RING)) / 4).astype(np.complex64)
		self.window = blackman_harris(size).astype(np.float32)
		self.commands = []
		self.pipelines = {}
		self.folder = tempfile.TemporaryDirectory()
		self.buffer("ring", self.samples)
		self.buffer("window", self.window)
		self.buffer("sum", bytes=size * 4 * parts)

	@property
	def signal_time(self):
		"""The milliseconds of signal at 20 MS/s that the transforms advance by"""
		return self.count * self.hop / RATE * 1e3

	def buffer(self, name, content=None, bytes=0):
		path = ""
		if content is not None:
			path = f"{self.folder.name}/{name}"
			content.tofile(path)
			bytes = max(bytes, content.nbytes)
		self.commands.append(f"buffer {name} {bytes} {path}")

	def run_pass(self, shader, groups, constants, specialization=(), subgroup=0, bindings=(), name=None, wait=True,
			**defines):
		key = (shader, tuple(specialization), subgroup, tuple(defines.items()))
		if key not in self.pipelines:
			self.pipelines[key] = name or f"{pathlib.Path(shader).stem}{len(self.pipelines)}"
			spirv = compile_shader(pathlib.Path(shader), **defines)
			self.commands.append(
				f"pipeline {self.pipelines[key]} {spirv} {subgroup} {' '.join(map(str, specialization))}")
		groups = (tuple(groups) + (1, 1))[:3]
		words = [value if isinstance(value, str) else f"u{value}" if isinstance(value, int) else f"f{value!r}"
			for value in constants]
		self.commands.append(" ".join(["pass" if wait else "beside", self.pipelines[key], *map(str, groups), *words,
			*("=" + binding for binding in bindings)]))

	def run(self, milliseconds=300, counters=False, check=True, each=True):
		"""Returns the median time in ms, all of the lab's output, and the largest error as test_spectrum.py has it"""
		result = f"{self.folder.name}/result"
		commands = [*self.commands, f"run {milliseconds} {int(counters)} {int(each)}",
			f"dump sum {self.size * 4 * self.parts} {result}"]
		done = subprocess.run([BUILD / "lab"], input="\n".join(commands) + "\n", text=True, capture_output=True)
		if done.returncode:
			raise RuntimeError(done.stderr + done.stdout)
		time = float(re.search(r"^time total (\S+)", done.stdout, re.M)[1])
		sums = np.fromfile(result, np.float32).reshape(self.parts, -1).sum(axis=0)
		error = self.error(sums) if check else float("nan")
		return time, done.stdout, error

	def error(self, power):
		expected = np.zeros(self.size)
		window = blackman_harris(self.size)
		for index in range(self.count):
			samples = self.samples[np.arange(self.size) + index * self.hop & RING - 1].astype(complex)
			expected += np.abs(np.fft.fft(samples * window)) ** 2
		return np.abs(np.sqrt(power) - np.sqrt(expected)).max() / np.sqrt(expected.mean())


def report(title, line, **options):
	time, text, error = line.run(**options)
	passes = [float(value) for value in re.findall(r"^time (?!total)\S+ (\S+)", text, re.M)]
	print(f"{title:44} {time:8.3f} ms {time / line.signal_time * 100:6.1f} %   error {error:.1e}   "
		+ " ".join(f"{value:.2f}" for value in passes), flush=True)
	return time, text


def compare(lines, rounds=5, milliseconds=120):
	"""Runs them in turns, as the speed of the GPU drifts. Prints the median of each and its range over the rounds."""
	times = {title: [] for title in lines}
	errors = {}
	for turn in range(rounds):
		for title, line in lines.items():
			time, _, error = line.run(milliseconds, check=turn == 0, each=False)
			times[title].append(time)
			errors.setdefault(title, error)
	medians = {title: float(np.median(values)) for title, values in times.items()}
	for title, line in lines.items():
		print(f"{title:52} {medians[title]:7.3f} ms ({min(times[title]):.3f} to {max(times[title]):.3f}) "
			f"{medians[title] / line.signal_time * 100:6.1f} %   error {errors[title]:.1e}", flush=True)
	return medians


def app(line, fft=APP_SHADERS / "Fft.comp", batch=None):
	"""What the app did before the optimization"""
	line.buffer("twiddles", roots(line.size))
	line.buffer("work0", bytes=WORK * 8)
	line.buffer("work1", bytes=WORK * 8)
	batch = batch or min(line.count, WORK // line.size)
	for first in range(0, line.count, batch):
		app_batch(line, fft, first, min(batch, line.count - first))
	return line


def app_batch(line, fft, first, count):
	source, target, other = "@ring", "@work0", "@work1"
	length = 1
	max_radix = 16
	while length < line.size:
		radix = min(max_radix, line.size // length)
		values = dict(specialization=(radix, int(length == 1)))
		line.run_pass(fft, [(count * (line.size // radix) + 63) // 64], [source, target, "@twiddles", "@window",
			line.size, length, first * line.hop, line.hop, RING - 1, line.size, 1.0], **values)
		source, target, other = target, other, target
		length *= radix
	line.run_pass(APP_SHADERS / "AddPower.comp", [(line.size + 63) // 64], [source, "@sum", line.size, count,
		int(first == 0)])
