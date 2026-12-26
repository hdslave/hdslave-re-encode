// SPDX-License-Identifier: LicenseRef-hdslave-Plug-in-1.0
//
// Bank files: thirty programs as text, in the format of the effect that docs/design.md names. They are read, never
// written, from Presets/re-encode/ beside the folder Plugins. Presets/ is the player's: an update of the plug-in
// replaces nothing there. [main]
#pragma once

#include "params.h"

#include <string>
#include <vector>

namespace reencode
{

struct BankFile
{
    double program[kPrograms][kProgramValues];
    char name[kPrograms][kNameSize];
    int current = 0;
};

// Null, or what is wrong. Programs that the file leaves out are blank.
const char* parseBank(const std::string& text, BankFile& bank);

// The folder, from the path of the .clap file, which clap_entry.init() is told. Where that is in no folder Plugins, Presets/
// stands beside the file.
void bankFolderBeside(const char* pluginPath);
const std::string& bankFolder();
std::vector<std::string> bankNames(); // without the end .p8bank, sorted
const char* loadBank(const std::string& name, BankFile& bank);

} // namespace reencode
