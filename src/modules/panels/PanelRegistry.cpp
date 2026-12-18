// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "modules/panels/PanelRegistry.hpp"

namespace modules
{

std::unique_ptr<IModulePanel> PanelRegistry::Create(IModule& module, IPanelHost& host) const
{
	const auto factory = _factories.find(module.TypeId());
	return factory != _factories.end() ? factory->second(module, host) : nullptr;
}

} // namespace modules
