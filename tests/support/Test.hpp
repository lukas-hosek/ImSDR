// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include <cmath>
#include <format>
#include <source_location>
#include <string>
#include <string_view>

namespace test
{

// Everything is many times slower then, so that long simulations have to be shorter
#if defined(__SANITIZE_THREAD__) || defined(__SANITIZE_ADDRESS__)
constexpr bool kHasSanitizer = true;
#else
constexpr bool kHasSanitizer = false;
#endif

using TestFunction = void (*)();

// One static instance per test. The test program runs them in the order of the source files.
class Registration final
{
public:
	Registration(std::string_view name, TestFunction function);
};

// Any thread may report
void ReportFailure(std::string_view message, const std::source_location& location = std::source_location::current());

template <class T>
std::string Describe(const T& value)
{
	if constexpr (std::formattable<T, char>)
		return std::format("{}", value);
	else
		return "(a value that can't be printed)";
}

template <class Actual, class Expected>
void CheckEqual(const Actual& actual, const Expected& expected, std::string_view text,
	const std::source_location& location = std::source_location::current())
{
	if (!(actual == expected))
		ReportFailure(std::format("{} is {}, not {}", text, Describe(actual), Describe(expected)), location);
}

} // namespace test

#define TEST(name) \
	static void name(); \
	static const test::Registration name##Registration(#name, name); \
	static void name()

#define CHECK(condition) \
	do \
	{ \
		if (!(condition)) \
			test::ReportFailure("not true: " #condition); \
	} while (false)

#define CHECK_EQUAL(actual, expected) test::CheckEqual((actual), (expected), #actual)

#define CHECK_NEAR(actual, expected, tolerance) \
	do \
	{ \
		const double actualValue = (actual); \
		const double expectedValue = (expected); \
		if (!(std::abs(actualValue - expectedValue) <= (tolerance))) \
			test::ReportFailure(std::format("{} is {}, not {}", #actual, actualValue, expectedValue)); \
	} while (false)
