// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "dsp/StreamReader.hpp"

#include <cstdint>

namespace modules
{

// The part of a module that works on samples. Everything here runs on the module's processing thread.
// Tests call it directly, with no thread and no source.
class IBlockProcessor
{
public:
	virtual ~IBlockProcessor() = default;

	// Before StreamStarted(), before each block, and after Wake() and SetInput()
	virtual void ApplySettings() = 0;
	// The only place that may allocate
	virtual void StreamStarted(const dsp::StreamInfo& stream) = 0;
	virtual void Process(const dsp::Block& block) = 0;
	// So many are missing before the next block, wherever they were lost
	virtual void SamplesLost(uint64_t count) = 0;
	// Also when the module closes or changes its input: that counts as Stopped.
	// After Restarting it comes a second time, with Stopped, if no other run follows after all.
	virtual void StreamEnded(dsp::RunEnd end) = 0;
};

} // namespace modules
