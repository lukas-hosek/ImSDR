// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "base/Macros.hpp"
#include "support/Test.hpp"

#include <vector>

static std::string ExpandFruit(std::string_view pattern)
{
	static const std::vector<base::Macro> kFruit = {
		{"apple", "red"}, {"pear", "{apple}"}, {"two words", "ü/2"}, {"nothing", ""}};
	return base::ExpandMacros(pattern, kFruit);
}

TEST(MacrosAreReplacedByTheirValues)
{
	CHECK_EQUAL(ExpandFruit("{apple}"), "red");
	CHECK_EQUAL(ExpandFruit("an {apple}{apple} {two words}."), "an redred ü/2.");
	CHECK_EQUAL(ExpandFruit("[{nothing}]"), "[]");
	CHECK_EQUAL(ExpandFruit(""), "");
	CHECK_EQUAL(ExpandFruit("no macro"), "no macro");
}

TEST(ValuesOfMacrosAreNotSearchedForMacros)
{
	CHECK_EQUAL(ExpandFruit("{pear}"), "{apple}");
	CHECK_EQUAL(ExpandFruit("{{apple}}"), "{red}");
}

TEST(WhatIsNoMacroStaysAsItIs)
{
	CHECK_EQUAL(ExpandFruit("{foo}_{Apple}_{apple"), "{foo}_{Apple}_{apple");
	CHECK_EQUAL(ExpandFruit("a{}b}{ apple}"), "a{}b}{ apple}");
	CHECK_EQUAL(ExpandFruit("{foo{apple}"), "{foored");
	CHECK_EQUAL(base::ExpandMacros("{apple}", {}), "{apple}");
}
