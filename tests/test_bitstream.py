# SPDX-License-Identifier: MIT
# ImSDR - copyright (c) 2026 Lukas Hosek
"""Compares the routines of src/bitstream/ with their reference, bit by bit"""
import numpy as np
import pytest

from .reference import bitstream

CODES = {"plain": bitstream.PLAIN, "ahrpt": bitstream.AHRPT}
MOST = 511  # bitstream::SoftBits::kMost
# Field, first root, step of the roots, check bytes, dual basis: that of CCSDS, and the usual one of DVB
REED_SOLOMON = {"ccsds": (0x187, 112, 11, 32, True), "dvb": (0x11D, 0, 1, 16, False)}


def code_arguments(code):
	return {"first": code.first, "second": code.second, "places": "|".join(f"{a},{b}" for a, b in code.places)}


@pytest.mark.parametrize("count", [8, 64, 8192, 8200])
@pytest.mark.parametrize("state", [0, 29])
def test_encoder(run_dsp, count, state):
	bits = np.random.default_rng(count).integers(0, 2, count, np.uint8)
	result = run_dsp("encode_convolutional", np.packbits(bits), np.uint8, state=state,
		**code_arguments(bitstream.PLAIN))
	assert np.array_equal(np.unpackbits(result).reshape(2, -1), bitstream.encode(bits, state))


@pytest.mark.parametrize("name", CODES)
def test_depuncturing(run_dsp, name):
	code = CODES[name]
	received = np.random.default_rng(1).integers(-MOST, MOST + 1, 200 * code.sent_bits, np.int16)
	for shift in range(len(code.places)):
		for count in (1, 100, 101, 102):
			result = run_dsp("depuncture", received, np.int16, shift=shift, count=count, **code_arguments(code))
			assert np.array_equal(result.reshape(2, -1), bitstream.depuncture(received, shift, count, code))


def soft_bits(bits, state, code, noise, rng):
	"""What is received of bits, whose number is a multiple of the puncturing's period. noise: compared with a level of
	128."""
	sent = 1.0 - 2 * bitstream.puncture(*bitstream.encode(bits, state), code)
	received = np.clip(np.round(128 * (sent + noise * rng.standard_normal(sent.size))), -MOST, MOST).astype(np.int16)
	received[received == 0] = 1  # 0 is only for what wasn't sent
	return bitstream.depuncture(received, 0, bits.size, code)


def decode(run_dsp, soft, start, end, known=None):
	"""Bits and metric, the same as those of the reference"""
	count = soft.shape[1]
	known = np.full(count, -1, np.int16) if known is None else known.astype(np.int16)
	result = run_dsp("decode_viterbi", np.vstack([soft, known]).astype(np.int16), np.uint8, count=count, start=start,
		end=end, **code_arguments(bitstream.PLAIN))
	bits, metric = np.unpackbits(result[:-8])[:count], result[-8:].view(np.int64)[0]
	expected = np.empty(count, np.uint8)
	expected_metric = bitstream.viterbi(*soft, start, end, expected, known.astype(np.int8))
	assert np.array_equal(bits, expected)
	assert metric == expected_metric
	return bits


def last_state(bits):
	return int(np.packbits(np.r_[0, 0, bits[-6:]].astype(np.uint8))[0])


@pytest.mark.parametrize("name", CODES)
@pytest.mark.parametrize("noise", [0, 0.4, 0.6, 1.0, 3.0])
def test_viterbi(run_dsp, name, noise):
	"""From no errors to hardly any signal, with known and unknown states at both ends"""
	rng = np.random.default_rng(3)
	bits = rng.integers(0, 2, 8193, np.uint8)
	soft = soft_bits(bits, 29, CODES[name], noise, rng)
	for start, end in ((29, last_state(bits)), (-1, last_state(bits)), (29, -1), (-1, -1)):
		result = decode(run_dsp, soft, start, end)
		if noise == 0:
			first = 0 if start >= 0 else 6
			assert np.array_equal(result[first:-6 or None], bits[first:-6 or None])


@pytest.mark.parametrize("count", [1, 5, 6, 7, 31, 32, 33, 100])
def test_viterbi_of_short_stretches(run_dsp, count):
	rng = np.random.default_rng(count)
	soft = rng.integers(-MOST, MOST + 1, (2, count), np.int16)
	for start, end in ((0, -1), (63, -1), (-1, 17), (-1, -1)):
		decode(run_dsp, soft, start, end)


