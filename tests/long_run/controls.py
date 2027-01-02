# SPDX-License-Identifier: MIT
# ImSDR - copyright (c) 2026 Lukas Hosek
"""Where ImSDR's controls are and what they show, in a window of 1440 x 900 at 1x scale.

All windows of the sidebar are folded, except while something in one of them is used. So everything has a fixed place
that follows from the number of radios. When the layout of the app changes, change the numbers here.
"""
import time

import numpy as np
from PIL import ImageGrab

from .driver import gui

WINDOW_SIZE = (1440, 900)

PLAY = (22, 21)
SOURCE_LIST = (158, 21)
SOURCE_ROWS = {"hackrf": 46, "player": 94} # the Airspy and the RTL-SDR between them aren't used
CONVERTER = (535, 21)
OFFSET_LOCK = (834, 21) # behind the second dial, while a radio with a number of one digit is selected
LOCKED_DIAL_SHIFT = 15 # by the padlock on the SDR's dial, which moves everything behind it
BOOKMARK_ADD = (1358, 21)
BOOKMARK_LIST = (1383, 21)
DISPLAY = (1418, 21)
THEME = (1420, 888)
EMPTY_SPOT = (230, 55) # a click here only closes what is open
SIDEBAR_FOLD = (320, 55)
RAIL_UNFOLD = (27, 61)
RAIL_SOURCE = (27, 94)
RAIL_FIRST_RADIO = (27, 119)
RAIL_PITCH = 25
RAIL_RECORDER = (27, 848)
ADD_DEMODULATOR = (320, 127)
ADD_RADIO_ROW = (400, 137)
ADD_DECODER_ROW = (400, 159)

# The eleven digits of a dial, without the points between them
DIGITS = [322 + 12 * place for place in range(14) if place not in (2, 6, 10)]
RADIO_DIAL_OFFSET = 299
DECODER_DIAL_OFFSET = 323 # that of the MetOp AHRPT decoder, whose name is longer

PANEL_MARGIN_X = 14 # no control reaches into it
CHEVRON_X = 24
TITLE_X = 60
RECORD_X = 258
SETTINGS_X = 298
REMOVE_X = 320
RECORDER_RECORD_X = 302
SOURCE_Y = 91
FIRST_RADIO_Y = 163
RADIO_PITCH = 40
RECORDER_Y = 851 # while it is folded

SLIDER = (110, 318)
SLIDER_WITH_AUTO = (110, 262)
AUTO_X = 302
MODE_X = {"WFM": 41, "NFM": 83, "AM": 121, "USB": 160, "LSB": 202, "CW": 240}
# The settings popover of a radio, from its header. In AM, USB, LSB and CW it has an AGC section after the mode's own
# three rows: Speed, then a slider for each of Hang (not in AM), Decay and Max gain, or only one, Gain, while it is off.
# It moves the rows below it down.
SETTINGS_SLIDER = (474, 677)
AGC_SPEED = 148
AGC_SPEED_X = {"Off": 493, "Slow": 539, "Fast": 587}
AGC_FIRST_SLIDER = 177
SETTINGS_PITCH = 28
# Further down, the popover moves up to fit into the window, by its height
RADIOS_WITH_FIXED_SETTINGS = 5

DECIMATION_X = (122, 156, 191, 226, 264)
PLAYER_SETTINGS_X = 320
PLAYER_RATE = (550, 146) # in the settings popover, while the player's window is unfolded
REFUSED_OK = (904, 503) # in the dialog about a file that can't be played, with a reason of two lines

SPECTRUM = (400, 70, 1400, 270)
WATERFALL = (400, 360, 1400, 780)
SCROLL_BAR_Y = {"hackrf": 327, "player": 310}
SPLITTER = {"hackrf": (889, 335), "player": (889, 318)}

TRANSPORT_Y = 845
TO_START_X, TRANSPORT_PLAY_X, TRANSPORT_STOP_X, EJECT_X = 369, 395, 420, 1410
SCRUB_BAR = (522, 1254)

# 3.3 V on the antenna port, which nothing in this run may ever switch on
BIAS_TEE = (162, 160, 236, 192)

LIST_ROW = 18 # in the lists that drop down from a field
FIRST_LIST_ROW = 25 # below the middle of the field


