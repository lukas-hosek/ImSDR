// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "base/Decibels.hpp"
#include "base/Simd.hpp"
#include "support/Test.hpp"

#include <algorithm>
#include <array>
#include <limits>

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

TEST(DecibelsConvertBothWays)
{
	CHECK_NEAR(base::PowerToDb(100.0), 20, 1e-12);
	CHECK_NEAR(base::AmplitudeToDb(100.0f), 40, 1e-5);
	CHECK_NEAR(base::DbToPower(-30.0), 0.001, 1e-12);
	CHECK_NEAR(base::DbToAmplitude(-60.0), 0.001, 1e-12);
}
