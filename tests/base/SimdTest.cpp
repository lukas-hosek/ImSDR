// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "base/Decibels.hpp"
#include "base/Simd.hpp"
#include "support/Test.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numbers>
#include <numeric>
#include <utility>

using base::Bytes32;
using base::Float8;
using base::Shorts16;

constexpr std::array<float, 8> kCounting = {1, 2, 3, 4, 5, 6, 7, 8};

static std::array<float, 8> ToArray(Float8 value)
{
	std::array<float, 8> result;
	value.Store(result.data());
	return result;
}

template <class Integer>
static void CheckIntegerLoad()
{
	using Limits = std::numeric_limits<Integer>;
	const std::array<Integer, 8> integers = {Limits::min(), Limits::max(), 0, 1, 2, 3, 100, 127};
	std::array<float, 8> expected;
	std::ranges::copy(integers, expected.begin());
	CHECK(ToArray(Float8::Load(integers.data())) == expected);
}

TEST(IntegersLoadAsFloats)
{
	CheckIntegerLoad<int8_t>();
	CheckIntegerLoad<uint8_t>();
	CheckIntegerLoad<int16_t>();
}

TEST(FloatsStoreAsIntegersWithRoundingAndLimits)
{
	const std::array<float, 8> floats = {0.4f, 0.6f, -0.6f, 32767, 32768, 1e6f, -1e6f, -32768};
	std::array<int16_t, 8> integers;
	Float8::Load(floats.data()).Store(integers.data());
	CHECK((integers == std::array<int16_t, 8>{0, 1, -1, 32767, 32767, 32767, -32768, -32768}));
	Float8(3e9f).Store(integers.data());
	CHECK_EQUAL(integers[0], 32767);
	Float8(-3e9f).Store(integers.data());
	CHECK_EQUAL(integers[0], -32768);
}

TEST(ArithmeticWorksOnAllElements)
{
	const Float8 counting = Float8::Load(kCounting.data());
	CHECK_EQUAL(counting.Sum(), 36.0f);
	CHECK_EQUAL((counting * counting).Sum(), 204.0f);
	CHECK_EQUAL((counting - Float8(1)).Sum(), 28.0f);
	CHECK_EQUAL((counting / Float8(2)).Sum(), 18.0f);
	CHECK_EQUAL(base::MultiplyAdd(counting, Float8(2), Float8(1)).Sum(), 80.0f);
	CHECK_EQUAL(counting.HighestElement(), 8.0f);
	CHECK_EQUAL((Float8(0) - counting).HighestElement(), -1.0f);
	CHECK(ToArray(Abs(Float8(0) - counting)) == kCounting);
	CHECK((ToArray(Min(counting, Float8(5))) == std::array<float, 8>{1, 2, 3, 4, 5, 5, 5, 5}));
	CHECK((ToArray(Max(counting, Float8(5))) == std::array<float, 8>{5, 5, 5, 5, 5, 6, 7, 8}));
	CHECK(counting.ComplexSum() == std::complex<float>(16, 20));
	CHECK((ToArray(base::SwapRealImaginary(counting)) == std::array<float, 8>{2, 1, 4, 3, 6, 5, 8, 7}));
}

TEST(ComplexNumbersMultiply)
{
	std::array<std::complex<float>, 4> a;
	std::array<std::complex<float>, 4> b;
	for (int i = 0; i < 4; ++i)
	{
		a[i] = {static_cast<float>(i + 1), static_cast<float>(2 - i)};
		b[i] = {static_cast<float>(3 * i), static_cast<float>(i - 5)};
	}
	std::array<std::complex<float>, 4> product;
	base::ComplexMultiply(Float8::Load(a.data()), Float8::Load(b.data())).Store(product.data());
	for (int i = 0; i < 4; ++i)
		CHECK(product[i] == a[i] * b[i]);

	std::array<std::complex<float>, 4> reals;
	std::array<std::complex<float>, 4> imaginaries;
	for (int i = 0; i < 4; ++i)
	{
		reals[i] = {b[i].real(), b[i].real()};
		imaginaries[i] = {b[i].imag(), b[i].imag()};
	}
	const Float8 real = Float8::Load(reals.data());
	const Float8 imaginary = Float8::Load(imaginaries.data());
	base::ComplexMultiply(Float8::Load(a.data()), real, imaginary).Store(product.data());
	for (int i = 0; i < 4; ++i)
		CHECK(product[i] == a[i] * b[i]);
	base::ComplexMultiplyConjugate(Float8::Load(a.data()), real, imaginary).Store(product.data());
	for (int i = 0; i < 4; ++i)
		CHECK(product[i] == a[i] * std::conj(b[i]));
}

