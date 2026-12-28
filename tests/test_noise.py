# SPDX-License-Identifier: MIT
# ImSDR - copyright (c) 2026 Lukas Hosek
"""Compares the noise blanker, the spectral filter, the peak filter and the tone squelch with their references, and
checks what each of them promises"""
import numpy as np
import pytest

from .reference import noise, radio
from .signals import modulation

BLOCKS = [100_000, 1000, 7]
AUDIO_RATE = 48_000


def white_noise(count, seed=2):
	"""Complex, with an RMS of 1"""
	random = np.random.default_rng(seed)
	return (random.normal(size=count) + 1j * random.normal(size=count)) / np.sqrt(2)


def db(power):
	return 10 * np.log10(power + 1e-30)


def power(signal):
	return np.mean(np.abs(signal) ** 2)


def delayed(signal, count):
	return np.concatenate([np.zeros(count, signal.dtype), signal])[:len(signal)]


def split(output, clean):
	"""How much of the clean signal the output holds, as a gain, and the power of the rest relative to that part"""
	gain = np.vdot(clean, output) / np.vdot(clean, clean)
	return gain, power(output - gain * clean) / power(gain * clean)


@pytest.mark.parametrize("inverse", [0, 1])
@pytest.mark.parametrize("size", [16, 32, 64, 128, 1024, 2048, 48, 96, 6144])
def test_fft_is_like_numpy(run_dsp, size, inverse):
	samples = white_noise(8 * size).astype(np.complex64)
	result = run_dsp("fft", samples, np.complex64, block=size, inverse=inverse).reshape(-1, size)
	# The inverse one doesn't divide by the size
	transform = lambda pieces: size * np.fft.ifft(pieces, axis=1) if inverse else np.fft.fft(pieces, axis=1)
	expected = transform(samples.reshape(-1, size).astype(complex))
	assert np.abs(result - expected).max() < 1e-6 * np.abs(expected).max()


def ssb_with_pulses(seconds, pulse_count, pulse_amplitude=3.0):
	"""Voice in a 48 kHz channel, with and without short pulses, such as those of an electric fence or a car's
	ignition. They are added at a higher rate and come through the radio's down converter, as in the radio."""
	rate = 250_000
	count = round(seconds * rate)
	voice = modulation.upsample(0.01 * modulation.voice(seconds, AUDIO_RATE), count)
	random = np.random.default_rng(3)
	pulses = np.zeros(count, complex)
	pulses[random.integers(0, count, pulse_count)] = pulse_amplitude * np.exp(2j * np.pi * random.random(pulse_count))
	clean = voice + 0.0005 * white_noise(count, 4)
	convert = lambda signal: radio.down_convert(signal, rate, AUDIO_RATE, 20_000, 24_000, 0).astype(np.complex64)
	return convert(clean), convert(clean + pulses)


def ssb_audio(channel):
	return radio.filter_band(channel, AUDIO_RATE, 300, 300, 2700).real


@pytest.mark.parametrize("block", BLOCKS)
@pytest.mark.parametrize("enabled", [0, 1])
def test_noise_blanker_is_like_the_reference(run_dsp, enabled, block):
	_, channel = ssb_with_pulses(0.5, 50)
	result = run_dsp("blank_noise", channel, np.complex64, rate=AUDIO_RATE, enabled=enabled, block=block)
	assert np.abs(result - noise.blank_noise(channel, AUDIO_RATE, enabled)).max() < 1e-6


def test_noise_blanker_clears_speech_of_pulses(run_dsp):
	clean, dirty = ssb_with_pulses(2, 200)
	reference = delayed(ssb_audio(clean), noise.BLANKER_REACH)
	# After the blanker has followed the signal from silence
	start = AUDIO_RATE // 2

	def signal_to_rest(channel, enabled):
		blanked = run_dsp("blank_noise", channel, np.complex64, rate=AUDIO_RATE, enabled=enabled, block=4800)
		return -db(split(ssb_audio(blanked)[start:], reference[start:])[1])
	assert signal_to_rest(dirty, 1) > signal_to_rest(dirty, 0) + 10
	# A clean signal keeps nearly all of what it had
	assert signal_to_rest(clean, 1) > 35


