// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "audio/Mixer.hpp"
#include "modules/IModule.hpp"
#include "support/FakeAudioOut.hpp"

namespace test
{

// What modules get from the app
struct TestContext
{
	FakeAudioOut audioOut;
	audio::Mixer mixer{audioOut};
	modules::ModuleContext context{.mixer = mixer};
};

} // namespace test
