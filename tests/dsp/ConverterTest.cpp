// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "dsp/Converter.hpp"
#include "support/Test.hpp"

using dsp::Converter;

TEST(ConvertersCalculateTheRf)
{
	CHECK_EQUAL(Converter().ToRf(100e6), 100e6);
	CHECK_EQUAL((Converter{Converter::Mixing::SdrPlusLo, 9750e6}.ToRf(1000e6)), 10750e6);
	CHECK_EQUAL((Converter{Converter::Mixing::SdrMinusLo, 125e6}.ToRf(132e6)), 7e6);
	CHECK_EQUAL((Converter{Converter::Mixing::LoMinusSdr, 5150e6}.ToRf(1150e6)), 4000e6);
}

TEST(ConvertersAreReversible)
{
	using enum Converter::Mixing;
	for (const Converter::Mixing mixing : {None, SdrPlusLo, SdrMinusLo, LoMinusSdr})
	{
		const Converter converter = {mixing, 2400e6};
		CHECK_EQUAL(converter.ToTuner(converter.ToRf(433.92e6)), 433.92e6);
		CHECK_EQUAL(converter.IsMirroring(), mixing == LoMinusSdr);
	}
}

TEST(ConvertersDescribeThemselves)
{
	using Mixing = Converter::Mixing;
	CHECK_EQUAL(Converter().Describe(), "");
	CHECK_EQUAL((Converter{Mixing::SdrPlusLo, 9750e6}.Describe()), "RF = SDR + 9750 MHz");
	CHECK_EQUAL((Converter{Mixing::SdrMinusLo, 125e6}.Describe()), "RF = SDR − 125 MHz");
	CHECK_EQUAL((Converter{Mixing::LoMinusSdr, 10'600.5e6}.Describe()), "RF = 10600.5 MHz − SDR");
}
