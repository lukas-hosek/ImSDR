# SPDX-License-Identifier: MIT
# ImSDR - copyright (c) 2026 Lukas Hosek
"""Checks the recordings that the run leaves behind, then deletes them, as they would fill any disk"""
import json
import time
import wave
from pathlib import Path

import sigmf.validate

BYTES_PER_SAMPLE = {"ci8": 2, "cu8": 2, "ci16_le": 4, "cf32_le": 8}
# So long after the last write, the app is done with a file that it has closed
SETTLING_SECONDS = 3
# The last ones of the baseband recorder stay for the player
KEPT_COUNT = 3
KEPT_BYTES = 1_000_000_000
CADU_BYTES = 1024
CADU_MARKER = bytes.fromhex("1acffc1d")
CADUS_PER_SECOND = 427.25


class Recordings:
	"""In the folders, and in those that the app makes below them"""

	def __init__(self, folders, journal):
		self.folders = folders
		self._journal = journal
		self._kept = []
		self.checked_count = 0
		self.checked_bytes = 0

	def open_ones(self, app):
		"""Those that the app writes to at the moment"""
		paths = [Path(path) for path in app.open_files()]
		return [path for path in paths if path.suffix in (".wav", ".cadu", ".sigmf-data")
			and any(path.is_relative_to(folder) for folder in self.folders) and str(path) not in self._kept_data()]

	def playable(self):
		return list(self._kept)

	def _kept_data(self):
		return {str(path.with_suffix(".sigmf-data")) for path in self._kept}

	def collect(self, app):
		"""Checks what has been finished, and deletes it"""
		in_use = {Path(path) for path in app.open_files()}
		for folder in self.folders:
			for path in [path for suffix in READERS for path in folder.rglob(f"*{suffix}")]:
				if path in self._kept:
					continue
				data = path.with_suffix(".sigmf-data") if path.suffix == ".sigmf-meta" else path
				if in_use & {path, data} or time.time() - max(map(last_write, (path, data))) < SETTLING_SECONDS:
					continue
				self._check(path, data)
				if path.suffix == ".sigmf-meta" and 0 < data.stat().st_size < KEPT_BYTES:
					self._kept.append(path)
				else:
					delete(path)
			self._delete_strays(folder, in_use)
		for path in self._kept[:-KEPT_COUNT]:
			if path.with_suffix(".sigmf-data") not in in_use:
				self._kept.remove(path)
				delete(path)

	def _check(self, path, data):
		try:
			seconds = READERS[path.suffix](path)
		except Exception as error: # whatever a broken file does to its reader
			self._journal.problem("broken recording", f"{path.name}: {error!r}")
			return
		size = data.stat().st_size
		self.checked_count += 1
		self.checked_bytes += size
		self._journal.write(f"  recording {path.name}: {seconds:.1f} s, {size / 1e6:.1f} MB")

	def _delete_strays(self, folder, in_use):
		"""Files that belong to no recording, such as data without its metadata"""
		for path in [path for path in folder.rglob("*") if path.is_file()]:
			known = path.suffix in READERS or (
				path.suffix == ".sigmf-data" and path.with_suffix(".sigmf-meta").exists())
			if known or path in in_use or time.time() - last_write(path) < 10 * SETTLING_SECONDS:
				continue
			self._journal.problem("stray file", path.name)
			path.unlink()


def last_write(path):
	try:
		return path.stat().st_mtime
	except FileNotFoundError:
		return 0


def delete(path):
	for each in {path, path.with_suffix(".sigmf-data") if path.suffix == ".sigmf-meta" else path}:
		each.unlink(missing_ok=True)


def wav_seconds(path):
	with wave.open(str(path)) as file:
		if (file.getnchannels(), file.getsampwidth(), file.getframerate()) != (2, 2, 48_000):
			raise ValueError(f"unexpected format {file.getparams()}")
		frames = file.getnframes()
	in_file = (path.stat().st_size - 80) / 4
	if frames != in_file:
		raise ValueError(f"the header says {frames} frames, the file has {in_file}")
	return frames / 48_000


def sigmf_seconds(path):
	metadata = json.loads(path.read_text())
	sigmf.validate.validate(metadata)
	information = metadata["global"]
	count = path.with_suffix(".sigmf-data").stat().st_size / BYTES_PER_SAMPLE[information["core:datatype"]]
	starts = [capture["core:sample_start"] for capture in metadata["captures"]]
	if count != int(count):
		raise ValueError("a part of a sample at the end")
	if not starts or starts[0] != 0 or starts != sorted(starts) or starts[-1] > count:
		raise ValueError(f"captures begin at {starts}, with {count:.0f} samples")
	return count / information["core:sample_rate"]


def cadu_seconds(path):
	data = path.read_bytes()
	if not data or len(data) % CADU_BYTES:
		raise ValueError(f"{len(data)} bytes aren't whole frames")
	starts = range(0, len(data), CADU_BYTES)
	broken = sum(data[start:start + len(CADU_MARKER)] != CADU_MARKER for start in starts)
	if broken:
		raise ValueError(f"{broken} of {len(starts)} frames begin without the marker")
	return len(starts) / CADUS_PER_SECOND


# How long a recording is, by the suffix of the file that stands for it
READERS = {".wav": wav_seconds, ".cadu": cadu_seconds, ".sigmf-meta": sigmf_seconds}
