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
import sigmf.validate

from .conftest import tool
from .signals import band
from .signals import sigmf as recording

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


def test_full_disk_stops_a_cadu_recording(tmp_path):
	output, folder = record_on_full_disk(tmp_path, "cadu", 109_376, 0)
	assert output.splitlines()[-1].startswith("end Failed ") and output.rstrip().endswith(" Disk full, stopped")
	data = (folder / "record.cadu").read_bytes()
	# Only whole frames
	assert 0 < len(data) <= 1 << 20 and len(data) % 1024 == 0
	assert np.array_equal(np.frombuffer(data, np.int16).reshape(-1, 2), expected_samples(np.arange(len(data) // 4)))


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


def copy_through_player(source, folder, file_format="native", decimation=1, slice_width=0, center=0):
	"""Plays a recording and records what the player plays, see Copy() in the tool. Returns the copy's metadata and
	the bytes of its samples"""
	command = [*tool("imsdr_record_tool"), "copy", f"file={source}", f"folder={folder}", f"format={file_format}",
		f"decimation={decimation}", f"slice={slice_width}", f"center={center}"]
	result = subprocess.run(command, capture_output=True, text=True, timeout=60)
	assert result.returncode == 0, result.stderr
	metadata = json.loads((folder / "copy.sigmf-meta").read_text())
	# As other programs expect it. Raises an exception with what is wrong.
	sigmf.validate.validate(metadata)
	return metadata, (folder / "copy.sigmf-data").read_bytes()


def write_source(folder, data_type, sample_count=250_000, rate=1_000_000):
	"""Noise that uses the whole range of the data type, with its spectrum above the centre only"""
	random = np.random.default_rng(7)
	t = np.arange(sample_count) / rate
	noise = 0.2 * (random.standard_normal(sample_count) + 1j * random.standard_normal(sample_count))
	samples = noise + 0.3 * np.exp(2j * np.pi * 60_000 * t)
	return recording.write(folder / "source", samples, data_type, rate, 433.92e6, time="2025-10-26T00:30:00.250000Z")


@pytest.mark.parametrize("data_type", recording.DATA_TYPES)
def test_copy_is_identical(tmp_path, data_type):
	source = write_source(tmp_path, data_type)
	metadata, data = copy_through_player(source, tmp_path / "out")
	assert data == source.with_suffix(".sigmf-data").read_bytes()
	assert metadata["global"]["core:datatype"] == data_type
	assert metadata["global"]["core:sample_rate"] == 1_000_000
	assert "source.sigmf-meta" in metadata["global"]["core:description"]
	capture, = metadata["captures"]
	assert capture["core:sample_start"] == 0 and capture["core:frequency"] == 433.92e6
	assert capture["core:datetime"] == "2025-10-26T00:30:00.250000Z"


@pytest.mark.parametrize("data_type, extension", [
	("ci8", "cs8"), ("cu8", "cu8"), ("ci16_le", "cs16"), ("cf32_le", "f32")])
def test_copy_of_a_raw_file_is_identical(tmp_path, data_type, extension):
	"""The name of the file, as SatDump writes it, becomes metadata that every program reads"""
	samples = write_source(tmp_path, data_type).with_suffix(".sigmf-data")
	source = samples.rename(tmp_path / f"2026-04-18_08-42-10-250_1000000SPS_433920000Hz.{extension}")
	metadata, data = copy_through_player(source, tmp_path / "out")
	assert data == source.read_bytes()
	assert metadata["global"]["core:datatype"] == data_type
	assert metadata["global"]["core:sample_rate"] == 1_000_000
	assert source.name in metadata["global"]["core:description"]
	capture, = metadata["captures"]
	assert capture["core:sample_start"] == 0 and capture["core:frequency"] == 433.92e6
	assert capture["core:datetime"] == "2026-04-18T08:42:10.250000Z"


@pytest.mark.parametrize("data_type", ["ci8", "cu8"])
def test_copy_in_another_format(tmp_path, data_type):
	source = write_source(tmp_path, data_type)
	samples, _ = recording.read(source)
	for file_format, expected_type, full_scale in (("ci16", "ci16_le", 2**14 / 2**15), ("cf32", "cf32_le", 1)):
		folder = tmp_path / file_format
		metadata, _ = copy_through_player(source, folder, file_format)
		assert metadata["global"]["core:datatype"] == expected_type
		copied, _ = recording.read(folder / "copy.sigmf-meta")
		assert len(copied) == len(samples)
		# Both can hold 8-bit samples exactly
		assert np.max(np.abs(copied - samples * full_scale)) < 1e-6


def test_copy_with_decimation(tmp_path):
	"""The same signal at the same frequency, with a quarter of the rate"""
	source = write_source(tmp_path, "ci8")
	metadata, data = copy_through_player(source, tmp_path / "out", decimation=4)
	assert metadata["global"]["core:datatype"] == "ci16_le"
	assert metadata["global"]["core:sample_rate"] == 250_000
	assert metadata["global"]["core:description"].endswith("; decimated by 4")
	assert metadata["captures"][0]["core:frequency"] == 433.92e6
	assert len(data) / 4 == pytest.approx(250_000 / 4, abs=100)
	samples = recording.from_bytes(data, "ci16_le")[1000:-1000]
	spectrum = np.abs(np.fft.fft(samples * np.hanning(len(samples)))) / (len(samples) / 2)
	frequencies = np.fft.fftfreq(len(samples), 1 / 250_000)
	assert frequencies[np.argmax(spectrum)] == pytest.approx(60_000, abs=5)
	# At half the scale, which leaves room for the filter's overshoot
	assert np.max(spectrum) == pytest.approx(0.15, rel=0.05)


@pytest.fixture(scope="module")
def band_samples():
	# The CW signal's text needs 6 s, but the beginning is enough here
	return band.generate(6)[:2 * band.SAMPLE_RATE]


def spectrum_around(meta_path, center, width):
	"""The power in each kHz around a frequency, in dB"""
	samples, metadata = recording.read(meta_path)
	rate = metadata["global"]["core:sample_rate"]
	bin_count = round(rate / 1000)
	window = np.hanning(bin_count + 1)[:-1]
	# The tones have whole periods in each ms, so the pieces mustn't begin at the same place of them
	pieces = np.lib.stride_tricks.sliding_window_view(samples, bin_count)[::round(0.37 * bin_count)]
	power = np.mean(np.abs(np.fft.fft(pieces * window, axis=1) / np.sum(window)) ** 2, axis=0)
	frequencies = metadata["captures"][0]["core:frequency"] + np.fft.fftfreq(bin_count, 1 / rate)
	order = np.argsort(frequencies)
	is_inside = np.abs(frequencies[order] - center) <= width / 2
	return 10 * np.log10(power[order][is_inside])


# The fourth touches the end of the span. The last ones have the strong station in their middle and at their edge, and
# their rate isn't that of the span halved a few times.
@pytest.mark.parametrize("rate, width, center", [(2_000_000, 500_000, 100_250_000), (2_000_000, 1_000_000, 99_900_000),
	(2_000_000, 2_000_000, 100_000_000), (2_000_000, 500_000, 99_250_000), (2_000_000, 500_000, 99_400_000),
	(2_400_000, 1_000_000, 99_300_000), (3_000_000, 2_000_000, 100_000_000), (10_000_000, 8_000_000, 100_000_000)])
def test_slice_holds_the_same_signals(tmp_path, band_samples, rate, width, center):
	# At another rate it is another band, with the signals elsewhere
	original_path = recording.write(tmp_path / "band", band_samples, "ci8", rate, band.CENTER_FREQUENCY)
	metadata, data = copy_through_player(original_path, tmp_path, slice_width=width, center=center)
	assert metadata["global"]["core:datatype"] == "ci16_le"
	assert metadata["global"]["core:sample_rate"] == width
	assert metadata["global"]["core:description"].endswith(f"; cut out of a span of {rate / 1e6:g} MHz")
	capture, = metadata["captures"]
	assert capture["core:frequency"] == center
	assert len(data) / 4 == pytest.approx(len(band_samples) * width / rate, abs=5)
	# The inner 90% hold everything at the same frequency and level, and nothing else. 1.0 is half of the scale.
	original = spectrum_around(original_path, center, 0.88 * width)
	copied = spectrum_around(tmp_path / "copy.sigmf-meta", center, 0.88 * width)
	assert np.max(np.abs(copied - original - 20 * np.log10(0.5))) < 0.3
