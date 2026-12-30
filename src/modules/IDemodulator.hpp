// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "dsp/BlockStream.hpp"
#include "modules/IModule.hpp"

namespace modules
{

class IDemodulator : public IModule
{
public:
	virtual int Number() const = 0; // on the spectrum tag and the collapsed sidebar's icon
	virtual std::string Title() const = 0; // "RADIO 1": of its window, and beside the dial that tunes it
	virtual void SetInput(dsp::BlockStream* dspStream) = 0; // null: no source
};

} // namespace modules