def test_viterbi_with_the_strongest_signal(run_dsp):
	"""The metrics come as close to their limits as they can"""
	rng = np.random.default_rng(5)
	soft = MOST * rng.choice(np.array([-1, 1], np.int16), (2, 5000))
	decode(run_dsp, soft, 0, -1)
	bits = rng.integers(0, 2, 5000, np.uint8)
	soft = MOST * (1 - 2 * np.array(bitstream.encode(bits, 5)).astype(np.int16))
	assert np.array_equal(decode(run_dsp, soft, 5, last_state(bits)), bits)


@pytest.mark.parametrize("name", CODES)
def test_viterbi_with_known_bits(run_dsp, name):
	"""Every fourth byte is certain, as when one of four codewords was corrected. The others get better too."""
	rng = np.random.default_rng(6)
	bits = rng.integers(0, 2, 8184, np.uint8)
	soft = soft_bits(bits, 0, CODES[name], 0.65 if name == "ahrpt" else 1.0, rng)
	known = np.where(np.arange(bits.size) // 8 % 4 == 1, bits.astype(int), -1)
	with_them = decode(run_dsp, soft, 0, -1, known)
	without = decode(run_dsp, soft, 0, -1)
	assert np.array_equal(with_them[known >= 0], bits[known >= 0])
	others = known < 0
	assert (with_them != bits)[others].sum() < 0.9 * (without != bits)[others].sum()
	# Certain bits also win against a signal that contradicts them
	soft = MOST * (1 - 2 * np.array(bitstream.encode(bits)).astype(np.int16))
	wrong = np.where(np.arange(bits.size) % 97 == 0, 1 - bits.astype(int), -1)
	result = decode(run_dsp, soft, 0, -1, wrong)
	assert np.array_equal(result[wrong >= 0], wrong[wrong >= 0])


def make_codewords(name, count, rng):
	polynomial, first_root, step, checks, dual = REED_SOLOMON[name]
	rs = bitstream.CCSDS if dual else bitstream.make_rs(polynomial, first_root, step, checks)
	words = rng.integers(0, 256, (count, 255), np.uint8)
	for word in words:
		bitstream.rs_encode(word, rs)
	return rs, words


def correct(run_dsp, name, words, erased):
	polynomial, first_root, step, checks, dual = REED_SOLOMON[name]
	result = run_dsp("correct_reed_solomon", np.hstack([words, erased]).astype(np.uint8), np.uint8,
		polynomial=polynomial, first_root=first_root, root_step=step, checks=checks, dual=int(dual))
	result = result.reshape(-1, 256)
	return result[:, :255], result[:, 255].view(np.int8)


@pytest.mark.parametrize("name", REED_SOLOMON)
def test_reed_solomon(run_dsp, name):
	"""Every number of errors with every number of erasures, up to a few more than the code can correct"""
	rng = np.random.default_rng(7)
	checks = REED_SOLOMON[name][3]
	cases = [(errors, erasures) for errors in range(checks // 2 + 3) for erasures in range(checks + 2)
		if 2 * errors + erasures < checks + 6]
	rs, sent = make_codewords(name, len(cases), rng)
	received, erased = sent.copy(), np.zeros_like(sent)
	for word, flags, (errors, erasures) in zip(received, erased, cases):
		places = rng.permutation(255)
		word[places[:errors]] ^= rng.integers(1, 256, errors, np.uint8)
		erasures = places[errors:errors + erasures]
		flags[erasures] = 1
		word[erasures] = rng.integers(0, 256, erasures.size)  # it may be right by chance
	result, corrected = correct(run_dsp, name, received, erased)
	for i, (errors, erasures) in enumerate(cases):
		expected = received[i].copy()
		assert corrected[i] == bitstream.rs_correct(expected, np.flatnonzero(erased[i]), rs)
		assert np.array_equal(result[i], expected)
		if 2 * errors + erasures <= checks:
			assert np.array_equal(result[i], sent[i])


@pytest.mark.parametrize("name", REED_SOLOMON)
def test_reed_solomon_refuses_noise(run_dsp, name):
	"""And then changes nothing"""
	rng = np.random.default_rng(8)
	noise = rng.integers(0, 256, (2000, 255), np.uint8)
	result, corrected = correct(run_dsp, name, noise, np.zeros_like(noise))
	if name == "ccsds":  # the other code has fewer check bytes, so now and then it finds a codeword
		assert (corrected == -1).all()
	assert np.array_equal(result[corrected < 0], noise[corrected < 0])


def receive_frames(cadus, noise, rng, code=bitstream.AHRPT):
	"""The soft bits of each frame with those of the marker after it. The first one begins at a period of the
	puncturing."""
	bits = np.unpackbits(bitstream.randomize(cadus).ravel())
	bits = np.r_[bits, bitstream.ASM, np.zeros(-(bits.size + 32) % len(code.places), np.uint8)]
	soft = soft_bits(bits, 0, code, noise, rng)
	size = 8 * cadus.shape[1]
	return np.array([soft[:, k * size:(k + 1) * size + 32] for k in range(len(cadus))])


def solve(run_dsp, soft, missing=None, codewords=4, code=bitstream.AHRPT):
	"""The good frames, None for the others, after a comparison of everything with the reference"""
	size = 4 + 255 * codewords
	missing = np.zeros((len(soft), 2), int) if missing is None else np.asarray(missing)
	data = np.hstack([soft.reshape(len(soft), -1), missing]).astype(np.int16)
	result = run_dsp("decode_ccsds_frames", data, np.uint8, codewords=codewords, **code_arguments(code))
	result = result.reshape(len(soft), 4 * (3 + codewords) + size)
	numbers = result[:, :-size].copy().view(np.int32)
	frames = []
	for own, (first, count), row, frame in zip(soft.astype(int), missing, numbers, result[:, -size:]):
		erased = np.zeros(size, bool)
		erased[first:first + count] = True
		expected = bitstream.solve_frame(own, erased, codewords, code)
		assert (row[0] == 1) == (expected.data is not None)
		assert list(row[1:-2]) == list(expected.corrected)
		assert (row[-2], row[-1]) == (expected.wrong, expected.received)
		if expected.data is not None:
			assert np.array_equal(frame, expected.data)
		frames.append(frame if row[0] else None)
	return frames


def noise_for(es_n0):
	"""Of each soft bit, for a level of 1"""
	return 10 ** (-es_n0 / 20)


@pytest.mark.parametrize("es_n0, least", [(3, 0), (3.8, 0), (4, 0), (4.2, 0.4), (4.5, 0.9), (5, 1), (8, 1)])
def test_frames(run_dsp, es_n0, least):
	"""least: the share that has to arrive. The code gives up between 4.5 and 4 dB."""
	rng = np.random.default_rng(int(10 * es_n0))
	sent = bitstream.make_cadus(60, rng)
	frames = solve(run_dsp, receive_frames(sent, noise_for(es_n0), rng))
	good = [frame is not None for frame in frames]
	assert np.mean(good) >= least
	assert all(np.array_equal(frame, own) for frame, own in zip(frames, sent) if frame is not None)


@pytest.mark.parametrize("codewords, code, es_n0", [(1, "ahrpt", 5), (4, "plain", 2), (5, "plain", 2), (8, "ahrpt", 5)])
def test_frames_of_other_formats(run_dsp, codewords, code, es_n0):
	"""LRPT has four codewords and no puncturing"""
	rng = np.random.default_rng(codewords)
	sent = bitstream.make_cadus(20, rng, codewords)
	frames = solve(run_dsp, receive_frames(sent, noise_for(es_n0), rng, CODES[code]), None, codewords, CODES[code])
	assert np.mean([frame is not None and np.array_equal(frame, own) for frame, own in zip(frames, sent)]) > 0.9


def test_frames_with_missing_bytes(run_dsp):
	"""Up to 24 in each codeword may be missing. Beyond that, no frame counts, though the code could correct 32."""
	rng = np.random.default_rng(11)
	sizes = [0, 1, 4, 60, 90, 96, 97, 100, 110, 124, 128, 300]
	sent = bitstream.make_cadus(len(sizes), rng)
	soft = receive_frames(sent, noise_for(9), rng)
	missing = []
	for own, count in zip(soft, sizes):
		first = int(rng.integers(4, 1024 - count))
		own[:, 8 * first:8 * (first + count)] = 0
		# The bits beside the gap are uncertain
		missing.append((first - 1, count + 2))
	frames = solve(run_dsp, soft, missing)
	for frame, own, count in zip(frames, sent, sizes):
		assert (frame is not None) == (count + 2 <= 96)
		assert frame is None or np.array_equal(frame, own)


def test_frames_with_a_missing_marker(run_dsp):
	"""One of the two is enough, if it is complete"""
	rng = np.random.default_rng(12)
	sent = bitstream.make_cadus(4, rng)
	soft = receive_frames(sent, noise_for(9), rng)
	soft[0, :, :32] = 0
	soft[1, :, 8192:] = 0
	soft[2, :, :32] = soft[2, :, 8192:] = 0
	soft[3, :, :32] = soft[3, :, 8192 + 20:] = 0
	assert [frame is not None for frame in solve(run_dsp, soft)] == [True, True, False, False]


def test_invented_frames_are_refused(run_dsp):
	"""All of these are valid codewords, or nearly"""
	rng = np.random.default_rng(13)
	sent = bitstream.make_cadus(9, rng)
	soft = receive_frames(sent, noise_for(12), rng)
	assert all(frame is not None for frame in solve(run_dsp, soft))
	assert not any(frame is not None for frame in solve(run_dsp, -soft))  # turned by 180 degrees

	# A row of frames, read a few bytes too late or too early
	row = np.concatenate([own[:, :8192] for own in soft], axis=1)
	for shift in (-128, -96, -24, 24, 96, 128):
		first = 3 * 8192 + 8 * shift
		shifted = row[None, :, first:first + 8192 + 32]
		gap = (1024 - shift, shift) if shift > 0 else (4, -shift)
		assert solve(run_dsp, shifted) == [None]
		assert solve(run_dsp, shifted, [gap]) == [None]

	noise = np.clip(rng.normal(size=(40, 2, 8224)) * 130, -MOST, MOST).astype(np.int16)
	noise[noise == 0] = 1
	sent_places = bitstream.depuncture(np.ones(4 * 2742, np.int16), 0, 8224, bitstream.AHRPT)
	noise *= sent_places
	assert solve(run_dsp, noise) == [None] * 40
	# The same between true markers
	noise[:, :, :32], noise[:, :, 8192:] = soft[0, :, :32], soft[0, :, 8192:]
	assert solve(run_dsp, noise) == [None] * 40


@pytest.mark.parametrize("period", [1, 3, 8, 32, 96])
def test_repeating_bits_are_refused(run_dsp, period):
	"""Most of these patterns are codewords without a single error, between markers that are there"""
	rng = np.random.default_rng(period)
	bits = np.tile(rng.integers(0, 2, period, np.uint8), 8160 // period + 1)[:8160]
	if period == 1:
		bits[:] = 0
	bits = np.r_[bitstream.ASM, bits, bitstream.ASM, 0, 0]
	soft = soft_bits(bits, 0, bitstream.AHRPT, noise_for(15), rng)
	assert solve(run_dsp, soft[None, :, :8224]) == [None]


def break_frames(sent, missing, place, noise, rng, code):
	"""What is received of a row of frames without some bits in the middle, with the timing before and after that. With
	the wrong timing, the signal is nothing but noise."""
	bits = np.r_[np.unpackbits(bitstream.randomize(sent).ravel()), bitstream.ASM]
	count = bits.size
	bits = np.r_[bits, np.zeros(-count % len(code.places), np.uint8)]
	whole = soft_bits(bits, 0, code, noise, rng)[:, :count]
	other = np.clip(np.round(128 * np.hypot(1, noise) * rng.standard_normal(whole.shape)), -MOST, MOST).astype(np.int16)
	other = np.where(whole == 0, 0, np.where(other == 0, 1, other))
	# On each side, the places in the puncturing are those of its own timing
	before = np.concatenate([whole[:, :place], other[:, place:count - missing]], axis=1)
	after = np.concatenate([other[:, missing:place + missing], whole[:, place + missing:]], axis=1)
	return before, after


def solve_broken(run_dsp, before, after, frames, codewords, code):
	"""The good frames, None for the others, after a comparison of everything with the reference"""
	size = 4 + 255 * codewords
	result = run_dsp("decode_broken_frames", np.concatenate([before, after]).astype(np.int16), np.uint8,
		codewords=codewords, frames=frames, **code_arguments(code)).reshape(frames, -1)
	numbers = np.hstack([result[:, :4 * (3 + codewords)], result[:, -4:]]).copy().view(np.int32)
	expected = bitstream.solve_broken(before.astype(int), after.astype(int), frames, codewords, code)
	found = []
	for row, frame, (solved, change) in zip(numbers, result[:, 4 * (3 + codewords):-4], expected):
		assert (row[0] == 1) == (solved.data is not None)
		assert list(row[1:-3]) == list(solved.corrected)
		assert (row[-3], row[-2]) == (solved.wrong, solved.received)
		if row[0]:
			assert row[-1] == change
			assert np.array_equal(frame, solved.data)
		found.append(frame if row[0] else None)
	return found


@pytest.mark.parametrize("frames, codewords, name", [(1, 4, "ahrpt"), (2, 4, "ahrpt"), (4, 4, "ahrpt"), (1, 5, "plain"),
	(3, 1, "ahrpt")])
@pytest.mark.parametrize("missing", [0, 1, 7, 16, 17, 200, 650, 760, 3000])
@pytest.mark.parametrize("es_n0", [5, 8])
def test_broken_frames(run_dsp, frames, codewords, name, missing, es_n0):
	"""Bits are missing at any place, also at the ends. Up to 96 bytes in a row can be corrected."""
	rng = np.random.default_rng(100 * frames + missing + es_n0)
	code, size = CODES[name], 8 * (4 + 255 * codewords)
	most = 8 * 24 * codewords - 24  # with the uncertain bits beside the gap, and the bytes it only has a part of
	for where in (0.5, rng.random(), 40 / size, 1 - 40 / size):
		sent = bitstream.make_cadus(frames, rng, codewords)
		place = int((frames * size - missing) * where)
		before, after = break_frames(sent, missing, place, noise_for(es_n0), rng, code)
		found = solve_broken(run_dsp, before, after, frames, codewords, code)
		for n, (own, frame) in enumerate(zip(sent, found)):
			is_hit = place + missing > n * size - 32 and place < (n + 1) * size + 32
			assert frame is None or np.array_equal(frame, own)
			assert frame is not None or is_hit
			if where in (0.5, 40 / size, 1 - 40 / size) and missing <= most and es_n0 == 8 and codewords == 4 \
					and 32 < place % size < size - 32 - missing:
				assert frame is not None


@pytest.mark.parametrize("is_inverted", [False, True])
@pytest.mark.parametrize("missing", [24, 48, 168, 360, 696])
@pytest.mark.parametrize("es_n0", [5, 10])
def test_missing_bytes_near_a_marker(run_dsp, missing, es_n0, is_inverted):
	"""With whole periods of the puncturing missing, the signal looks right on both timings, up to its sign. Without a
	comparison, a frame is then taken for the same one rotated, which is wrong only where Reed-Solomon corrects it."""
	rng = np.random.default_rng(1000 * es_n0 + missing + is_inverted)
	size = bitstream.CADU_BITS
	for near in (-20, -2, 0, 3, 8, 14, 40, 100, 160, 200, 240):  # bits between the gap and the marker
		# After the first marker, and before and after the second one
		begin, end = 32 + near, size - missing - near
		for frames, place in (1, begin), (1, end), (2, end), (2, size + begin):
			if place < 32:
				continue
			sent = bitstream.make_cadus(frames, rng)
			bits = np.r_[np.unpackbits(bitstream.randomize(sent).ravel()), bitstream.ASM]
			count = bits.size
			whole = soft_bits(np.r_[bits, np.zeros(-count % 3, np.uint8)], 0, bitstream.AHRPT, noise_for(es_n0), rng)
			before = np.concatenate([whole[:, :place], whole[:, place + missing:count]], axis=1)
			after = before.copy()
			if is_inverted:
				before[:, place:] *= -1
				after[:, :place] *= -1
			# From a marker's place that is a little wrong, one bit more or less seems to be missing
			for error in (0, 1, -1):
				ends = [before, after]
				if error == 1:
					ends = [before[:, :-1], after[:, 1:]]
				elif error == -1:
					ends = [np.c_[before, before[:, -1:]], np.c_[after[:, :1], after]]
				found = solve_broken(run_dsp, *ends, frames, 4, bitstream.AHRPT)
				for own, frame in zip(sent, found):
					assert frame is None or np.array_equal(frame, own)
				# Closer to a marker, both can fit equally well. And 696 bits are nearly the most that can be missing
				assert near < 14 or missing == 696 or all(frame is not None for frame in found)


@pytest.mark.parametrize("polynomial", [0x1A9, 0x11D])
def test_randomizer(run_dsp, polynomial):
	data = np.random.default_rng(9).integers(0, 256, 1020, np.uint8)
	result = run_dsp("randomize", data, np.uint8, polynomial=polynomial)
	assert np.array_equal(result, data ^ bitstream.randomizer(data.size, polynomial))


def test_randomizer_of_ccsds():
	"""The beginning that CCSDS gives"""
	assert bitstream.RANDOMIZER[:8].tobytes() == bytes.fromhex("FF480EC09A0D70BC")
