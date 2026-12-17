// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "base/FixedString.hpp"
#include "support/Test.hpp"

using String8 = base::FixedString<8>;

TEST(FixedStringKeepsShortText)
{
	CHECK(String8().IsEmpty());
	CHECK_EQUAL(String8("12345678").View(), "12345678");
	CHECK_EQUAL(std::string_view(String8("abc").CString()), "abc");
	CHECK(String8("abc") == String8("abc"));
	CHECK(!(String8("abc") == String8("abd")));
}

TEST(FixedStringCutsBetweenCharacters)
{
	CHECK_EQUAL(String8("123456789").View(), "12345678");
	// The degree sign and the euro sign have 2 and 3 bytes
	CHECK_EQUAL(String8("1234567°").View(), "1234567");
	CHECK_EQUAL(String8("123456°").View(), "123456°");
	CHECK_EQUAL(String8("123456€").View(), "123456");
}

TEST(FixedStringFormats)
{
	CHECK_EQUAL(String8::Format("{} Hz", 440).View(), "440 Hz");
	CHECK_EQUAL(String8::Format("{}", 1234567890).View(), "12345678");
	CHECK_EQUAL(String8::Format("1234567{}", "°").View(), "1234567");
}
