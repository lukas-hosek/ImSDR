// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "dsp/Converter.hpp"
#include "modules/Band.hpp"

#include <string>

namespace modules
{

// A module that can be put on a frequency. The engine keeps its band inside the SDR's span. Radios, decoders and the
// recorder's slice look and behave the same in the spectrum and on the second dial.
class ITunable
{
public:
	virtual ~ITunable() = default;

	virtual Band GetBand() const = 0;
	// With the converter that the frequency was calculated with: the module compares its own frequency with that of the
	// blocks at the tuner, because those that are still in the queue may come from before a change.
	virtual void SetCenter(double hz, const dsp::Converter& converter) = 0;
	// False while tuning would damage a recording. SetCenter() is ignored then, and the module needs the SDR lock too,
	// see IRecordable, so the converter can't change behind its back.
	virtual bool CanTune() const { return true; }

	// Hz: the grid that a drag or a click in the spectrum snaps to
	virtual double SnapStep() const = 0;
	// Whether its edges can be dragged in the spectrum. Not where the width is fixed, as in WFM.
	virtual bool CanSetEdges() const = 0;
	// offset: from the centre. Limited to what the module allows; where both edges are the same, both move.
	virtual void SetEdge(BandEdge edge, double offset) = 0;
	// On the spectrum's tag, after the number: "USB"
	virtual std::string ShortLabel() const = 0;
};

} // namespace modules
