# SPDX-License-Identifier: MIT
# ImSDR - copyright (c) 2026 Lukas Hosek
"""What happened during the run"""
import collections
import json
import time


class Journal:
	"""Writes every action and every problem to journal.log as it happens, and counts them"""

	def __init__(self, folder):
		self._folder = folder
		self._file = open(folder / "journal.log", "a", buffering=1)
		self._started = time.monotonic()
		self.actions = collections.Counter()
		self.problems = collections.Counter()
		self.notes = collections.Counter()
		(folder / "problems").mkdir(exist_ok=True)

	def elapsed(self):
		return time.monotonic() - self._started

	def write(self, text):
		seconds = int(self.elapsed())
		stamp = f"{time.strftime('%H:%M:%S')} {seconds // 3600}:{seconds // 60 % 60:02}:{seconds % 60:02}"
		self._file.write(f"{stamp}  {text}\n")

	def action(self, name, details=""):
		self.actions[name] += 1
		self.write(f"{name} {details}".rstrip())

	def note(self, kind, text):
		"""Something worth to count that isn't wrong"""
		self.notes[kind] += 1
		self.write(f"  {kind}: {text}")

	def problem(self, kind, text, picture=None):
		self.problems[kind] += 1
		number = self.problems.total()
		if picture is not None:
			path = self._folder / "problems" / f"{number:04}_{kind.replace(' ', '-')}.png"
			picture.save(path)
			text += f" [{path.name}]"
		self.write(f"  PROBLEM {number}, {kind}: {text}")

	def write_summary(self, **facts):
		summary = {"hours": round(self.elapsed() / 3600, 2), **facts, "problems": dict(self.problems),
			"notes": dict(self.notes), "actions": dict(self.actions.most_common())}
		(self._folder / "summary.json").write_text(json.dumps(summary, indent="\t") + "\n")
		return summary
