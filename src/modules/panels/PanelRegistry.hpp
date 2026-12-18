// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "modules/IModule.hpp"
#include "modules/panels/IModulePanel.hpp"
#include "modules/panels/IPanelHost.hpp"

#include <map>
#include <memory>
#include <string_view>

namespace modules
{

// The panel keeps a reference to its module and to the host
using PanelFactory = std::unique_ptr<IModulePanel> (*)(IModule& module, IPanelHost& host);

// The panels of all kinds of modules. Filled once at startup.
class PanelRegistry final
{
public:
	// For all modules with this type
	void Add(std::string_view typeId, PanelFactory factory) { _factories[typeId] = factory; }
	// Null if that type has no panel
	std::unique_ptr<IModulePanel> Create(IModule& module, IPanelHost& host) const;

private:
	std::map<std::string_view, PanelFactory> _factories;
};

} // namespace modules
