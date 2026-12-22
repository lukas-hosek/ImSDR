// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "modules/sources/sdr/ISdrLibrary.hpp"

namespace modules
{

// Makes a device's calls for the settings that have changed, and none any more once one has failed
class SdrCalls final
{
public:
	// The device knows none of the settings yet: they all count as changed
	explicit SdrCalls(bool isFirstTime) : _isFirstTime(isFirstTime) {}

	template <class Call>
	void MakeIf(bool hasChanged, const Call& call)
	{
		if (_isFirstTime || hasChanged)
			Make(call);
	}

	template <class Call>
	void Make(const Call& call)
	{
		if (_result)
			_result = call();
	}

	const SdrResult& Result() const { return _result; }

private:
	const bool _isFirstTime;
	SdrResult _result;
};

} // namespace modules