def test_noise_blanker_leaves_the_keying_of_cw(run_dsp):
	"""A clean CW signal, 40 dB above the noise in 500 Hz: its key-downs rise fast, but aren't pulses"""
	keying = modulation.morse_keying("CQ TEST ", 0.06, 4, AUDIO_RATE)
	signal = (0.01 * (keying + white_noise(len(keying)) * np.sqrt(AUDIO_RATE / 500) * 0.01)).astype(np.complex64)
	result = run_dsp("blank_noise", signal, np.complex64, rate=AUDIO_RATE, enabled=1, block=4800)
	start = AUDIO_RATE // 10
	assert np.array_equal(result[start:], delayed(signal, noise.BLANKER_REACH)[start:])


@pytest.mark.parametrize("block", BLOCKS)
def test_peak_filter_is_like_the_reference(run_dsp, block):
	samples = white_noise(20_000).astype(np.complex64)
	result = run_dsp("peak_filter", samples, np.complex64, rate=AUDIO_RATE, block=block)
	assert np.abs(result - noise.peak_filter(samples, AUDIO_RATE)).max() < 1e-6


def test_peak_filter_lifts_cw_out_of_the_noise(run_dsp):
	"""After the filter of 500 Hz. Both filters are linear, so the signal and the noise go through them on their own."""
	keying = modulation.morse_keying("CQ TEST ", 0.06, 4, AUDIO_RATE).astype(np.complex64)
	background = white_noise(len(keying)).astype(np.complex64)

	def filtered(signal, peak):
		signal = radio.filter_band(signal, AUDIO_RATE, 100, -250, 250).astype(np.complex64)
		return run_dsp("peak_filter", signal, np.complex64, rate=AUDIO_RATE, block=4800) if peak else signal
	start = AUDIO_RATE // 10
	gain = (db(power(filtered(keying, True)[start:]) / power(filtered(background, True)[start:]))
		- db(power(filtered(keying, False)[start:]) / power(filtered(background, False)[start:])))
	# Its noise is that of about 120 Hz instead of 500 Hz
	assert gain > 5.5
	# A key-down keeps the level that was sent, without the overshoot of the steep filter
	assert np.abs(filtered(keying, True)).max() == pytest.approx(1, rel=0.01)


# Notch, noise reduction, and after how many blocks they are turned on
SPECTRAL_CASES = [(1, 0, 0), (0, 1, 0), (1, 2, 0), (1, 1, 5), (0, 0, 0)]


@pytest.mark.parametrize("block", BLOCKS)
@pytest.mark.parametrize("case", SPECTRAL_CASES)
def test_spectral_filter_is_like_the_reference(run_dsp, case, block):
	notch, reduction, on_after = case
	time = np.arange(AUDIO_RATE) / AUDIO_RATE
	samples = (0.01 * modulation.voice(1, AUDIO_RATE) + 0.002 * white_noise(AUDIO_RATE)
		+ 0.02 * np.exp(2j * np.pi * 1500 * time)).astype(np.complex64)
	result = run_dsp("spectral_filter", samples, np.complex64, rate=AUDIO_RATE, notch=notch, reduction=reduction,
		on_after=on_after, block=block)
	expected = noise.spectral_filter(samples, AUDIO_RATE, notch, ["Off", "Low", "High"][reduction],
		on_from=on_after * block)
	assert np.abs(result - expected).max() < 1e-5 * np.abs(expected).max()


def test_spectral_filter_turned_off_only_delays(run_dsp):
	samples = white_noise(AUDIO_RATE).astype(np.complex64)
	result = run_dsp("spectral_filter", samples, np.complex64, rate=AUDIO_RATE, notch=0, reduction=0, on_after=0,
		block=1000)
	assert np.abs(result - delayed(samples, noise.SPECTRAL_SIZE)).max() < 1e-5


def voice_in_noise(seconds, signal_to_noise):
	"""The voice of an SSB channel, and the noise in its band"""
	voice = 0.1 * modulation.voice(seconds, AUDIO_RATE)
	background = radio.filter_band(white_noise(len(voice)), AUDIO_RATE, 300, 300, 2700)
	return voice, background * np.sqrt(power(voice) / power(background)) * 10 ** (-signal_to_noise / 20)