TEST(NeighboursAndHalvesAreAdded)
{
	const Float8 counting = Float8::Load(kCounting.data());
	const Float8 tens = Float8(10) * counting;
	CHECK((ToArray(AddNeighbours(counting, tens)) == std::array<float, 8>{3, 7, 30, 70, 11, 15, 110, 150}));
	CHECK((ToArray(AddHalves(counting, tens)) == std::array<float, 8>{6, 8, 10, 12, 60, 80, 100, 120}));
	CHECK((ToArray(ComplexSums(counting, tens, Float8(1), Float8(2))) ==
		std::array<float, 8>{16, 20, 160, 200, 4, 4, 8, 8}));
}

TEST(RowsOfComplexNumbersAreTransposed)
{
	std::array<std::array<std::complex<float>, 4>, 4> rows;
	for (int row = 0; row < 4; ++row)
		for (int column = 0; column < 4; ++column)
			rows[row][column] = {static_cast<float>(row), static_cast<float>(column)};
	std::array<Float8, 4> vectors;
	for (int row = 0; row < 4; ++row)
		vectors[row] = Float8::Load(rows[row].data());
	base::TransposeComplex(vectors[0], vectors[1], vectors[2], vectors[3]);
	for (int row = 0; row < 4; ++row)
	{
		vectors[row].Store(rows[row].data());
		for (int column = 0; column < 4; ++column)
			CHECK(rows[row][column] == std::complex<float>(static_cast<float>(column), static_cast<float>(row)));
	}
}

TEST(EvenAndOddComplexNumbersSplit)
{
	std::array<std::complex<float>, 8> numbers;
	for (int i = 0; i < 8; ++i)
		numbers[i] = {static_cast<float>(i), static_cast<float>(-i)};
	const auto [even, odd] = base::SplitEvenOdd(Float8::Load(numbers.data()), Float8::Load(numbers.data() + 4));
	CHECK((ToArray(even) == std::array<float, 8>{0, 0, 2, -2, 4, -4, 6, -6}));
	CHECK((ToArray(odd) == std::array<float, 8>{1, -1, 3, -3, 5, -5, 7, -7}));
}

TEST(RealAndImaginaryPartsSplitAndJoin)
{
	std::array<std::complex<float>, 8> numbers;
	for (int i = 0; i < 8; ++i)
		numbers[i] = {static_cast<float>(i), static_cast<float>(10 + i)};
	const auto [real, imaginary] =
		base::SplitRealImaginary(Float8::Load(numbers.data()), Float8::Load(numbers.data() + 4));
	CHECK((ToArray(real) == std::array<float, 8>{0, 1, 2, 3, 4, 5, 6, 7}));
	CHECK((ToArray(imaginary) == std::array<float, 8>{10, 11, 12, 13, 14, 15, 16, 17}));
	const auto [first, second] = base::JoinRealImaginary(real, imaginary);
	CHECK(ToArray(first) == ToArray(Float8::Load(numbers.data())));
	CHECK(ToArray(second) == ToArray(Float8::Load(numbers.data() + 4)));
}

TEST(RealAndImaginaryPartsSplitUnordered)
{
	std::array<float, 16> numbers;
	std::iota(numbers.begin(), numbers.end(), 0.0f);
	const auto [real, imaginary] =
		base::SplitRealImaginaryUnordered(Float8::Load(&numbers[0]), Float8::Load(&numbers[8]));
	const std::array<float, 8> even = {0, 2, 8, 10, 4, 6, 12, 14};
	const std::array<float, 8> odd = {1, 3, 9, 11, 5, 7, 13, 15};
	CHECK(ToArray(real) == even);
	CHECK(ToArray(imaginary) == odd);
}

TEST(ComplexNumbersAreAddedTimesI)
{
	CHECK((ToArray(AddTimesI(Float8(0), Float8::Load(kCounting.data()))) ==
		std::array<float, 8>{-2, 1, -4, 3, -6, 5, -8, 7}));
	CHECK((ToArray(SubtractTimesI(Float8(0), Float8::Load(kCounting.data()))) ==
		std::array<float, 8>{2, -1, 4, -3, 6, -5, 8, -7}));
	CHECK((ToArray(Float8::Repeat({1, 2})) == std::array<float, 8>{1, 2, 1, 2, 1, 2, 1, 2}));
}

