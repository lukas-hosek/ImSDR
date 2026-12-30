// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "base/Simd.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace bitstream
{

// Corrects codewords of 255 bytes, of which the last ones were calculated from the others
class ReedSolomon final
{
public:
	static constexpr size_t kCodewordBytes = 255;
	static constexpr size_t kMostCheckBytes = 32;

	struct Parameters
	{
		int fieldPolynomial = 0; // of degree 8, with bit k for x^k
		int firstRoot = 0; // the roots of the code are α^(rootStep * (firstRoot + j)), one for each check byte
		int rootStep = 1;
		size_t checkBytes = 0;
		std::array<uint8_t, 8> sentAs = {1, 2, 4, 8, 16, 32, 64, 128}; // the bytes that are sent for 1, α, α², ...
	};

	// The code of CCSDS that corrects 16 bytes, in the dual basis
	static constexpr Parameters kCcsds = {
		.fieldPolynomial = 0x187,
		.firstRoot = 112,
		.rootStep = 11,
		.checkBytes = 32,
		.sentAs = {0x7b, 0xaf, 0x99, 0xfa, 0x86, 0xec, 0xef, 0x8d},
	};

	explicit ReedSolomon(const Parameters& parameters);

	// Corrects a codeword in place. erased: the places of bytes that are known to be bad. Two check bytes are enough
	// for two of those, or for one other bad byte. Returns how many bytes were corrected, with all the erased ones, or
	// -1 if there are too many: then nothing is changed.
	int Correct(std::span<uint8_t, kCodewordBytes> codeword, std::span<const uint8_t> erased) const;

private:
	static constexpr size_t kPaddedBytes = 256; // a codeword in whole vectors
	static constexpr size_t kPaddedTerms = 64; // a polynomial with one term more than there are check bytes

	using Syndromes = std::array<uint8_t, kMostCheckBytes>;
	using Polynomial = std::array<uint8_t, kPaddedTerms>; // the constant term first

	// The products of a factor with the 16 values of a byte's lower and with those of its upper half
	struct Products
	{
		std::array<uint8_t, 16> lower;
		std::array<uint8_t, 16> upper;

		uint8_t Apply(uint8_t byte) const { return lower[byte & 15] ^ upper[byte >> 4]; }
		base::Bytes32 Apply(base::Bytes32 bytes) const
		{
			return LookUpHalves(bytes, base::Bytes32::LoadTwice(lower.data()), base::Bytes32::LoadTwice(upper.data()));
		}
	};

	static Products MakeProducts(const std::array<uint8_t, 8>& images);

	uint8_t Power(int exponent) const { return _powers[static_cast<size_t>(exponent % 255)]; }
	uint8_t Multiply(uint8_t a, uint8_t b) const
	{
		return a == 0 || b == 0 ? uint8_t{0} : _powers[_logs[a] + _logs[b]];
	}
	uint8_t Divide(uint8_t a, uint8_t b) const { return a == 0 ? uint8_t{0} : _powers[_logs[a] + 255 - _logs[b]]; }
	base::Bytes32 FindSyndromes(const std::array<uint8_t, kPaddedBytes>& word) const;
	int FindLocator(const Syndromes& syndromes, std::span<const uint8_t> erased, Polynomial& locator) const;

	size_t _checkBytes;
	int _firstRoot;
	int _rootStep;
	std::array<uint8_t, 510> _powers; // α^i
	std::array<size_t, 256> _logs;
	std::array<Products, 256> _products; // by every element
	Products _toField; // from bytes as they are sent
	Products _toSent;
	std::array<std::array<uint8_t, base::Bytes32::kSize>, 8> _rootPowers; // each root times 1, α, α² and so on
	std::array<uint8_t, base::Bytes32::kSize> _usedSyndromes; // all ones for each that the code has
	// The inverse of each place's element to the power of i, for every term i of a polynomial
	std::array<std::array<uint8_t, kPaddedBytes>, kMostCheckBytes + 1> _inversePowers;
};

} // namespace bitstream