class Controls:
	def __init__(self, display):
		self._display = display
		self._window = gui.Window(display)
		self._buttons = gui.BUTTONS
		self._wheel = {True: gui.WHEEL_UP, False: gui.WHEEL_DOWN}

	def find_window(self):
		if not self._window.find():
			return False
		self._window.activate()
		return True

	def close_window(self):
		self._window.close()

	def resize(self, width, height):
		self._window.resize(width, height)

	def picture(self):
		x, y, width, height = self._window.geometry()
		return ImageGrab.grab(bbox=(x, y, x + width, y + height), xdisplay=self._display).convert("RGB")

	# Input

	def move(self, x, y):
		self._window.move(round(x), round(y))

	def click(self, x, y, button="left", count=1):
		left, top, right, bottom = BIAS_TEE
		if left <= x <= right and top <= y <= bottom and self.is_open(SOURCE_Y) and not self.has_file():
			raise RuntimeError(f"a click at {x}, {y} could switch the Bias-T on")
		self.move(x, y)
		self._window.click(self._buttons[button], count)
		time.sleep(0.05)

	def wheel(self, x, y, notches):
		self.move(x, y)
		self._window.click(self._wheel[notches > 0], abs(notches))

	def drag(self, x1, y1, x2, y2, button="left"):
		self._window.drag(round(x1), round(y1), round(x2), round(y2), self._buttons[button])

	def type(self, text):
		"""Into the field that was clicked, and ends with Enter"""
		names = {" ": "space", ".": "period", "-": "minus", "/": "slash", "~": "shift+grave",
			"{": "shift+bracketleft", "}": "shift+bracketright"}
		for letter in text:
			self._window.key(names.get(letter, f"shift+{letter.lower()}" if letter.isupper() else letter))
		self._window.key("Return")

	def replace(self, x, y, text):
		"""All of the text in the field at x, y"""
		self.click(x, y)
		self._window.key("ctrl+a")
		self.type(text)

	def pick_row(self, x, y, row):
		"""In the list of the field at x, y"""
		self.click(x, y)
		time.sleep(0.2)
		self.click(x, y + FIRST_LIST_ROW + LIST_ROW * row)
		time.sleep(0.1)

	def close_popovers(self):
		self.click(*EMPTY_SPOT)
		time.sleep(0.1)

	# What the picture tells

	def is_sidebar_folded(self):
		"""Whether the rail's key is there, which would otherwise be an empty spot"""
		x, y = RAIL_UNFOLD
		return bool(np.asarray(self.picture().crop((x - 4, y - 4, x + 5, y + 5))).max() > 110)

	def has_file(self):
		"""Whether the player is the source: then the SDR's dial is greyed out, and not only muted as by a lock"""
		return bool(np.asarray(self.picture().crop((350, 10, 485, 32))).max() < 125)

	def is_open(self, header_y):
		"""Whether the window with its header there is unfolded: its panel goes on where otherwise a gap is"""
		return brightness(self.picture(), (PANEL_MARGIN_X, header_y + 20)) > 60

	def recorder_y(self):
		"""The header of the recorder, whose window grows upwards"""
		picture = self.picture()
		y = 860
		while y > 400 and brightness(picture, (PANEL_MARGIN_X, y)) > 60:
			y -= 1
		return y + 15

	def is_record_key_on(self, x, header_y):
		"""Its dot is red"""
		pixels = np.asarray(self.picture().crop((x - 22, header_y - 7, x - 4, header_y + 8))).astype(int)
		return bool(((pixels[..., 0] > 140) & (pixels[..., 1] < 110) & (pixels[..., 2] < 120)).any())

	def is_bias_tee_on(self):
		"""While the window of the HackRF is open: the key's text is blue"""
		return self._has_blue((172, 168, 228, 184))

	def is_offset_lock_on(self, x):
		"""Its padlock is blue"""
		return self._has_blue((x - 5, 14, x + 6, 28))

	def _has_blue(self, area):
		pixels = np.asarray(self.picture().crop(area)).astype(int)
		return bool((pixels[..., 2] - pixels[..., 0] > 80).any())


def brightness(picture, position):
	return sum(picture.getpixel(position))


def agc_sliders(mode, is_on):
	"""How many sliders the AGC section has"""
	if mode in ("WFM", "NFM"):
		return 0
	if not is_on:
		return 1
	return 2 if mode == "AM" else 3


def agc_height(mode, is_on):
	"""How far the AGC section moves the rows below it"""
	sliders = agc_sliders(mode, is_on)
	return 64 + SETTINGS_PITCH * sliders if sliders else 0


def radio_y(index):
	return FIRST_RADIO_Y + RADIO_PITCH * index


def theme_row(index):
	"""In the list of the theme key: Navy, Crimson, hax0r, Frost, Bone, Daylight"""
	return 1330, 692 + 31 * index


def amber(picture, area):
	"""Where the picture has the colour of a warning, as a mask"""
	pixels = np.asarray(picture.crop(area)).astype(int)
	red, green, blue = pixels[..., 0], pixels[..., 1], pixels[..., 2]
	return (red > 150) & (green > 90) & (green < red - 25) & (blue < green - 40)
