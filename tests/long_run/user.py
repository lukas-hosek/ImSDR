# SPDX-License-Identifier: MIT
# ImSDR - copyright (c) 2026 Lukas Hosek
"""Somebody who can't leave anything in ImSDR alone"""
import time

from . import controls
from .app import wait_until
from .controls import radio_y

MAX_RADIOS = 6
MAX_BOOKMARKS = 10
# Recordings are stopped when they get this large. A HackRF at 20 MS/s fills the first one in 25 s.
MAX_BASEBAND_BYTES = 1_000_000_000
MAX_AUDIO_BYTES = 200_000_000
# What a click should do is there after this many seconds, or it is a problem
PATIENCE = 4
# A radio with a long recording, or a HackRF that has to stop
LONG_PATIENCE = 12
BROADCAST_BAND = (88.0, 108.0)


class User:
	"""Does one thing at a time, and looks whether it had the effect that it should have"""

	def __init__(self, app, ui, journal, recordings, files, random):
		self._app = app
		self._ui = ui
		self._journal = journal
		self._recordings = recordings
		self._files = files # to play
		self._random = random
		self.source = "hackrf"
		self.radios = [1] # their numbers, in the order of the sidebar
		self._actions = [
			(10, self.play_or_stop),
			(3, self.play_and_stop_quickly),
			(8, self.turn_sdr_dial),
			(6, self.type_sdr_frequency),
			(4, self.drag_span),
			(9, self.turn_radio_dial),
			(6, self.type_radio_frequency),
			(6, self.click_in_spectrum),
			(5, self.drag_in_spectrum),
			(10, self.add_radio),
			(6, self.remove_radio),
			(8, self.change_radio),
			(5, self.change_radio_settings),
			(8, self.record_radio),
			(6, self.record_baseband),
			(8, self.measure_recording),
			(5, self.change_recorder),
			(6, self.use_decoder),
			(5, self.change_gains),
			(5, self.change_rate),
			(6, self.switch_source),
			(2, self.open_refused_file),
			(6, self.use_transport),
			(4, self.change_player),
			(5, self.change_display),
			(3, self.change_converter),
			(4, self.press_offset_lock),
			(4, self.use_bookmarks),
			(6, self.navigate_spectrum),
			(2, self.use_rail),
			(2, self.resize_window),
			(1, self.change_theme),
			(3, self.hover),
			(6, self.listen),
		]

	def act(self):
		"""One random thing"""
		if not self._is_running() and self._random.random() < 0.3:
			self.play_or_stop() # most of the time, there should be something to receive
		else:
			weights, actions = zip(*self._actions)
			self._random.choices(actions, weights)[0]()
		# Sometimes the next one follows at once
		time.sleep(self._random.choice((0, 0.2, 1, 2, 4, 8)))

	# Small things

	def _did(self, name, details=""):
		self._journal.action(name, details)

	def _expect(self, text, condition, seconds=PATIENCE):
		if wait_until(condition, seconds):
			return True
		self._journal.problem("no effect", text, self._ui.picture())
		self.look_around()
		return False

	def _radio_index(self):
		return self._random.randrange(len(self.radios)) if self.radios else None

	def _is_running(self):
		return self._app.running_source() is not None

	def _is_baseband_recording(self):
		return self._ui.is_record_key_on(controls.RECORDER_RECORD_X, controls.RECORDER_Y)

	def _set_open(self, header_y, is_open):
		for _ in range(3):
			if self._ui.is_open(header_y) == is_open:
				return True
			self._ui.click(controls.CHEVRON_X, header_y)
			time.sleep(0.15)
		self._journal.problem("no effect", f"the window at {header_y} doesn't {'un' * is_open}fold", self._ui.picture())
		return False

	def _open_recorder(self):
		self._ui.click(controls.CHEVRON_X, controls.RECORDER_Y)
		time.sleep(0.2)
		return self._ui.recorder_y()

	def _fold_recorder(self):
		for _ in range(3):
			y = self._ui.recorder_y()
			if y > controls.RECORDER_Y - 10:
				return
			self._ui.click(controls.CHEVRON_X, y)
			time.sleep(0.15)

	def look_around(self):
		"""Back to where all windows are folded and nothing is open, and what is there is what this class thinks"""
		self._ui.close_popovers()
		self._ui.close_popovers()
		if self._ui.is_sidebar_folded():
			self._ui.click(*controls.RAIL_UNFOLD)
			time.sleep(0.2)
		self._set_open(controls.SOURCE_Y, False)
		actual = self._app.radios()
		self.radios = [number for number in self.radios if number in actual]
		self.radios += sorted(actual - set(self.radios))
		for index in range(len(self.radios)):
			self._set_open(radio_y(index), False)
		if self._app.decoders():
			self._ui.click(controls.REMOVE_X, radio_y(len(self.radios)))
		self._fold_recorder()

	def set_up(self, radios, source):
		"""After a start, when all is as the session says"""
		self.radios = radios
		self.source = source
		self.look_around()

	def limit_recordings(self):
		"""Ends those that get too large"""
		sizes = {path.suffix: path.stat().st_size for path in self._recordings.open_ones(self._app)}
		if sizes.get(".sigmf-data", 0) > MAX_BASEBAND_BYTES and self._is_baseband_recording():
			self._ui.click(controls.RECORDER_RECORD_X, controls.RECORDER_Y)
		if sizes.get(".wav", 0) > MAX_AUDIO_BYTES:
			self.stop_radio_recordings()

	def stop_radio_recordings(self):
		for index in range(len(self.radios)):
			if self._ui.is_record_key_on(controls.RECORD_X, radio_y(index)):
				self._ui.click(controls.RECORD_X, radio_y(index))

	# The source

	def play_or_stop(self):
		before = self._app.running_source()
		self._did("stop" if before else "play", self.source)
		self._ui.click(*controls.PLAY)
		if before:
			self._expect(f"{before} goes on after Stop", lambda: not self._is_running(), LONG_PATIENCE)
		else:
			self._expect_start()

	def _expect_start(self):
		# A file without a loop may be over before anybody looks
		if self.source == "hackrf":
			self._expect("the HackRF doesn't start", lambda: self._app.running_source() == "hackrf", LONG_PATIENCE)
		elif not wait_until(lambda: self._app.running_source() == "player", PATIENCE):
			self._journal.note("player didn't start", "it may have been at its end")

	def play_and_stop_quickly(self):
		count = self._random.randint(3, 9)
		self._did("play and stop quickly", f"{count} times")
		for _ in range(count):
			self._ui.click(*controls.PLAY)
			time.sleep(self._random.choice((0, 0, 0.1, 0.5)))
		time.sleep(2)

	def switch_source(self):
		if self.source == "hackrf":
			is_cancelled = self._random.random() < 0.15
			file = self._random.choice([*self._files, *self._recordings.playable(), *self._recordings.playable()])
			self._did("open a file", "cancelled" if is_cancelled else file.name)
			self._app.answer_dialog("file", None if is_cancelled else file)
			self._pick_source("player")
			time.sleep(1)
			if is_cancelled:
				return
			self.source = "player"
		else:
			self._did("back to the HackRF")
			if self._random.random() < 0.5:
				self._ui.click(controls.EJECT_X, controls.TRANSPORT_Y)
			else:
				self._pick_source("hackrf")
			time.sleep(0.5)
			self.source = "hackrf"
		self._set_open(controls.SOURCE_Y, False)
		if self._random.random() < 0.8 and not self._is_running():
			self._ui.click(*controls.PLAY)
			self._expect_start()

	def open_refused_file(self):
		"""Nothing may change, whatever the source is and does"""
		self._did("open a file that can't be played")
		self._app.answer_dialog("file", "/refused.ziq")
		self._pick_source("player")
		time.sleep(1)
		self._ui.click(*controls.REFUSED_OK)
		time.sleep(0.2)
		# With the dialog still open, the picture would be as dark as the dial of a file
		if self._ui.has_file() != (self.source == "player"):
			self._journal.problem("no effect", "a refused file changed the source, or its dialog is still open",
				self._ui.picture())

	def _pick_source(self, kind):
		self._ui.click(*controls.SOURCE_LIST)
		time.sleep(0.25)
		self._ui.click(controls.SOURCE_LIST[0], controls.SOURCE_ROWS[kind])

	def change_gains(self):
		if self.source != "hackrf" or not self._set_open(controls.SOURCE_Y, True):
			return
		what = self._random.choice(("LNA", "VGA", "preamp", "DC block", "IQ balancer"))
		self._did("change gains", what)
		y = controls.SOURCE_Y
		if what in ("LNA", "VGA"):
			self._ui.click(self._random.uniform(*controls.SLIDER), y + (28 if what == "LNA" else 56))
		elif what == "preamp":
			self._ui.click(135, y + 85)
		else:
			self._ui.click(143 if what == "DC block" else 231, y + 115)
		if self._ui.is_bias_tee_on():
			self._journal.problem("bias tee", "it is on", self._ui.picture())
			raise RuntimeError("the Bias-T is on")
		self._set_open(controls.SOURCE_Y, False)

	def change_rate(self):
		if self.source != "hackrf" or not self._set_open(controls.SOURCE_Y, True):
			return
		what = self._random.choice(("rate", "rate", "filter", "decimation", "decimation", "ppm"))
		self._did("change rate", what)
		y = controls.SOURCE_Y
		if what == "rate":
			left, right = controls.SLIDER
			self._ui.click(left + (right - left) * self._random.randint(0, 6) / 6, y + 186)
		elif what == "filter":
			# While Auto is on, a click on the slider does nothing
			x = self._random.choice((controls.AUTO_X, self._random.uniform(*controls.SLIDER_WITH_AUTO)))
			self._ui.click(x, y + 245)
		elif what == "decimation":
			self._ui.click(self._random.choice(controls.DECIMATION_X), y + 215)
		self._set_open(controls.SOURCE_Y, False)
		if what == "ppm":
			self._ui.click(320, y)
			time.sleep(0.2)
			self._ui.click(560, y + 83, count=2)
			self._ui.type(f"{self._random.uniform(-20, 20):.1f}")
			self._ui.close_popovers()

	# Tuning

	def _turn(self, offset):
		# The digits from 100 MHz to 1 Hz, mostly the larger ones
		digit = min(10, 2 + int(self._random.expovariate(0.5)))
		if self._random.random() < 0.15:
			self._ui.click(controls.DIGITS[digit] + offset, 21, "right")
			return f"zeros from digit {digit}"
		notches = self._random.choice((-5, -3, -2, -1, 1, 2, 3, 5))
		self._ui.wheel(controls.DIGITS[digit] + offset, 21, notches)
		return f"digit {digit}, {notches} notches"

	def _type_frequency(self, offset, megahertz):
		self._ui.click(controls.DIGITS[6] + offset, 21)
		time.sleep(0.1)
		self._ui.type(f"{megahertz:.6f}")
		return f"{megahertz:.6f} MHz"

	def _any_frequency(self):
		if self._random.random() < 0.7:
			return self._random.uniform(*BROADCAST_BAND)
		return self._random.choice((self._random.uniform(1, 30), self._random.uniform(30, 1000),
			self._random.uniform(1000, 6000), 0.0, 99999.0))

	def turn_sdr_dial(self):
		self._did("turn the SDR's dial", self._turn(0))

	def type_sdr_frequency(self):
		self._did("type the SDR's frequency", self._type_frequency(0, self._any_frequency()))

	def drag_span(self):
		left, top, right, bottom = self._random.choice((controls.SPECTRUM, controls.WATERFALL))
		self._did("drag the span")
		y = self._random.uniform(top, bottom)
		self._ui.drag(self._random.uniform(left, right), y, self._random.uniform(left, right), y, "right")

	def _select_radio(self):
		index = self._radio_index()
		if index is not None:
			self._ui.click(controls.TITLE_X, radio_y(index))
			time.sleep(0.1)
		return index

	def turn_radio_dial(self):
		index = self._select_radio()
		if index is not None:
			self._did("turn a radio's dial",
				f"number {self.radios[index]}, {self._turn(controls.RADIO_DIAL_OFFSET)}")

	def type_radio_frequency(self):
		index = self._select_radio()
		if index is not None:
			# Within a file, or else anywhere, and the SDR follows
			megahertz = self._random.uniform(99.2, 100.8) if self.source == "player" else self._any_frequency()
			self._did("type a radio's frequency",
				f"number {self.radios[index]}, {self._type_frequency(controls.RADIO_DIAL_OFFSET, megahertz)}")

	def click_in_spectrum(self):
		"""Tunes a radio, and the SDR with it if the offset lock is on or the radio doesn't fit"""
		index = self._select_radio()
		if index is not None:
			left, top, right, bottom = self._random.choice((controls.SPECTRUM, controls.WATERFALL))
			self._did("click in the spectrum", f"number {self.radios[index]}")
			self._ui.click(self._random.uniform(left, right), self._random.uniform(top, bottom))

	def drag_in_spectrum(self):
		"""Tunes, and moves a band or one of its edges, selects a radio, or applies a bookmark: whatever is there"""
		left, top, right, bottom = self._random.choice((controls.SPECTRUM, controls.WATERFALL))
		self._did("drag in the spectrum")
		x, y = self._random.uniform(left, right), self._random.uniform(top, bottom)
		self._ui.click(x, y)
		x2 = min(right, max(left, x + self._random.uniform(-300, 300)))
		self._ui.drag(x, y, x2, y)

	# Radios

	def add_radio(self):
		if len(self.radios) >= MAX_RADIOS:
			return
		number = min(set(range(1, MAX_RADIOS + 2)) - set(self.radios))
		self._did("add a radio", f"number {number}")
		self._ui.click(*controls.ADD_DEMODULATOR)
		time.sleep(0.2)
		self._ui.click(*controls.ADD_RADIO_ROW)
		if self._expect(f"radio {number} isn't added", lambda: number in self._app.radios()):
			self.radios.append(number)
			time.sleep(0.2)
			self._set_open(radio_y(len(self.radios) - 1), False)

	def remove_radio(self, index=None):
		index = self._radio_index() if index is None else index
		if index is None:
			return
		number = self.radios[index]
		self._did("remove a radio", f"number {number}")
		self._ui.click(controls.REMOVE_X, radio_y(index))
		if self._expect(f"radio {number} isn't removed", lambda: number not in self._app.radios(), LONG_PATIENCE):
			self.radios.pop(index)

	def change_radio(self):
		index = self._radio_index()
		if index is None or not self._set_open(radio_y(index), True):
			return
		y = radio_y(index)
		changes = []
		for _ in range(self._random.randint(1, 4)):
			what = self._random.choice(("mode", "mode", "filter", "squelch", "volume"))
			if what == "mode":
				what = self._random.choice(list(controls.MODE_X))
				self._ui.click(controls.MODE_X[what], y + 29)
			elif what == "filter":
				self._ui.click(self._random.choice((125, 172, 215, 250)), y + 59)
			elif what == "squelch":
				# Off most of the time, as nothing is recorded behind a closed one
				x = controls.SLIDER[0] if self._random.random() < 0.6 else self._random.uniform(*controls.SLIDER)
				self._ui.click(x, y + 88)
			else:
				self._ui.click(self._random.uniform(*controls.SLIDER), y + 117)
			changes.append(what)
			time.sleep(self._random.choice((0, 0.3, 1)))
		self._did("change a radio", f"number {self.radios[index]}: {', '.join(changes)}")
		self._set_open(y, False)

	def change_radio_settings(self):
		index = self._radio_index()
		if index is None or index >= controls.RADIOS_WITH_FIXED_SETTINGS:
			return
		y = radio_y(index)
		what = self._random.choice(("first row", "second row", "third row", "AGC", "folder", "folder pattern",
			"only when open", "label", "snap", "reset"))
		# The AGC section moves the rows below it, by the mode and whether the AGC is on. Neither can be read from the
		# app while it runs, and bookmarks change them, so they are set first.
		mode, speed = None, None
		if what not in ("first row", "second row", "third row"):
			if not self._set_open(y, True):
				return
			mode = self._random.choice(list(controls.MODE_X))
			self._ui.click(controls.MODE_X[mode], y + 29)
			self._set_open(y, False)
		self._ui.click(controls.SETTINGS_X, y)
		time.sleep(0.25)
		if mode is not None and controls.agc_sliders(mode, True):
			speed = self._random.choice(list(controls.AGC_SPEED_X))
			self._ui.click(controls.AGC_SPEED_X[speed], y + controls.AGC_SPEED)
		below = controls.agc_height(mode, speed != "Off") if mode is not None else 0
		self._did("change a radio's settings", f"number {self.radios[index]}: {what}"
			+ (f", in {mode}" if mode else "") + (f" with the AGC {speed}" if speed else ""))
		if what == "first row":
			self._ui.click(self._random.choice((478, 552, 604)), y + 28)
		elif what == "second row":
			# The list of tones in NFM, otherwise a box
			self._ui.pick_row(478, y + 57, self._random.randint(0, 5))
		elif what == "third row":
			self._ui.click(self._random.choice((478, 535, 580)), y + 85)
		elif what == "AGC":
			sliders = controls.agc_sliders(mode, speed != "Off")
			if sliders:
				row = controls.AGC_FIRST_SLIDER + controls.SETTINGS_PITCH * self._random.randrange(sliders)
				self._ui.click(self._random.uniform(*controls.SETTINGS_SLIDER), y + row)
		elif what == "folder":
			self._pick_folder(671, y + below + 174)
		elif what == "folder pattern":
			self._type_folder(566, y + below + 174)
		elif what == "only when open":
			self._ui.click(478, y + below + 230)
		elif what == "label":
			self._ui.click(566, y + below + 291, count=2)
			self._ui.type(self._random.choice(("news", "two words", "x", "a.b-c")))
		elif what == "snap":
			self._ui.pick_row(566, y + below + 319, self._random.randint(0, 6))
		else:
			self._ui.click(653, y + below + 363)
		self._ui.close_popovers()
		self._ui.close_popovers()

	def _pick_folder(self, x, y):
		self._app.answer_dialog("folder", self._random.choice([None, *self._recordings.folders]))
		self._ui.click(x, y)
		time.sleep(0.5)

	def _type_folder(self, x, y):
		"""A pattern in one of the known folders, without macros that would make ever more folders"""
		folder = self._random.choice(self._recordings.folders).relative_to(self._app.home)
		pattern = self._random.choice(("{year}-{month}", "{year}/{month}/{day}", "{label}", "{mode} {day}"))
		self._ui.replace(x, y, f"~/{folder}/{pattern}")

	# The MetOp AHRPT decoder. It is only there during its action, and its window is then the last one.

	def use_decoder(self):
		y = radio_y(len(self.radios))
		self._did("use the decoder")
		self._ui.click(*controls.ADD_DEMODULATOR)
		time.sleep(0.2)
		self._ui.click(*controls.ADD_DECODER_ROW)
		if not self._expect("the decoder isn't added", lambda: self._app.decoders() == {1}):
			return
		time.sleep(self._random.choice((0.2, 3))) # with its window open, for a while or not
		if not self._set_open(y, False):
			return
		if self._random.random() < 0.8:
			megahertz = 100.0 if self.source == "player" else self._any_frequency()
			offset = controls.DECODER_DIAL_OFFSET
			if self._is_baseband_recording():
				offset += controls.LOCKED_DIAL_SHIFT
			self._journal.write(f"  tuned to {self._type_frequency(offset, megahertz)}")
		if self._random.random() < 0.8:
			self._press_decoder_record(y)
		meanwhile = (self.play_or_stop, self.play_and_stop_quickly, self.type_sdr_frequency, self.record_radio,
			self.record_baseband, self.use_transport, self.navigate_spectrum, self.listen)
		for action in self._random.choices(meanwhile, k=self._random.randint(1, 4)):
			action()
		# Without this, removing it ends the recording. A stop of the source has ended it already.
		if self._ui.is_record_key_on(controls.RECORD_X, y) and self._random.random() < 0.7:
			self._press_decoder_record(y)
		self._remove_decoder()

	def _press_decoder_record(self, y):
		before = self._ui.is_record_key_on(controls.RECORD_X, y)
		self._ui.click(controls.RECORD_X, y)
		self._expect(f"REC of the decoder stays {'on' if before else 'off'}",
			lambda: self._ui.is_record_key_on(controls.RECORD_X, y) != before, LONG_PATIENCE)

	def _remove_decoder(self):
		y = radio_y(len(self.radios))
		# With more radios, the open window brings a scroll bar, and the × is elsewhere
		if len(self.radios) <= 2 and self._random.random() < 0.5 and not self._set_open(y, True):
			return
		self._ui.click(controls.REMOVE_X, y)
		self._expect("the decoder isn't removed", lambda: not self._app.decoders(), LONG_PATIENCE)

	# Recordings

	def record_radio(self):
		index = self._radio_index()
		if index is None:
			return
		y = radio_y(index)
		before = self._ui.is_record_key_on(controls.RECORD_X, y)
		self._did("stop recording a radio" if before else "record a radio", f"number {self.radios[index]}")
		self._ui.click(controls.RECORD_X, y)
		self._expect(f"REC of radio {self.radios[index]} stays {'on' if before else 'off'}",
			lambda: self._ui.is_record_key_on(controls.RECORD_X, y) != before, LONG_PATIENCE)

	def record_baseband(self):
		before = self._is_baseband_recording()
		self._did("stop recording the baseband" if before else "record the baseband")
		self._ui.click(controls.RECORDER_RECORD_X, controls.RECORDER_Y)
		is_changed = lambda: self._is_baseband_recording() != before
		if before:
			self._expect("REC of the recorder stays on", is_changed, LONG_PATIENCE)
		elif not wait_until(is_changed, PATIENCE):
			self._journal.note("baseband REC refused", "the slice may be wider than the span")

	def measure_recording(self):
		"""A recording of which nothing may be missing: it is as long as the time between the two clicks"""
		index = self._radio_index()
		if index is None or not self._is_running() or self._ui.is_record_key_on(controls.RECORD_X, radio_y(index)):
			return
		if self.source == "player":
			return # it may end
		# A closed squelch would leave something out
		self._set_open(radio_y(index), True)
		self._ui.click(controls.SLIDER[0], radio_y(index) + 88)
		self._set_open(radio_y(index), False)
		before = set(self._recordings.open_ones(self._app))
		seconds = self._random.uniform(5, 20)
		self._ui.click(controls.RECORD_X, radio_y(index))
		started = time.monotonic()
		self._did("measure a recording", f"of radio {self.radios[index]}, {seconds:.1f} s")
		time.sleep(1)
		new = [path for path in self._recordings.open_ones(self._app) if path not in before]
		self._wait(seconds - 1)
		self._ui.click(controls.RECORD_X, radio_y(index))
		pressed = time.monotonic() - started
		if len(new) != 1:
			self._journal.problem("no effect", f"REC began {len(new)} files", self._ui.picture())
			return
		if not wait_until(lambda: new[0] not in self._recordings.open_ones(self._app), LONG_PATIENCE):
			self._journal.problem("no effect", f"{new[0].name} isn't finished")
			return
		recorded = (new[0].stat().st_size - 80) / 4 / 48_000
		self._journal.write(f"  {recorded:.2f} s in the file, {pressed:.2f} s between the clicks")
		if abs(recorded - pressed) > 0.5:
			self._journal.problem("wrong length", f"{new[0].name}: {recorded:.2f} s instead of {pressed:.2f} s",
				self._ui.picture())

	def change_recorder(self):
		if self._is_baseband_recording():
			return
		y = self._open_recorder()
		what = self._random.choice(("full", "slice", "slice", "width", "format", "folder", "folder pattern"))
		self._did("change the recorder", what)
		# The rows below the caption have a fixed place at the bottom
		if what == "full":
			self._ui.click(129, y + 30)
		elif what in ("slice", "width"):
			self._ui.click(181, y + 30)
			time.sleep(0.2)
			y = self._ui.recorder_y()
			if what == "width":
				self._ui.click(self._random.choice((128, 171, 205, 239, 273)), y + 59)
		elif what == "format":
			self._ui.pick_row(208, 787, self._random.randint(0, 2))
		elif what == "folder":
			self._pick_folder(309, 815) # on the key with and without a scrollbar beside the window
		else:
			self._type_folder(208, 815)
		self._ui.close_popovers()
		self._fold_recorder()

	# The player

	def use_transport(self):
		if self.source != "player":
			return
		what = self._random.choice(("seek", "seek", "scrub", "to the start", "play", "stop", "bookmark"))
		self._did("transport", what)
		y = controls.TRANSPORT_Y
		if what == "seek":
			self._ui.click(self._random.uniform(*controls.SCRUB_BAR), y)
		elif what == "scrub":
			self._ui.drag(self._random.uniform(*controls.SCRUB_BAR), y, self._random.uniform(*controls.SCRUB_BAR), y)
		elif what == "to the start":
			self._ui.click(controls.TO_START_X, y)
		elif what == "play":
			self._ui.click(controls.TRANSPORT_PLAY_X, y)
			self._expect_start()
		elif what == "stop":
			self._ui.click(controls.TRANSPORT_STOP_X, y)
			self._expect("the player goes on after Stop", lambda: not self._is_running(), LONG_PATIENCE)
		elif self._random.random() < 0.2:
			self._ui.click(1353, y)
			self._ui.type("place")
			self._ui.close_popovers()

	def change_player(self):
		if self.source != "player" or not self._set_open(controls.SOURCE_Y, True):
			return
		what = self._random.choice(("DC block", "IQ balancer", "decimation", "decimation", "loop", "rate"))
		self._did("change the player", what)
		y = controls.SOURCE_Y
		if what == "decimation":
			self._ui.click(self._random.choice(controls.DECIMATION_X), y + 100)
		elif what == "loop":
			self._ui.click(111, y + 129)
		elif what == "rate":
			self._ui.click(controls.PLAYER_SETTINGS_X, y)
			time.sleep(0.2)
			self._ui.click(*controls.PLAYER_RATE)
			self._ui.type(self._random.choice(("2", "2.4", "5")))
			self._ui.close_popovers()
		else:
			self._ui.click(143 if what == "DC block" else 231, y + 70)
		self._set_open(controls.SOURCE_Y, False)

	# The view

	def change_display(self):
		self._ui.click(*controls.DISPLAY)
		time.sleep(0.25)
		what = self._random.choice(("bins", "bins", "window", "averaging", "line rate", "palette", "speed", "frame cap"))
		self._did("change the display", what)
		if what == "bins":
			self._ui.pick_row(1316, 83, self._random.randint(0, 8))
		elif what == "window":
			self._ui.pick_row(1316, 111, self._random.randint(0, 2))
		elif what == "averaging":
			self._ui.click(self._random.choice((1237, 1272, 1301, 1329)), 140)
		elif what == "line rate":
			self._ui.click(self._random.choice((1234, 1268, 1304, 1343)), 170)
		elif what == "palette":
			self._ui.pick_row(1316, 253, self._random.randint(0, 5))
		elif what == "speed":
			self._ui.click(self._random.choice((1234, 1272, 1314, 1357)), 282)
		else:
			self._ui.click(self._random.choice((1233, 1269, 1304, 1350, 1350, 1350)), 366)
		self._ui.close_popovers()

	def change_converter(self):
		if self.source != "hackrf":
			return
		preset = self._random.choice((0, 0, 0, 1, 2, 3, 4, 5))
		self._ui.click(*controls.CONVERTER)
		time.sleep(0.25)
		self._ui.click(600, 83 + 22 * preset)
		if self._random.random() < 0.2:
			time.sleep(0.1)
			self._ui.click(self._random.choice((660, 738, 816)), 283)
			preset = "manual"
		self._did("change the converter", f"{preset}")
		self._ui.close_popovers()

	def press_offset_lock(self):
		# It is greyed out with a file
		if self.source != "hackrf" or self._select_radio() is None:
			return
		x, y = controls.OFFSET_LOCK
		if self._is_baseband_recording():
			x += controls.LOCKED_DIAL_SHIFT
		was_on = self._ui.is_offset_lock_on(x)
		self._did("press the offset lock", "off" if was_on else "on")
		self._ui.click(x, y)
		self._expect("the offset lock doesn't change", lambda: self._ui.is_offset_lock_on(x) != was_on)

	def use_bookmarks(self):
		count = self._app.bookmark_count()
		what = self._random.choice(("add", "apply", "apply", "remove"))
		if what == "add" and count >= MAX_BOOKMARKS or what != "add" and count == 0:
			return
		self._did("bookmark", what)
		if what == "add":
			self._ui.click(*controls.BOOKMARK_ADD)
			time.sleep(0.25)
			self._ui.type(self._random.choice(("", "something")))
			self._expect("the bookmark isn't added", lambda: self._app.bookmark_count() == count + 1)
		else:
			self._ui.click(*controls.BOOKMARK_LIST)
			time.sleep(0.25)
			y = 83 + 22 * self._random.randrange(count)
			self._ui.click(1050 if what == "apply" else 1375, y)
			if what == "remove":
				self._expect("the bookmark isn't removed", lambda: self._app.bookmark_count() == count - 1)
			# A list that was renamed or is marked needs the first click to close
		self._ui.close_popovers()
		self._ui.close_popovers()
		self.radios += sorted(self._app.radios() - set(self.radios)) # applying one can add a radio
		for index in range(len(self.radios)):
			self._set_open(radio_y(index), False)

	def navigate_spectrum(self):
		left, top, right, bottom = self._random.choice((controls.SPECTRUM, controls.WATERFALL))
		what = self._random.choice(("zoom in", "zoom in", "zoom out", "pan", "scroll bar", "splitter", "levels"))
		self._did("spectrum", what)
		x, y = self._random.uniform(left, right), self._random.uniform(top, bottom)
		if what in ("zoom in", "zoom out"):
			self._ui.wheel(x, y, self._random.randint(1, 12) * (1 if what == "zoom in" else -2))
		elif what == "pan":
			self._ui.drag(x, y, self._random.uniform(left, right), y, "middle")
		elif what == "scroll bar":
			y = controls.SCROLL_BAR_Y[self.source]
			self._ui.drag(x, y, self._random.uniform(left, right), y)
		elif what == "splitter":
			# There and back, as the other actions need it where it was
			x, y = controls.SPLITTER[self.source]
			self._ui.drag(x, y, x, y + 200)
			self._ui.drag(x, y + 200, x, y)
		else:
			self._ui.drag(365, 150, 365, self._random.choice((130, 170)))

	def use_rail(self):
		self._did("rail")
		self._ui.click(*controls.SIDEBAR_FOLD)
		time.sleep(0.2)
		x, y = controls.RAIL_FIRST_RADIO
		places = [controls.RAIL_SOURCE, controls.RAIL_RECORDER] + [
			(x, y + controls.RAIL_PITCH * index) for index in range(len(self.radios))]
		for place in self._random.sample(places, min(3, len(places))):
			self._ui.click(*place)
			time.sleep(self._random.choice((0.2, 1)))
			self._ui.click(27, 600) # closes what has flown out
			time.sleep(0.1)
		self._ui.click(*controls.RAIL_UNFOLD)
		time.sleep(0.2)
		if self._ui.is_sidebar_folded():
			self._ui.click(*controls.RAIL_UNFOLD)
			time.sleep(0.2)

	def resize_window(self):
		self._did("resize the window")
		for _ in range(self._random.randint(1, 8)):
			self._ui.resize(self._random.randint(900, 1500), self._random.randint(600, 930))
		self._ui.resize(*controls.WINDOW_SIZE)

	def change_theme(self):
		"""A light one, the dark ones, and back to the first, as the pictures are read by their colours"""
		self._did("change the theme")
		for row in (3, 2, 1, 0):
			self._ui.click(*controls.THEME)
			time.sleep(0.3)
			self._ui.click(*controls.theme_row(row))
			time.sleep(0.5)

	def hover(self):
		self._did("hover")
		for _ in range(self._random.randint(3, 10)):
			self._ui.move(self._random.uniform(5, 1435), self._random.uniform(5, 895))
			time.sleep(self._random.choice((0.1, 0.8)))

	def listen(self):
		seconds = self._random.uniform(5, 40)
		self._did("listen", f"{seconds:.0f} s")
		self._wait(seconds)

	def _wait(self, seconds):
		deadline = time.monotonic() + seconds
		while (left := deadline - time.monotonic()) > 0:
			time.sleep(min(left, 2))
			self.limit_recordings()

	# The same state again and again, in which the use of memory can be compared

	def tidy_up(self):
		"""The HackRF at 8 MS/s with one radio and the default display, stopped"""
		self.look_around()
		if self._is_baseband_recording():
			self._ui.click(controls.RECORDER_RECORD_X, controls.RECORDER_Y)
		self.stop_radio_recordings()
		if self._is_running():
			self._ui.click(*controls.PLAY)
			self._expect("the source goes on after Stop", lambda: not self._is_running(), LONG_PATIENCE)
		while len(self.radios) > 1:
			count = len(self.radios)
			self.remove_radio(count - 1)
			if len(self.radios) == count:
				break
		if self.source == "player":
			self._pick_source("hackrf")
			self.source = "hackrf"
			time.sleep(0.5)
		if self._set_open(controls.SOURCE_Y, True):
			left, right = controls.SLIDER
			self._ui.click(left + (right - left) * 2 / 6, controls.SOURCE_Y + 186)
			self._ui.click(controls.DECIMATION_X[0], controls.SOURCE_Y + 215)
			self._set_open(controls.SOURCE_Y, False)
		self._ui.click(*controls.DISPLAY)
		time.sleep(0.25)
		self._ui.pick_row(1316, 83, 4)
		self._ui.close_popovers()
		self._ui.click(*controls.PLAY)
		self._expect_start()
		time.sleep(5)
		self._ui.click(*controls.PLAY)
		self._expect("the HackRF goes on after Stop", lambda: not self._is_running(), LONG_PATIENCE)
		time.sleep(3)