TEST(AnglesAreExactAllAround)
{
	constexpr int kStepCount = 100'000;
	double highestError = 0;
	for (const float length : {1.0f, 1e-15f, 1e12f})
	{
		for (int step = 0; step < kStepCount; step += 8)
		{
			std::array<float, 8> real;
			std::array<float, 8> imaginary;
			for (int i = 0; i < 8; ++i)
			{
				const double angle = 2 * std::numbers::pi * (step + i) / kStepCount;
				real[i] = length * static_cast<float>(std::cos(angle));
				imaginary[i] = length * static_cast<float>(std::sin(angle));
			}
			const std::array<float, 8> angles =
				ToArray(Angle(Float8::Load(real.data()), Float8::Load(imaginary.data())));
			for (int i = 0; i < 8; ++i)
			{
				const double expected = std::atan2(static_cast<double>(imaginary[i]), static_cast<double>(real[i]));
				highestError = std::max(highestError, std::abs(angles[i] - expected));
			}
		}
	}
	CHECK(highestError < 4e-7);
}

TEST(AnglesOnTheAxesAreRight)
{
	constexpr float kPi = std::numbers::pi_v<float>;
	const std::array<float, 8> real = {0, 1, 0, -1, 0, 2, -2, -2};
	const std::array<float, 8> imaginary = {0, 0, 1, 0, -1, 2, 2, -2};
	const std::array<float, 8> expected = {0, 0, kPi / 2, kPi, -kPi / 2, kPi / 4, 3 * kPi / 4, -3 * kPi / 4};
	const std::array<float, 8> angles = ToArray(Angle(Float8::Load(real.data()), Float8::Load(imaginary.data())));
	for (int i = 0; i < 8; ++i)
		CHECK_NEAR(angles[i], expected[i], 4e-7);
}

TEST(WhatIsNoNumberIsDropped)
{
	constexpr float kInfinity = std::numeric_limits<float>::infinity();
	const std::array<float, 8> values = {1, -1, 10, -10, 11, -kInfinity, kInfinity, std::nanf("")};
	CHECK((ToArray(DropBeyond(Float8::Load(values.data()), Float8(10))) ==
		std::array<float, 8>{1, -1, 10, -10, 0, 0, 0, 0}));
}

TEST(ElementsAreChosenByComparison)
{
	const std::array<float, 8> a = {1, 2, 3, 0, -1, 0, 5, std::nanf("")};
	const std::array<float, 8> b = {2, 1, 3, 0, -2, 1, -5, 0};
	const Float8 other = Float8::Load(b.data());
	const Float8 chosen = WhereHigher(Float8::Load(a.data()), other, Float8(7), other);
	CHECK((ToArray(chosen) == std::array<float, 8>{2, 7, 3, 0, 7, 1, 7, 0}));
}

TEST(PairsAreRepeated)
{
	CHECK((ToArray(Float8::RepeatPairs(kCounting.data())) == std::array<float, 8>{1, 1, 2, 2, 3, 3, 4, 4}));
}

TEST(HigherElementsBecomeBits)
{
	CHECK_EQUAL(HigherBits(Float8::Load(kCounting.data()), Float8(6)), 0b11000000u);
}

TEST(ReciprocalsAndInverseRootsAreExact)
{
	for (float base = 1e-6f; base < 1e6f; base *= 3)
	{
		const Float8 values = Float8::Load(kCounting.data()) * Float8(base);
		const std::array<float, 8> ones = ToArray(Reciprocal(values) * values);
		const Float8 inverseRoots = InverseSqrt(values);
		const std::array<float, 8> squares = ToArray(inverseRoots * inverseRoots * values);
		for (int i = 0; i < 8; ++i)
		{
			CHECK_NEAR(ones[i], 1, 5e-7);
			CHECK_NEAR(squares[i], 1, 1e-6);
		}
	}
}

TEST(SignsFlipWhereOthersAreNegative)
{
	const std::array<float, 8> signs = {1, -1, 0, -0.5f, 3, -7, 2, -2};
	const std::array<float, 8> expected = {1, -2, 3, -4, 5, -6, 7, -8};
	CHECK(ToArray(FlipWhereNegative(Float8::Load(kCounting.data()), Float8::Load(signs.data()))) == expected);
}

