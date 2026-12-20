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

using base::Float8;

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

TEST(FactorsLoadTwice)
{
	CHECK((ToArray(Float8::LoadTwice(kCounting.data())) == std::array<float, 8>{1, 1, 2, 2, 3, 3, 4, 4}));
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

TEST(RealAndImaginaryPartsSplit)
{
	std::array<std::complex<float>, 8> numbers;
	for (int i = 0; i < 8; ++i)
		numbers[i] = {static_cast<float>(i), static_cast<float>(10 + i)};
	const auto [real, imaginary] =
		base::SplitRealImaginary(Float8::Load(numbers.data()), Float8::Load(numbers.data() + 4));
	CHECK((ToArray(real) == std::array<float, 8>{0, 1, 2, 3, 4, 5, 6, 7}));
	CHECK((ToArray(imaginary) == std::array<float, 8>{10, 11, 12, 13, 14, 15, 16, 17}));
}

TEST(RealAndImaginaryPartsJoin)
{
	const std::array<float, 8> imaginary = {11, 12, 13, 14, 15, 16, 17, 18};
	const auto [first, second] =
		base::JoinRealImaginary(Float8::Load(kCounting.data()), Float8::Load(imaginary.data()));
	CHECK((ToArray(first) == std::array<float, 8>{1, 11, 2, 12, 3, 13, 4, 14}));
	CHECK((ToArray(second) == std::array<float, 8>{5, 15, 6, 16, 7, 17, 8, 18}));
}

TEST(ComplexNumbersAreAddedTimesI)
{
	CHECK((ToArray(AddTimesI(Float8(0), Float8::Load(kCounting.data()))) ==
		std::array<float, 8>{-2, 1, -4, 3, -6, 5, -8, 7}));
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

TEST(DecibelsConvertBothWays)
{
	CHECK_NEAR(base::PowerToDb(100.0), 20, 1e-12);
	CHECK_NEAR(base::AmplitudeToDb(100.0f), 40, 1e-5);
	CHECK_NEAR(base::DbToPower(-30.0), 0.001, 1e-12);
	CHECK_NEAR(base::DbToAmplitude(-60.0), 0.001, 1e-12);
}
