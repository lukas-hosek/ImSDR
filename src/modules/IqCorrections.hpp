// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "modules/IIqSource.hpp"

#include <string>
#include <string_view>

namespace modules
{

// What the front-end corrects in the samples of a source. A part of each source's settings.
struct IqCorrections
{
	bool dcBlock = false;
	bool iqBalancer = false;

	// For the description of a recording: ", DC block, IQ balancer". Empty if the stream has the samples as received
	std::string Describe(IqStreamKind stream, int decimation) const;
	// Whether such a description tells of the balancer
	static bool IsBalanced(std::string_view description);

	bool operator==(const IqCorrections&) const = default;
};

// In the description of a slice, which can't be balanced later: its images are mirrored around the centre of the span
inline constexpr std::string_view kSliceDescription = "cut out of a span of";

} // namespace modules
