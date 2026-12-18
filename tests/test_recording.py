# SPDX-License-Identifier: MIT
# ImSDR - copyright (c) 2026 Lukas Hosek
"""Recordings stay readable when the program is killed or the disk is full, see tests/tools/RecordTool.cpp"""
import json
import os
import shutil
import struct
import subprocess
import time
import wave

import numpy as np
import pytest

from .conftest import tool

KILL_AFTER = 2.5  # seconds of recording


def record_command(folder, file_format, rate, seconds, fast=0, segment=0):
	return [*tool("imsdr_record_tool"), "record", f"folder={folder}", f"format={file_format}", f"rate={rate}",
		f"seconds={seconds}", f"fast={fast}", f"segment={segment}"]


def expected_samples(global_indices):
	"""The tool's signal: sample g holds g in its two 16-bit halves"""
	g = np.asarray(global_indices, np.int64)
	halves = [g & 0xFFFF, (g >> 16) & 0xFFFF]
	return np.stack([half.astype(np.uint16).view(np.int16) for half in halves], axis=1)


def check_sigmf(folder):
	"""Every sample in the data file is the one that its capture says. Returns how many there are"""
	metadata = json.loads((folder / "record.sigmf-meta").read_text())
	assert metadata["global"]["core:datatype"] == "ci16_le"
	assert not (folder / "record.sigmf-meta.part").exists()
	samples = np.fromfile(folder / "record.sigmf-data", np.int16)
	# Cut off in the middle of a sample, which a reader leaves out
	samples = samples[:len(samples) // 2 * 2].reshape(-1, 2)
	captures = metadata["captures"]
	starts = [capture["core:sample_start"] for capture in captures]
	assert starts == sorted(starts) and starts[0] == 0
	# The last capture may begin after the last sample that reached the disk
	ends = starts[1:] + [max(len(samples), starts[-1])]
	global_indices = np.concatenate([np.arange(capture["core:global_index"], capture["core:global_index"] + end - start)
		for capture, start, end in zip(captures, starts, ends)])
	assert np.array_equal(samples, expected_samples(global_indices[:len(samples)]))
	return len(samples)


def check_wav(path):
	"""The header describes whole frames that are all in the file, and they are the signal. Returns how many frames
	the header has, and how many the file"""
	data = path.read_bytes()
	assert struct.unpack_from("<4s4x4s4sI", data) == (b"RIFF", b"WAVE", b"JUNK", 28)
	riff_size, = struct.unpack_from("<I", data, 4)
	data_tag, data_size = struct.unpack_from("<4sI", data, 72)
	assert data_tag == b"data" and riff_size == 72 + data_size
	assert data_size % 4 == 0 and 80 + data_size <= len(data)
	with wave.open(str(path)) as file:
		assert (file.getnchannels(), file.getsampwidth(), file.getframerate()) == (2, 2, 48_000)
		frames = np.frombuffer(file.readframes(file.getnframes()), np.int16).reshape(-1, 2)
	assert np.array_equal(frames, expected_samples(np.arange(len(frames))))
	return len(frames), (len(data) - 80) // 4


def record_and_kill(command):
	process = subprocess.Popen(command, stdout=subprocess.PIPE, text=True)
	try:
		line = process.stdout.readline()
		assert line.startswith("file "), line
		time.sleep(KILL_AFTER)
	finally:
		process.kill()
		process.wait()


def test_killed_sigmf_recording_stays_readable(tmp_path):
	rate = 2_000_000
	record_and_kill(record_command(tmp_path, "sigmf", rate, 600, segment=500_000))
	# Only what was still in the buffer is missing
	assert check_sigmf(tmp_path) > (KILL_AFTER - 1) * rate


def test_killed_wav_recording_stays_readable(tmp_path):
	record_and_kill(record_command(tmp_path, "wav", 48_000, 600))
	frames, frames_in_file = check_wav(tmp_path / "record.wav")
	# The header is brought up to date every second
	assert frames_in_file - 2 * 48_000 <= frames <= frames_in_file
	assert frames > (KILL_AFTER - 2) * 48_000


def record_on_full_disk(folder, file_format, rate, segment):
	"""Records onto a disk of 1 MB: a tmpfs in a namespace of its own, which needs no root. Returns what the tool
	printed, and a copy of the recording's folder"""
	if shutil.which("unshare") is None:
		pytest.skip("needs unshare")
	(folder / "disk").mkdir()
	script = ('folder=$1; shift; mount -t tmpfs -o size=1M none "$folder/disk" || exit 77; "$@"; status=$?; '
		'cp -r "$folder/disk/rec" "$folder/out"; exit $status')
	command = ["unshare", "--user", "--map-root-user", "--mount", "sh", "-c", script, "sh", str(folder),
		*record_command(folder / "disk" / "rec", file_format, rate, 10, fast=1, segment=segment)]
	result = subprocess.run(command, capture_output=True, text=True, timeout=120)
	if result.returncode == 77 or result.stderr.startswith("unshare:"):
		pytest.skip(f"can't mount a tmpfs: {result.stderr.strip()}")
	assert result.returncode == 0, result.stderr
	return result.stdout, folder / "out"


def test_full_disk_stops_a_sigmf_recording(tmp_path):
	output, folder = record_on_full_disk(tmp_path, "sigmf", 2_000_000, 100_000)
	assert output.splitlines()[-1].startswith("end Failed ") and output.rstrip().endswith(" Disk full, stopped")
	assert 0 < check_sigmf(folder) * 4 <= 1 << 20


def test_full_disk_stops_a_wav_recording(tmp_path):
	output, folder = record_on_full_disk(tmp_path, "wav", 48_000, 0)
	assert output.splitlines()[-1].startswith("end Failed ") and output.rstrip().endswith(" Disk full, stopped")
	frames, frames_in_file = check_wav(folder / "record.wav")
	# The header was finished after the disk was full
	assert 0 < frames == frames_in_file


@pytest.mark.skipif(not os.environ.get("IMSDR_LARGE_TESTS"), reason="writes 4.4 GB; set IMSDR_LARGE_TESTS=1")
def test_wav_beyond_4_gb_becomes_rf64(tmp_path):
	result = subprocess.run(record_command(tmp_path, "wav", 48_000, 4.4e9 / 4 / 48_000, fast=1), capture_output=True,
		text=True, timeout=3600)
	assert result.returncode == 0, result.stderr
	path = tmp_path / "record.wav"
	size = path.stat().st_size
	with open(path, "rb") as file:
		header = file.read(80)
	assert struct.unpack_from("<4sI4s4sI", header) == (b"RF64", 0xFFFFFFFF, b"WAVE", b"ds64", 28)
	riff_size, data_size, frame_count, table_length = struct.unpack_from("<QQQI", header, 20)
	assert (riff_size, data_size, frame_count, table_length) == (size - 8, size - 80, (size - 80) // 4, 0)
	assert struct.unpack_from("<4sI", header, 72) == (b"data", 0xFFFFFFFF)
	assert frame_count > 2**32 // 4
	with open(path, "rb") as file:
		file.seek(80 + (frame_count - 1000) * 4)
		last = np.frombuffer(file.read(), np.int16).reshape(-1, 2)
	assert np.array_equal(last, expected_samples(np.arange(frame_count - 1000, frame_count)))
