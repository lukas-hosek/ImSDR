// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "base/AlignedBuffer.hpp"
#include "support/Test.hpp"

#include <complex>
#include <cstdint>

TEST(BufferIsAlignedAndZero)
{
	base::AlignedBuffer<std::complex<float>> buffer(1001);
	CHECK_EQUAL(reinterpret_cast<uintptr_t>(buffer.Data()) % base::kCacheLineSize, 0u);
	CHECK_EQUAL(buffer.Size(), 1001u);
	CHECK(std::ranges::all_of(buffer.Span(), [](std::complex<float> value) { return value == 0.0f; }));

	buffer[1000] = 1.0f;
	const std::complex<float>* const data = buffer.Data();
	buffer.Reset(1001);
	CHECK(buffer.Data() == data);
	CHECK(buffer[1000] == 0.0f);

	buffer.Reset(0);
	CHECK(buffer.Span().empty());
}

TEST(BufferCanBeMoved)
{
	base::AlignedBuffer<int> first(10);
	first[3] = 7;
	const base::AlignedBuffer<int> second = std::move(first);
	CHECK_EQUAL(second[3], 7);
	CHECK(first.Span().empty());
	first.Reset(10);
	CHECK_EQUAL(first[3], 0);
}
