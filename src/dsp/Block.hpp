// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "base/AlignedBuffer.hpp"
#include "base/RefCounted.hpp"
#include "dsp/Converter.hpp"

#include <chrono>
#include <complex>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

namespace dsp
{

class BlockPool;

enum class SampleFormat
{
	Ci8,
	Cu8,
	Ci16,
	Cf32
};

// Of one complex sample
int BytesPerSample(SampleFormat format);
std::string_view NameOf(SampleFormat format); // "ci8"

struct BlockInfo
{
	uint64_t firstSample = 0; // running count since the run started
	double centerFrequency = 0; // Hz, RF at the antenna
	std::chrono::system_clock::time_point time; // when the first sample was received, not when a file is played
	bool retuned = false; // the first block after the tuner got another frequency
	bool readjusted = false; // the first block after another gain or filter, if the source has an IQ balancer
	bool samplesLost = false; // the hardware lost samples around here; how many is unknown
	bool jumped = false; // the user moved the player to another position before this block

	// What the recorder needs for its metadata
	bool dcBlocked = false;
	bool mirrored = false; // raw blocks only: the recorder swaps I and Q as it writes them
	Converter converter; // already applied to centerFrequency; only for the file's description
};

// IQ samples, shared by all consumers of a stream. Never changes after it is published.
// Returns to its pool with the last reference.
class Block final : public base::RefCounted
{
public:
	Block(BlockPool& pool, size_t capacityBytes);

	const BlockInfo& Info() const { return _info; }
	SampleFormat Format() const { return _format; }
	int SampleCount() const { return _sampleCount; }
	std::span<const std::byte> Bytes() const;
	std::span<const std::complex<float>> Samples() const; // Cf32 only

	// The producer fills the block with these before it publishes it. The samples are left as they were.
	void Prepare(const BlockInfo& info, SampleFormat format, int sampleCount);
	std::span<std::byte> WritableBytes();
	std::span<std::complex<float>> WritableSamples(); // Cf32 only

private:
	friend class BlockPool;

	void OnUnreferenced() const noexcept override;

	BlockPool& _pool;
	BlockInfo _info;
	SampleFormat _format = SampleFormat::Cf32;
	int _sampleCount = 0;
	base::AlignedBuffer<std::byte> _data;
	mutable const Block* _nextFree = nullptr; // used by the pool while nobody holds the block
};

using BlockRef = base::Ref<const Block>;

} // namespace dsp
