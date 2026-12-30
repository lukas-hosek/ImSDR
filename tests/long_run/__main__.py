# SPDX-License-Identifier: MIT
# ImSDR - copyright (c) 2026 Lukas Hosek
"""Uses ImSDR for hours and finds out whether it survives.

	.venv/bin/python -m tests.long_run --hours 8

A random user clicks through the app: starts, stops and switches the source, tunes it, adds, changes and removes
radios and a decoder, records, plays the recordings back. The real HackRF receives. The app runs in a nested X server,
so the computer stays usable, but no other program can have the HackRF meanwhile.

For most of the time it is one process, whose memory is compared in the same state again and again. In the last part it
is also closed and started again, whatever it is doing. Everything lands in build/long-run/<time>: journal.log with each
action and problem, pictures of the problems, samples.csv with the use of memory, and summary.json. Its comparisons also
tell how much of the heap is freed memory that glibc keeps. It ends with 1 if there was a problem.
"""
import argparse
import csv
import os
import random
import shutil
import signal
import sys
import time
import traceback
from pathlib import Path

import numpy as np

from .app import App, wait_until
from .controls import Controls, amber
from .driver import gui
from .heap import measure_heap
from .journal import Journal
from .recordings import Recordings
from .user import User

ROOT = Path(__file__).resolve().parents[2]
START_PATIENCE = 20
# The app finishes its recordings first
QUIT_PATIENCE = 60
SAMPLE_SECONDS = 30
COLLECT_SECONDS = 10
# The share of the time between two comparisons of the memory, and the least it may be, as they take a while
COMPARISON_SHARE = 1 / 24
MIN_COMPARISON_SECONDS = 3 * 60
# The share of the time in which the app is also restarted
RESTARTING_SHARE = 1 / 8
RESTART_SECONDS = 3 * 60
# Memory is never given back to the last byte, and the first comparisons are still warming up
WARM_UP_COMPARISONS = 3
ALLOWED_GROWTH_MB = 20
MAX_PROBLEMS = 300
MIN_FREE_BYTES = 50_000_000_000
AHRPT_FRAMES = 3000 # 7 s


