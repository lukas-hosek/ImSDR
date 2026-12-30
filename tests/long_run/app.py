# SPDX-License-Identifier: MIT
# ImSDR - copyright (c) 2026 Lukas Hosek
"""Starts and stops ImSDR, and tells from outside what it does: from its threads, open files and memory"""
import json
import os
import resource
import shutil
import signal
import subprocess
import time
from pathlib import Path

# Plays the part of the system's file dialog, which SDL runs as a program. Without an answer, the user cancels.
ZENITY = """#!/bin/sh
case "$*" in
	--version) echo 4.0.1; exit;;
	*--directory*) answer=folder;;
	*) answer=file;;
esac
[ -s "{folder}/$answer" ] || exit 1
cat "{folder}/$answer"
"""


class App:
	def __init__(self, binary, folder, display):
		"""Everything that it writes is below the folder"""
		self._display = display
		self.log_path = folder / "app.log"
		self.home = folder / "home"
		self.config = folder / "config" / "imsdr"
		self._dialog = folder / "dialog"
		for path in (self.home, self.config, self._dialog, folder / "bin"):
			path.mkdir(parents=True, exist_ok=True)
		# A copy, so that the build folder can be used meanwhile
		self._binary = folder / "bin" / "imsdr"
		shutil.copy2(binary, self._binary)
		zenity = folder / "bin" / "zenity"
		zenity.write_text(ZENITY.format(folder=self._dialog))
		zenity.chmod(0o755)
		self._process = None
		self._log_position = 0

	def answer_dialog(self, kind, path):
		"""What the user picks from now on in a dialog for a "file" or "folder", or None for Cancel"""
		(self._dialog / kind).write_text(f"{path}\n" if path else "")

	def start(self, *arguments):
		environment = {**os.environ, "DISPLAY": self._display, "HOME": str(self.home),
			"XDG_CONFIG_HOME": str(self.config.parent), "PATH": f"{self._binary.parent}:{os.environ['PATH']}",
			"SDL_AUDIO_DRIVER": "dummy", "SDL_VIDEO_DRIVER": "x11", "SDL_FILE_DIALOG_DRIVER": "zenity",
			"SDL_VIDEO_X11_SCALING_FACTOR": "1"}
		with open(self.log_path, "a") as log:
			self._process = subprocess.Popen([str(self._binary), *arguments], cwd=self.home, env=environment,
				stdout=log, stderr=subprocess.STDOUT, start_new_session=True,
				# For the backtrace of a crash
				preexec_fn=lambda: resource.setrlimit(resource.RLIMIT_CORE, (resource.RLIM_INFINITY,) * 2))

	@property
	def pid(self):
		return self._process.pid

	def exit_code(self):
		"""None while it runs"""
		return self._process.poll()

	def wait_for_exit(self, seconds):
		try:
			return self._process.wait(timeout=seconds)
		except subprocess.TimeoutExpired:
			return None

	def abort(self):
		"""Ends one that hangs, with a core dump that shows where"""
		self._process.send_signal(signal.SIGABRT)
		self._process.wait(timeout=60)

	def kill(self):
		self._process.kill()
		self._process.wait(timeout=60)

	def new_log_lines(self):
		with open(self.log_path) as log:
			log.seek(self._log_position)
			lines = log.read().splitlines()
			self._log_position = log.tell()
		return lines

	def threads(self):
		names = []
		for task in Path(f"/proc/{self.pid}/task").iterdir():
			try:
				names.append((task / "comm").read_text().strip())
			except OSError:
				pass # it has just ended
		return names

	def running_source(self):
		"""Which source delivers samples: "hackrf", "player" or None"""
		threads = self.threads()
		return "hackrf" if "hackrf usb" in threads else "player" if "player" in threads else None

	def radios(self):
		"""The numbers of the radios that exist"""
		return self._demodulators("radio")

	def decoders(self):
		"""The numbers of the MetOp AHRPT decoders that exist"""
		return self._demodulators("ahrpt")

	def _demodulators(self, thread):
		names = (name.split() for name in self.threads())
		return {int(words[1]) for words in names if len(words) == 2 and words[0] == thread and words[1].isdigit()}

	def open_files(self):
		paths = []
		for descriptor in Path(f"/proc/{self.pid}/fd").iterdir():
			try:
				paths.append(os.readlink(descriptor))
			except OSError:
				pass
		return paths

	def session(self):
		return json.loads((self.config / "session.json").read_text())

	def saved_radios(self):
		"""The numbers of those in the session, in the order of the sidebar"""
		demodulators = self.session()["receiver"]["demodulators"]
		return [each["number"] for each in demodulators if each["type"] == "radio"]

	def bookmark_count(self):
		path = self.config / "bookmarks.json"
		return len(json.loads(path.read_text())["signals"]) if path.exists() else 0

	def usage(self):
		"""Memory in MB, how many threads and files, and the CPU time in seconds"""
		status = dict(line.split(":", 1) for line in Path(f"/proc/{self.pid}/status").read_text().splitlines())
		times = Path(f"/proc/{self.pid}/stat").read_text().rsplit(")", 1)[1].split()
		return {
			"anonymous_mb": int(status["RssAnon"].split()[0]) / 1024,
			"resident_mb": int(status["VmRSS"].split()[0]) / 1024,
			"gpu_mb": self._gpu_memory(),
			"threads": int(status["Threads"]),
			"files": len(self.open_files()),
			"cpu_s": (int(times[11]) + int(times[12])) / os.sysconf("SC_CLK_TCK"),
		}

	def _gpu_memory(self):
		"""0 if it isn't known, as without NVIDIA's driver"""
		try:
			reply = subprocess.run(["nvidia-smi", "--query-compute-apps=pid,used_memory",
				"--format=csv,noheader,nounits"], capture_output=True, text=True, timeout=10)
		except (OSError, subprocess.TimeoutExpired):
			return 0
		for line in reply.stdout.splitlines():
			pid, used = line.split(",")
			if int(pid) == self.pid:
				return int(used)
		return 0


def wait_until(condition, seconds):
	deadline = time.monotonic() + seconds
	while time.monotonic() < deadline:
		if condition():
			return True
		time.sleep(0.03)
	return bool(condition())