TEST(PowersOfComplexNumbersAreInOrder)
{
	const std::array<float, 8> first = {1, 0, 0, 2, 3, 4, -1, -1};
	const std::array<float, 8> second = {0, 0, 5, 12, -3, 0, 1, 2};
	const std::array<float, 8> expected = {1, 4, 25, 2, 0, 169, 9, 5};
	CHECK(ToArray(ComplexPowers(Float8::Load(first.data()), Float8::Load(second.data()))) == expected);
	const std::array<float, 8> roots = {1, 2, 5, std::sqrt(2.0f), 0, 13, 3, std::sqrt(5.0f)};
	CHECK(ToArray(Sqrt(Float8::Load(expected.data()))) == roots);
}

static std::array<int16_t, 16> ToArray(Shorts16 value)
{
	std::array<int16_t, 16> result;
	value.Store(result.data());
	return result;
}

static Shorts16 CountFrom(int first)
{
	std::array<int16_t, 16> values;
	for (int i = 0; i < 16; ++i)
		values[i] = static_cast<int16_t>(first + i);
	return Shorts16::Load(values.data());
}

TEST(PackedNumbersOf12BitsAreUnpacked)
{
	// Of 16 numbers, one has a single bit
	for (size_t bit = 0; bit < 16 * 12; ++bit)
	{
		std::array<std::byte, Shorts16::kPacked12Bytes> bytes = {};
		bytes[bit / 8 ^ 3] = std::byte{0x80} >> bit % 8;
		std::array<int16_t, 16> expected = {};
		expected[bit / 12] = static_cast<int16_t>(0x800 >> bit % 12);
		CHECK(ToArray(Shorts16::LoadPacked12(bytes.data())) == expected);
	}
}

TEST(ShortsAreCalculated)
{
	const Shorts16 values = CountFrom(-8);
	CHECK(ToArray(values + Shorts16(8)) == ToArray(CountFrom(0)));
	CHECK(ToArray(values - Shorts16(8)) == ToArray(CountFrom(-16)));
	CHECK(ToArray(CountFrom(32760) + Shorts16(8))[0] == -32768);
	CHECK(ToArray(values.ShiftUp(4))[0] == -128);
	CHECK(ToArray(values.ShiftDown(1))[1] == -4);
	CHECK(ToArray(Abs(values))[0] == 8);
	CHECK(ToArray(Max(values, Shorts16(0)))[0] == 0);
	CHECK(ToArray(Max(values, Shorts16(0)))[15] == 7);
	CHECK(ToArray(CountFrom(1).WithSigns(values))[0] == -1);
	CHECK(ToArray(CountFrom(1).WithSigns(values))[15] == 16);
	CHECK_EQUAL(values.HighestElement(), 7);
	CHECK_EQUAL(Shorts16(-3).HighestElement(), -3);
}

TEST(ShortsAreSubtractedWithinTheirLimits)
{
	CHECK(ToArray(SubtractLimited(CountFrom(-8), Shorts16(8))) == ToArray(CountFrom(-16)));
	CHECK(ToArray(SubtractLimited(CountFrom(-32760), Shorts16(100))) == ToArray(Shorts16(-32768)));
	CHECK(ToArray(SubtractLimited(CountFrom(32750), Shorts16(-100))) == ToArray(Shorts16(32767)));
}

TEST(ShortsAreAddedWithinTheirLimits)
{
	CHECK(ToArray(AddLimited(CountFrom(-8), Shorts16(8))) == ToArray(CountFrom(0)));
	CHECK(ToArray(AddLimited(CountFrom(-32760), Shorts16(-100))) == ToArray(Shorts16(-32768)));
	CHECK(ToArray(AddLimited(CountFrom(32750), Shorts16(100))) == ToArray(Shorts16(32767)));
}

TEST(ShortsAreComparedAndTheirSignsCollected)
{
	const Shorts16 higher = IsHigher(CountFrom(-8), Shorts16(-1));
	CHECK((ToArray(higher)[7] == 0 && ToArray(higher)[8] == -1));
	CHECK_EQUAL(TopBits(higher, CountFrom(-3)), 0x0007ff00u);
}

TEST(BitsBecomeSigns)
{
	const std::array<int16_t, 16> signs = ToArray(Shorts16::SignsOfBits(0xc005));
	for (int i = 0; i < 16; ++i)
		CHECK_EQUAL(signs[static_cast<size_t>(i)], i == 0 || i == 1 || i == 13 || i == 15 ? -1 : 1);
}