class LongRun:
	def __init__(self, arguments, folder, display):
		self._folder = folder
		self._seconds = arguments.hours * 3600
		self._random = random.Random(arguments.seed)
		self._journal = Journal(folder)
		self._app = App(arguments.binary, folder, display)
		self._ui = Controls(display)
		recording_folders = [self._app.home / "ImSDR" / "Recordings", self._app.home / "ImSDR" / "Baseband",
			self._app.home / "Other recordings"]
		for path in recording_folders:
			path.mkdir(parents=True, exist_ok=True)
		self._recordings = Recordings(recording_folders, self._journal)
		self._user = User(self._app, self._ui, self._journal, self._recordings, write_files(folder), self._random)
		self._last_loss = None
		self._start_count = 0
		self._comparisons = []
		self._samples = csv.writer(open(folder / "samples.csv", "w", buffering=1))
		self._has_sample_header = False
		self._journal.write(f"seed {arguments.seed}, {arguments.hours} hours, PID {os.getpid()}")

	def run(self):
		self._start()
		next_sample = next_collection = 0
		next_comparison = 60
		restarting_from = self._seconds * (1 - RESTARTING_SHARE)
		next_restart = restarting_from
		while (now := self._journal.elapsed()) < self._seconds and self._journal.problems.total() < MAX_PROBLEMS:
			try:
				self._user.act()
				self._check_health()
				if now >= next_collection:
					next_collection = now + COLLECT_SECONDS
					self._user.limit_recordings()
					self._recordings.collect(self._app)
					if shutil.disk_usage(self._folder).free < MIN_FREE_BYTES:
						raise RuntimeError("the disk is nearly full")
				if now >= next_sample:
					next_sample = now + SAMPLE_SECONDS
					self._write_sample("busy")
				if now >= next_restart:
					next_restart = now + RESTART_SECONDS
					self._restart()
				elif now >= next_comparison and now < restarting_from:
					next_comparison = now + max(MIN_COMPARISON_SECONDS, self._seconds * COMPARISON_SHARE)
					self._compare_memory()
			except (Exception, SystemExit) as error: # the driver ends with SystemExit
				if self._app.exit_code() is not None:
					self._handle_crash()
				else:
					self._handle_error(error)
		self.stop()

	def close(self):
		if self._app.exit_code() is None:
			self._app.kill()

	def report(self):
		growth = self._memory_growth()
		if growth > ALLOWED_GROWTH_MB:
			self._journal.problem("memory", f"grew by {growth:.0f} MB in the same state")
		return self._journal.write_summary(
			starts=self._start_count,
			recordings={"checked": self._recordings.checked_count,
				"gigabytes": round(self._recordings.checked_bytes / 1e9, 1)},
			memory_growth_mb=round(growth, 1),
			memory_in_the_same_state=self._comparisons,
		)

	def _start(self, *arguments):
		self._app.start(*arguments)
		self._start_count += 1
		if not wait_until(self._ui.find_window, START_PATIENCE):
			raise RuntimeError("no window")
		time.sleep(1.5)
		session = self._app.session() if (self._app.config / "session.json").exists() else None
		if session is None:
			self._user.set_up([1], "hackrf")
			return
		self._user.set_up(self._app.saved_radios(), session["receiver"]["activeSource"])

	def stop(self):
		"""As the user closes the window, also during a recording"""
		self._ui.close_window()
		code = self._app.wait_for_exit(QUIT_PATIENCE)
		if code is None:
			self._journal.problem("hang", "it doesn't quit", self._ui.picture())
			self._app.abort()
		elif code != 0:
			self._journal.problem("crash", f"it quit with {code}")
		self._check_log()

	def _restart(self):
		radios = self._app.radios()
		self._journal.action("restart")
		self.stop()
		saved = set(self._app.saved_radios())
		if saved != radios:
			self._journal.problem("session", f"radios {sorted(radios)} were saved as {sorted(saved)}")
		# Every mistake in the use of Vulkan would be in the log, which has to stay empty
		self._start(*(["--vulkan-validation"] if self._start_count % 2 else []))
		if self._app.radios() != saved:
			self._journal.problem("session", f"radios {sorted(saved)} came back as {sorted(self._app.radios())}")

	def _check_health(self):
		if self._app.exit_code() is not None:
			self._handle_crash()
			return
		self._check_log()
		picture = self._ui.picture()
		self._check_losses(picture)
		# The headers of the sidebar, and what the status bar says about the source
		for area in ((88, 80, 332, 866), (5, 881, 180, 898)):
			if amber(picture, area).sum() > 12:
				self._journal.problem("warning", "something in the app is amber", picture)
				time.sleep(5)
				break

	def _check_log(self):
		for line in self._app.new_log_lines():
			self._journal.problem("log", line)

	def _check_losses(self, picture):
		"""Buffer and Dropped in the status bar are amber once samples are lost, and the tooltip tells where"""
		area = (180, 881, 900, 898)
		mask = amber(picture, area)
		if not mask.any():
			self._last_loss = None
			return
		# Dropped is the last word of the two, and its number the only thing that changes there
		columns = mask.any(axis=0).nonzero()[0]
		gaps = [right for left, right in zip(columns, columns[1:]) if right - left > 15]
		start = gaps[-1] if gaps else columns[0]
		shape = mask[:, start:columns[-1] + 1].tobytes()
		if shape == self._last_loss:
			return
		self._last_loss = shape
		self._ui.move(area[0] + start + 5, 889)
		time.sleep(0.4)
		self._journal.problem("lost samples", self._user.source, self._ui.picture())

	def _write_sample(self, state):
		usage = self._app.usage()
		row = {"hours": round(self._journal.elapsed() / 3600, 4), "state": state, "start": self._start_count,
			"source": self._app.running_source() or "", "radios": len(self._user.radios), **usage}
		if not self._has_sample_header:
			self._samples.writerow(row)
			self._has_sample_header = True
		self._samples.writerow(round(value, 1) if isinstance(value, float) and key != "hours" else value
			for key, value in row.items())
		return usage

	def _compare_memory(self):
		self._journal.action("compare the memory")
		self._user.tidy_up()
		self._check_health()
		usage = self._write_sample("tidy")
		self._comparisons.append({"hours": round(self._journal.elapsed() / 3600, 2),
			**{key: round(value, 1) for key, value in (usage | (measure_heap(self._app.pid) or {})).items()
				if key != "cpu_s"}})
		self._journal.write(f"  {self._comparisons[-1]}")

	def _memory_growth(self):
		"""MB between the averages of the first and the last third of the comparisons"""
		values = [each["anonymous_mb"] + each["gpu_mb"] for each in self._comparisons[WARM_UP_COMPARISONS:]]
		third = len(values) // 3
		return sum(values[-third:]) / third - sum(values[:third]) / third if third else 0

	def _handle_crash(self):
		self._journal.problem("crash", f"exit code {self._app.exit_code()}; see coredumpctl for PID {self._app.pid}")
		self._check_log()
		self._start()

	def _handle_error(self, error):
		self._journal.write(traceback.format_exc())
		try:
			picture = self._ui.picture()
		except (Exception, SystemExit):
			picture = None
		self._journal.problem("error", repr(error), picture)
		if "Bias-T is on" in str(error) or "disk" in str(error):
			raise error
		self._user.look_around()


