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


@pytest.mark.parametrize("polynomial", [0x1A9, 0x11D])
def test_randomizer(run_dsp, polynomial):
	data = np.random.default_rng(9).integers(0, 256, 1020, np.uint8)
	result = run_dsp("randomize", data, np.uint8, polynomial=polynomial)
	assert np.array_equal(result, data ^ bitstream.randomizer(data.size, polynomial))


def test_randomizer_of_ccsds():
	"""The beginning that CCSDS gives"""
	assert bitstream.RANDOMIZER[:8].tobytes() == bytes.fromhex("FF480EC09A0D70BC")
