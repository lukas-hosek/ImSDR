// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "support/Test.hpp"

#include <atomic>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <string>
#include <vector>

namespace test
{

struct TestCase
{
	std::string_view name;
	TestFunction function;
};

// In a function, because the tests register themselves before main() in an unknown order
static std::vector<TestCase>& AllTests()
{
	static std::vector<TestCase> tests;
	return tests;
}

static std::atomic<int> failureCount = 0;

Registration::Registration(std::string_view name, TestFunction function)
{
	AllTests().push_back({name, function});
}

void ReportFailure(std::string_view message, const std::source_location& location)
{
	++failureCount;
	const std::string file = std::filesystem::path(location.file_name()).filename().string();
	std::fprintf(stderr, "\n    %s:%u: %.*s", file.c_str(), static_cast<unsigned>(location.line()),
		static_cast<int>(message.size()), message.data());
}

static bool RunTest(const TestCase& testCase)
{
	// Before the test, so that one that crashes has its name in the output too
	std::fprintf(stderr, "%.*s: ", static_cast<int>(testCase.name.size()), testCase.name.data());
	const int failuresBefore = failureCount;
	try
	{
		testCase.function();
	}
	catch (const std::exception& error)
	{
		ReportFailure(std::format("threw an exception: {}", error.what()));
	}
	const bool passed = failureCount == failuresBefore;
	std::fprintf(stderr, passed ? "ok\n" : "\n    FAILED\n");
	return passed;
}

} // namespace test

// With an argument, runs only the tests whose names contain it
int main(int argc, char** argv)
{
	const std::string_view filter = argc > 1 ? argv[1] : "";
	int runCount = 0;
	int failedCount = 0;
	std::string failedNames; // in the last line, which is all that some show of a long output
	for (const test::TestCase& testCase : test::AllTests())
	{
		if (!testCase.name.contains(filter))
			continue;
		++runCount;
		if (test::RunTest(testCase))
			continue;
		++failedCount;
		failedNames += failedNames.empty() ? ": " : ", ";
		failedNames += testCase.name;
	}
	std::fprintf(stderr, "%d tests, %d failed%s\n", runCount, failedCount, failedNames.c_str());
	return failedCount == 0 && runCount > 0 ? 0 : 1;
}