TEST(ShortsAreInterleaved)
{
	const auto [first, second] = Interleave(CountFrom(0), CountFrom(100));
	for (int i = 0; i < 16; ++i)
	{
		const int16_t expected = static_cast<int16_t>(i % 2 == 0 ? i / 2 : 100 + i / 2);
		CHECK_EQUAL(ToArray(first)[static_cast<size_t>(i)], expected);
		CHECK_EQUAL(ToArray(second)[static_cast<size_t>(i)], expected + 8);
	}
}

TEST(BytesAreCalculated)
{
	std::array<uint8_t, Bytes32::kSize> counting;
	std::iota(counting.begin(), counting.end(), uint8_t{120});
	const auto toArray = [](Bytes32 value)
	{
		std::array<uint8_t, Bytes32::kSize> result;
		value.Store(result.data());
		return result;
	};
	const Bytes32 values = Bytes32::Load(counting.data());
	CHECK((values ^ values).IsZero());
	CHECK(!values.IsZero());
	CHECK_EQUAL((values ^ Bytes32(uint8_t{125})).Zeros(), 1u << 5);
	CHECK_EQUAL(toArray(values & Bytes32(uint8_t{0x0f}))[9], 129 & 15);
	CHECK_EQUAL(toArray(values.ShiftedUp())[10], (130 * 2) & 255);
	const std::array<uint8_t, Bytes32::kSize> chosen = toArray(WhereTopBit(values, Bytes32(uint8_t{7})));
	CHECK((chosen[7] == 0 && chosen[8] == 7));
	// Tables that rebuild the byte itself, with its halves exchanged
	std::array<uint8_t, 16> lower;
	std::array<uint8_t, 16> upper;
	for (size_t i = 0; i < 16; ++i)
	{
		lower[i] = static_cast<uint8_t>(i << 4);
		upper[i] = static_cast<uint8_t>(i);
	}
	const std::array<uint8_t, Bytes32::kSize> exchanged =
		toArray(LookUpHalves(values, Bytes32::LoadTwice(lower.data()), Bytes32::LoadTwice(upper.data())));
	for (size_t i = 0; i < exchanged.size(); ++i)
		CHECK_EQUAL(exchanged[i], static_cast<uint8_t>(counting[i] << 4 | counting[i] >> 4));
}

TEST(PairsAreMultipliedAndAddedUp)
{
	const std::array<int16_t, 2> pair = {2, -3};
	const base::Ints8 sums = MultiplyAddPairs(CountFrom(0), Shorts16::RepeatPair(pair.data()));
	// Pair i has 2 * 2i - 3 * (2i + 1)
	CHECK_EQUAL(sums.Sum(), -2 * 28 - 8 * 3);
	CHECK_EQUAL((sums + base::Ints8(3)).ShiftDown(1).Sum(), -28);
	CHECK_EQUAL(base::Ints8(-2'000'000'000).Sum(), -16'000'000'000);
}

TEST(PairsAreJoined)
{
	const std::array<int16_t, 16> first = ToArray(JoinFirst(CountFrom(0), CountFrom(100)));
	CHECK((std::array{first[0], first[1], first[14], first[15]} == std::array<int16_t, 4>{0, 100, 14, 114}));
	for (const auto& [value, limited] : {std::pair{40'000, 32'767}, {-40'000, -32'768}, {-5, -5}})
	{
		const std::array<int16_t, 16> second = ToArray(JoinSecond(base::Ints8(value), CountFrom(0)));
		CHECK((std::array{second[0], second[1], second[14], second[15]} ==
			std::array{static_cast<int16_t>(limited), int16_t{1}, static_cast<int16_t>(limited), int16_t{15}}));
	}
}

TEST(PairsAreTransposed)
{
	std::array<Shorts16, 8> rows;
	for (int row = 0; row < 8; ++row)
		rows[row] = CountFrom(16 * row);
	TransposePairs(rows);
	for (int row = 0; row < 8; ++row)
	{
		const std::array<int16_t, 16> values = ToArray(rows[row]);
		for (int column = 0; column < 8; ++column)
		{
			CHECK_EQUAL(values[2 * column], 16 * column + 2 * row);
			CHECK_EQUAL(values[2 * column + 1], 16 * column + 2 * row + 1);
		}
	}
}

TEST(DecibelsConvertBothWays)
{
	CHECK_NEAR(base::PowerToDb(100.0), 20, 1e-12);
	CHECK_NEAR(base::AmplitudeToDb(100.0f), 40, 1e-5);
	CHECK_NEAR(base::DbToPower(-30.0), 0.001, 1e-12);
	CHECK_NEAR(base::DbToAmplitude(-60.0), 0.001, 1e-12);
}
