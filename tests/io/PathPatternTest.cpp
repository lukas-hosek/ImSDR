// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "io/PathPattern.hpp"
#include "support/Test.hpp"

#include <vector>

static std::vector<base::Macro> MakePathMacros(std::string label)
{
	return {{"year", "2026"}, {"month", "12"}, {"label", std::move(label)}};
}

static std::string NameWith(std::string_view pattern, std::string label)
{
	return io::ExpandFileName(pattern, MakePathMacros(std::move(label)));
}

static std::string FolderWith(const char* pattern, std::string label = "")
{
	return io::ExpandFolder(pattern, MakePathMacros(std::move(label))).generic_string();
}

TEST(NameLosesWhatAFileNameCantHave)
{
	CHECK_EQUAL(NameWith("{label}", "A/B:C?\"<x>|*\\"), "A_B_C___x____");
	CHECK_EQUAL(NameWith("a/{year}", ""), "a_2026");
	CHECK_EQUAL(NameWith("{label}. .", "Radio"), "Radio");
	CHECK_EQUAL(NameWith("{label}", " ."), "Recording");
	CHECK_EQUAL(NameWith("", ""), "Recording");
	CHECK_EQUAL(NameWith("Über {label}", "Funk 2.5"), "Über Funk 2.5");
}

TEST(FolderHasMacrosInAnyPart)
{
	CHECK_EQUAL(FolderWith("/iq/{year}-{month}"), "/iq/2026-12");
	CHECK_EQUAL(FolderWith("/{year}/iq/{month}/{label}", "Radio 1"), "/2026/iq/12/Radio 1");
	CHECK_EQUAL(FolderWith("/iq"), "/iq");
	CHECK_EQUAL(FolderWith("/"), "/");
	CHECK_EQUAL(FolderWith("/iq/{year}/"), "/iq/2026/");
	CHECK_EQUAL(FolderWith("iq/{month}"), "iq/12");
	CHECK_EQUAL(FolderWith(""), "");
}

TEST(ValueNeverMakesOrLeavesAFolder)
{
	CHECK_EQUAL(FolderWith("/iq/{label}", "A/B"), "/iq/A_B");
	CHECK_EQUAL(FolderWith("/iq/{label}", "/etc"), "/iq/_etc");
	CHECK_EQUAL(FolderWith("/iq/{label}/x", ".."), "/iq/Recording/x");
	CHECK_EQUAL(FolderWith("/iq/{label}", "../.."), "/iq/.._");
	CHECK_EQUAL(FolderWith("/iq/{label}", ""), "/iq/Recording");
}

TEST(PartOfAFolderWithoutAMacroStaysAsItIs)
{
	CHECK_EQUAL(FolderWith("/mnt/IQ: 2026?/a. /{month}"), "/mnt/IQ: 2026?/a. /12");
	CHECK_EQUAL(FolderWith("/a/../{foo}:/{year}:"), "/a/../{foo}:/2026_");
}