@pytest.mark.parametrize("frequency, amplitude", [(1234, 2), (1234, 0.3), (750, 1), (2000, 0.1)])
def test_notch_takes_away_a_tone_and_leaves_the_voice(run_dsp, frequency, amplitude):
	"""The tone, such as the whistle of a carrier nearby, starts after a second of voice, 25 dB above the noise"""
	seconds = 4
	voice, background = voice_in_noise(seconds, 25)
	voice = voice + background
	time = np.arange(len(voice)) / AUDIO_RATE
	whistle = 0.1 * amplitude * np.exp(2j * np.pi * frequency * time) * (time >= 1)

	def notched(signal):
		return run_dsp("spectral_filter", signal.astype(np.complex64), np.complex64, rate=AUDIO_RATE, notch=1,
			reduction=0, on_after=0, block=4800)
	output = notched(voice + whistle)
	late_voice, late_whistle = delayed(voice, noise.SPECTRAL_SIZE), delayed(whistle, noise.SPECTRAL_SIZE)
	# In every half second, from 0.7 s after the tone began. The harmonics of the voice that pass through the tone's
	# frequency count as the tone, so shorter parts would show them.
	for start in range(round(1.7 * AUDIO_RATE), len(voice) - AUDIO_RATE // 2 + 1, AUDIO_RATE // 2):
		part = slice(start, start + AUDIO_RATE // 2)
		assert db(np.abs(split(output[part], late_whistle[part])[0]) ** 2) < -30
	# The voice keeps its level alone, and with the tone it loses what was at the tone's frequency
	last = slice(len(voice) - 2 * AUDIO_RATE, len(voice))
	alone = notched(voice)
	assert db(np.abs(split(alone[last], late_voice[last])[0]) ** 2) > -0.2
	without_whistle = output[last] - split(output[last], late_whistle[last])[0] * late_whistle[last]
	assert db(np.abs(split(without_whistle, late_voice[last])[0]) ** 2) > -7


def test_notch_works_at_once_when_it_is_turned_on(run_dsp):
	"""It has followed the tone while it was off"""
	time = np.arange(2 * AUDIO_RATE) / AUDIO_RATE
	whistle = 0.1 * np.exp(2j * np.pi * 1234 * time)
	samples = (sum(voice_in_noise(2, 25)) + whistle).astype(np.complex64)
	output = run_dsp("spectral_filter", samples, np.complex64, rate=AUDIO_RATE, notch=1, reduction=0, on_after=10,
		block=4800)
	late_whistle = delayed(whistle, noise.SPECTRAL_SIZE)
	# Turned on after a second, so its output changes 1024 samples later. The gains fade for a few pieces.
	after = round(1.1 * AUDIO_RATE) + noise.SPECTRAL_SIZE
	part = slice(after, after + 9600)
	assert db(np.abs(split(output[part], late_whistle[part])[0]) ** 2) < -30


@pytest.mark.parametrize("strength, lowest_gain", [("Low", 4), ("High", 6)])
@pytest.mark.parametrize("signal_to_noise", [5, 10, 20])
def test_noise_reduction_makes_speech_clearer(run_dsp, strength, lowest_gain, signal_to_noise):
	"""Voice in the noise of an SSB channel. The reference, which the radio follows exactly, gives the same gains to
	the voice and to the noise on their own, which tells how much each of them is weakened."""
	voice, background = voice_in_noise(6, signal_to_noise)
	samples = (voice + background).astype(np.complex64)
	reduction = ["Off", "Low", "High"].index(strength)
	output = run_dsp("spectral_filter", samples, np.complex64, rate=AUDIO_RATE, notch=0, reduction=reduction,
		on_after=0, block=4800)
	expected, voice_out, noise_out = noise.spectral_filter(samples, AUDIO_RATE, False, strength,
		shadows=(voice, background))
	assert np.abs(output - expected).max() < 1e-5 * np.abs(expected).max()
	last = slice(len(voice) - 3 * AUDIO_RATE, len(voice))
	late_voice, late_noise = delayed(voice, noise.SPECTRAL_SIZE), delayed(background, noise.SPECTRAL_SIZE)
	voice_gain = db(power(voice_out[last]) / power(late_voice[last]))
	noise_gain = db(power(noise_out[last]) / power(late_noise[last]))
	assert voice_gain - noise_gain > lowest_gain
	# The voice loses less than the reduction's floor
	assert voice_gain > {"Low": -4, "High": -8}[strength]


def test_noise_reduction_weakens_noise_alone_to_its_floor(run_dsp):
	background = radio.filter_band(white_noise(4 * AUDIO_RATE), AUDIO_RATE, 300, 300, 2700).astype(np.complex64)
	last = slice(2 * AUDIO_RATE, None)
	for strength, floor_db in (("Low", -12), ("High", -20)):
		output = run_dsp("spectral_filter", background, np.complex64, rate=AUDIO_RATE, notch=0,
			reduction=["Off", "Low", "High"].index(strength), on_after=0, block=4800)
		assert db(power(output[last]) / power(background[last])) == pytest.approx(floor_db, abs=1)


def test_spectral_filter_works_again_after_silence(run_dsp):
	"""As when the radio's band was outside the span. The notch and the noise come back within their windows."""
	voice, background = voice_in_noise(6, 10)
	time = np.arange(len(voice)) / AUDIO_RATE
	whistle = 0.1 * np.exp(2j * np.pi * 1234 * time)
	samples = ((voice + background + whistle) * (time >= 1)).astype(np.complex64)
	output = run_dsp("spectral_filter", samples, np.complex64, rate=AUDIO_RATE, notch=1, reduction=1, on_after=0,
		block=4800)
	expected, _, noise_out, whistle_out = noise.spectral_filter(samples, AUDIO_RATE, True, "Low",
		shadows=(voice * (time >= 1), background * (time >= 1), whistle * (time >= 1)))
	assert np.abs(output - expected).max() < 1e-5 * np.abs(expected).max()
	last = slice(4 * AUDIO_RATE, None)
	assert db(power(noise_out[last]) / power(delayed(background, noise.SPECTRAL_SIZE)[last])) < -6
	assert db(power(whistle_out[last]) / power(whistle[last])) < -30


def tone_audio(tone, seconds, voice_level=0.4, start=0.0, end=None):
	"""What the FM demodulator gives for a two-way radio: a CTCSS tone at 10% of the full deviation, under a voice"""
	time = np.arange(round(seconds * AUDIO_RATE)) / AUDIO_RATE
	audio = voice_level * modulation.voice(seconds, AUDIO_RATE).real
	if tone is not None:
		audio += 0.1 * np.sin(2 * np.pi * tone * time) * (time >= start) * (time < (end or seconds))
	return audio.astype(np.float32)


def squelch_by_tone(run_dsp, audio, tone, block=40):
	"""Whether it is open after each block"""
	return run_dsp("tone_squelch", audio, np.uint8, rate=AUDIO_RATE, tone=-1 if tone is None else tone,
		block=block).astype(bool)


@pytest.mark.parametrize("tone", [None, 8, 9])
def test_tone_squelch_is_like_the_reference(run_dsp, tone):
	"""A block of 40 samples gives one sample at its rate"""
	audio = tone_audio(88.5, 2, start=0.5, end=1.5)
	result = squelch_by_tone(run_dsp, audio, tone)
	assert np.array_equal(result, noise.tone_squelch(audio, AUDIO_RATE, tone)[:len(result)])
	# Longer blocks see the same, at their ends
	ends = squelch_by_tone(run_dsp, audio, tone, block=4800)
	assert np.array_equal(ends, result[119::120])


def test_tone_squelch_opens_only_for_its_tone(run_dsp):
	"""Also for the closest tones, 150.0 and 151.4 Hz. It opens once its filters tell the tone from its neighbours:
	within 0.3 s, and 0.5 s for those two. It closes within a third of a second after the tone ends."""
	start, end = 0.5, 1.5
	for index, tone in enumerate(noise.CTCSS_TONES):
		audio = tone_audio(tone, 2, start=start, end=end)
		is_open = squelch_by_tone(run_dsp, audio, index, block=480)
		times = np.flatnonzero(is_open) * 0.01 + 0.01
		assert len(times) > 0, tone
		assert start < times[0] < start + (0.5 if tone in (150.0, 151.4) else 0.3), tone
		assert end < times[-1] < end + 0.35, tone
		assert np.all(is_open[round(times[0] * 100) - 1:round(times[-1] * 100)]), tone
		for neighbour in (index - 1, index + 1):
			if 0 <= neighbour < len(noise.CTCSS_TONES):
				assert not squelch_by_tone(run_dsp, audio, neighbour, block=480).any(), (tone, neighbour)


def test_tone_squelch_without_a_tone_is_open(run_dsp):
	assert squelch_by_tone(run_dsp, tone_audio(None, 1), None).all()
	assert not squelch_by_tone(run_dsp, tone_audio(None, 1), 8).any()
