// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "modules/IqCorrections.hpp"

namespace modules
{

constexpr std::string_view kBalancerDescription = ", IQ balancer";

std::string IqCorrections::Describe(IqStreamKind stream, int decimation) const
{
	// Only the decimation takes the Record stream through the front-end
	if (stream == IqStreamKind::Record && decimation == 1)
		return {};
	std::string description = dcBlock ? ", DC block" : "";
	if (iqBalancer)
		description += kBalancerDescription;
	return description;
}

bool IqCorrections::IsBalanced(std::string_view description) { return description.contains(kBalancerDescription); }

} // namespace modules
