// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "bitstream/ReedSolomon.hpp"

#include <algorithm>
#include <bit>
#include <cassert>

namespace bitstream
{

ReedSolomon::ReedSolomon(const Parameters& parameters)
	: _checkBytes(parameters.checkBytes), _firstRoot(parameters.firstRoot), _rootStep(parameters.rootStep)
{
	assert(_checkBytes <= kMostCheckBytes);
	int power = 1;
	_logs[0] = 0; // never used
	for (size_t i = 0; i < 255; ++i)
	{
		_powers[i] = _powers[i + 255] = static_cast<uint8_t>(power);
		_logs[static_cast<size_t>(power)] = i;
		power <<= 1;
		if (power >= 256)
			power ^= parameters.fieldPolynomial;
	}
	for (size_t factor = 0; factor < _products.size(); ++factor)
	{
		std::array<uint8_t, 8> images;
		for (size_t bit = 0; bit < images.size(); ++bit)
			images[bit] = Multiply(static_cast<uint8_t>(factor), static_cast<uint8_t>(1 << bit));
		_products[factor] = MakeProducts(images);
	}

	_toSent = MakeProducts(parameters.sentAs);
	std::array<uint8_t, 8> fieldElements{};
	for (int element = 0; element < 256; ++element)
	{
		const uint8_t sent = _toSent.Apply(static_cast<uint8_t>(element));
		if (std::has_single_bit(sent))
			fieldElements[static_cast<size_t>(std::countr_zero(sent))] = static_cast<uint8_t>(element);
	}
	_toField = MakeProducts(fieldElements);

	for (size_t j = 0; j < base::Bytes32::kSize; ++j)
	{
		const uint8_t root = Power(_rootStep * (_firstRoot + static_cast<int>(j)));
		for (size_t bit = 0; bit < _rootPowers.size(); ++bit)
			_rootPowers[bit][j] = Multiply(root, static_cast<uint8_t>(1 << bit));
		_usedSyndromes[j] = j < _checkBytes ? uint8_t{0xff} : uint8_t{0};
	}
	for (size_t term = 0; term < _inversePowers.size(); ++term)
	{
		_inversePowers[term].fill(0);
		for (size_t place = 0; place < kCodewordBytes; ++place)
		{
			// The last byte is the constant term of the codeword
			const int log = _rootStep * static_cast<int>(kCodewordBytes - 1 - place) % 255;
			_inversePowers[term][place] = Power((255 - log) * static_cast<int>(term));
		}
	}
}

// Of a function of bytes with f(a ^ b) = f(a) ^ f(b), from what it makes of each single bit
ReedSolomon::Products ReedSolomon::MakeProducts(const std::array<uint8_t, 8>& images)
{
	Products products{};
	for (size_t value = 0; value < 16; ++value)
	{
		for (size_t bit = 0; bit < 4; ++bit)
		{
			if ((value >> bit & 1) == 0)
				continue;
			products.lower[value] ^= images[bit];
			products.upper[value] ^= images[bit + 4];
		}
	}
	return products;
}

// The codeword as a polynomial, evaluated at all the roots at once: all are 0 if there are no errors
base::Bytes32 ReedSolomon::FindSyndromes(const std::array<uint8_t, kPaddedBytes>& word) const
{
	std::array<base::Bytes32, 8> rootPowers;
	for (size_t bit = 0; bit < rootPowers.size(); ++bit)
		rootPowers[bit] = base::Bytes32::Load(_rootPowers[bit].data());
	base::Bytes32 sums;
	for (size_t i = 0; i < kCodewordBytes; ++i)
	{
		base::Bytes32 next(word[i]);
		for (size_t bit = rootPowers.size(); bit-- > 0;)
		{
			next = next ^ WhereTopBit(sums, rootPowers[bit]);
			sums = sums.ShiftedUp();
		}
		sums = next;
	}
	return sums & base::Bytes32::Load(_usedSyndromes.data());
}

// The polynomial whose roots are the inverses of the bad places, by the method of Berlekamp and Massey. It begins with
// the places that are known to be bad. Returns its degree, or -1 if there are too many errors.
int ReedSolomon::FindLocator(const Syndromes& syndromes, std::span<const uint8_t> erased, Polynomial& locator) const
{
	using base::Bytes32;
	locator.fill(0);
	locator[0] = 1;
	const auto addMultiple = [&locator](const Products& factor, const uint8_t* polynomial)
	{
		for (size_t i = 0; i < kPaddedTerms; i += Bytes32::kSize)
			(Bytes32::Load(&locator[i]) ^ factor.Apply(Bytes32::Load(polynomial + i))).Store(&locator[i]);
	};
	// One place more, so that the polynomial times x is what begins there
	std::array<uint8_t, kPaddedTerms + 1> shifted{};
	for (const uint8_t place : erased)
	{
		std::ranges::copy(locator, shifted.begin() + 1);
		const uint8_t element = Power(_rootStep * static_cast<int>(kCodewordBytes - 1 - place));
		addMultiple(_products[element], shifted.data());
	}

	const size_t erasures = erased.size();
	Polynomial previous = locator;
	size_t length = erasures;
	for (size_t n = erasures; n < _checkBytes; ++n)
	{
		uint8_t discrepancy = 0;
		for (size_t i = 0; i <= std::min(n, length); ++i)
			discrepancy ^= Multiply(locator[i], syndromes[n - i]);
		std::ranges::copy(previous, shifted.begin() + 1);
		std::copy_n(shifted.begin(), kPaddedTerms, previous.begin());
		if (discrepancy == 0)
			continue;
		const Polynomial before = locator;
		addMultiple(_products[discrepancy], previous.data());
		if (2 * length <= n + erasures)
		{
			length = n + 1 + erasures - length;
			const Products& inverse = _products[Divide(1, discrepancy)];
			for (size_t i = 0; i < kPaddedTerms; i += Bytes32::kSize)
				inverse.Apply(Bytes32::Load(&before[i])).Store(&previous[i]);
		}
	}
	size_t degree = _checkBytes;
	while (locator[degree] == 0)
		--degree;
	return degree == length && 2 * length - erasures <= _checkBytes ? static_cast<int>(degree) : -1;
}

int ReedSolomon::Correct(std::span<uint8_t, kCodewordBytes> codeword, std::span<const uint8_t> erased) const
{
	using base::Bytes32;
	std::array<uint8_t, kPaddedBytes> word;
	std::ranges::copy(codeword, word.begin());
	word.back() = 0;
	for (size_t i = 0; i < kPaddedBytes; i += Bytes32::kSize)
		_toField.Apply(Bytes32::Load(&word[i])).Store(&word[i]);
	const Bytes32 allSyndromes = FindSyndromes(word);
	if (allSyndromes.IsZero())
		return 0;
	if (erased.size() > _checkBytes)
		return -1;
	Syndromes syndromes;
	allSyndromes.Store(syndromes.data());
	Polynomial locator;
	const int degree = FindLocator(syndromes, erased, locator);
	if (degree < 0)
		return -1;
	const size_t terms = static_cast<size_t>(degree) + 1;

	// Where the locator is 0, there is an error
	std::array<uint8_t, kMostCheckBytes> places;
	size_t found = 0;
	for (size_t i = 0; i < kPaddedBytes; i += Bytes32::kSize)
	{
		Bytes32 values;
		for (size_t term = 0; term < terms; ++term)
			values = values ^ _products[locator[term]].Apply(Bytes32::Load(&_inversePowers[term][i]));
		uint32_t zeros = values.Zeros();
		if (i + Bytes32::kSize == kPaddedBytes)
			zeros &= ~(uint32_t{1} << (Bytes32::kSize - 1)); // there is no byte 255
		for (; zeros != 0; zeros &= zeros - 1)
		{
			if (found == static_cast<size_t>(degree))
				return -1;
			places[found++] = static_cast<uint8_t>(i + static_cast<size_t>(std::countr_zero(zeros)));
		}
	}
	if (found != static_cast<size_t>(degree))
		return -1;

	// How large each error is, by Forney's formula
	std::array<uint8_t, kMostCheckBytes> evaluator{};
	for (size_t i = 0; i < _checkBytes; ++i)
	{
		for (size_t k = 0; k < std::min(i + 1, terms); ++k)
			evaluator[i] ^= Multiply(locator[k], syndromes[i - k]);
	}
	std::array<uint8_t, kMostCheckBytes> errors;
	for (size_t e = 0; e < found; ++e)
	{
		const size_t place = places[e];
		uint8_t top = 0;
		for (size_t i = 0; i < _checkBytes; ++i)
			top ^= Multiply(evaluator[i], _inversePowers[i][place]);
		uint8_t bottom = 0; // the derivative of the locator
		for (size_t i = 1; i < terms; i += 2)
			bottom ^= Multiply(locator[i], _inversePowers[i - 1][place]);
		if (bottom == 0)
			return -1;
		const int log = _rootStep * static_cast<int>(kCodewordBytes - 1 - place) % 255;
		errors[e] = Multiply(Divide(top, bottom), Power(log * (255 + 1 - _firstRoot % 255)));
	}
	for (size_t e = 0; e < found; ++e)
		codeword[places[e]] ^= _toSent.Apply(errors[e]);
	return static_cast<int>(found);
}

} // namespace bitstream
