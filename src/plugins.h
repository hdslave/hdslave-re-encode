// SPDX-License-Identifier: MIT
//
// What the .clap file hands out.
#pragma once

#include <clap/clap.h>

namespace reencode
{

extern const clap_plugin_descriptor_t kDescriptor;
extern const clap_preset_discovery_factory_t kPresetDiscoveryFactory;
const clap_plugin_t* createPlugin(const clap_host_t* host);

} // namespace reencode