def write_files(folder):
	"""Recordings to play: a band with one signal of every kind, in each sample format, and once without metadata, and
	a signal for the decoder"""
	from ..signals import band, metop_ahrpt, sigmf

	paths = []
	for data_type, seconds in (("ci8", 20), ("cu8", 5), ("ci16_le", 10), ("cf32_le", 10)):
		path = folder / "files" / f"band_{data_type}"
		path.parent.mkdir(exist_ok=True)
		paths.append(Path(band.write(path, data_type, seconds)))
	# Short enough for one line in the player's window
	raw = folder / "files" / f"band_{band.SAMPLE_RATE}SPS_{band.CENTER_FREQUENCY}Hz.cs8"
	raw.hardlink_to(paths[0].with_suffix(".sigmf-data"))
	sent = metop_ahrpt.transmit(AHRPT_FRAMES, np.random.default_rng(1))
	ahrpt = sigmf.write(folder / "files" / "ahrpt", sent.x, "ci8", round(sent.rate), band.CENTER_FREQUENCY)
	return [*paths, raw, Path(ahrpt)]


def stop_on_signal(number, frame):
	raise KeyboardInterrupt


def main():
	parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
	parser.add_argument("--hours", type=float, default=8)
	parser.add_argument("--seed", type=int, default=random.randrange(1_000_000), help="repeats the same actions")
	parser.add_argument("--binary", type=Path, default=ROOT / "build" / "imsdr")
	parser.add_argument("--folder", type=Path, default=ROOT / "build" / "long-run" / time.strftime("%Y-%m-%d_%H%M"))
	arguments = parser.parse_args()
	signal.signal(signal.SIGTERM, stop_on_signal)
	arguments.folder.mkdir(parents=True)
	display, display_server = gui.start_nested_display(arguments.folder / "xephyr.log", "ImSDR long run")
	long_run = None
	try:
		long_run = LongRun(arguments, arguments.folder, display)
		try:
			long_run.run()
		except KeyboardInterrupt:
			print("interrupted")
			long_run.stop()
		summary = long_run.report()
	finally:
		gui.stop_nested_display(display_server)
		if long_run is not None:
			long_run.close()
	print(f"{arguments.folder}: {summary['hours']} hours, {sum(summary['actions'].values())} actions, "
		f"{sum(summary['problems'].values())} problems")
	sys.exit(1 if summary["problems"] else 0)


if __name__ == "__main__":
	main()
