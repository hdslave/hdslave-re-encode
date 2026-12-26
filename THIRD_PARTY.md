# Work by others

re:encode's own code, programs, panel and texts are under the hdslave Plug-in License 1.0 in `LICENSE.txt`. The files below keep
their own licences:

| Part | Where | Licence |
|---|---|---|
| CLAP headers, by Alexandre Bique | `external/clap/` | MIT, `licenses/clap-MIT.txt` |
| sp16plugins headers, plug-in plumbing, canvas, build files and tools | `external/sp16plugins/`, `src/plugin_base.*`, `src/canvas.*`, `src/entry.cpp`, `src/plugins.h`, `CMakeLists.txt`, `cmake/`, `tools/`, `tests/host.h`, `tests/measure.h`, `package.sh` | MIT, `licenses/sp16plugins-MIT.txt` |
| Departure Mono, by Helena Zhang: its letters, as dots | `src/font.h` | SIL Open Font License 1.1, `licenses/OFL-departure-mono.txt` |
| GNU C++ library and libgcc, linked in | the unit build | GPL-3.0 with the GCC Runtime Library Exception |

## The effect it learned from

re:encode's controls and signal path follow Permut8, an effect plug-in by Sonic Charge (NuEdge Development).
What it does was taken from public documents:

- the Permut8 user guide, linked from <https://soniccharge.com/permut8>;
- the text of the firmware SDK, <https://github.com/malstrom72/permut8-firmwares-sdk>, which is under the BSD 2-Clause
  licence;
- published reviews.

**Facts only.** re:encode contains no code, sound, preset, text or picture from Permut8 or its SDK. It reads the text files that
Permut8 saves its banks in, and so contains the key words of that format. It was not compared with a running copy. re:encode is not made, endorsed or supported by Sonic Charge, whose names are used here and in `docs/design.md`
only to say where the facts come from. The plug-in, its programs
and its panel do not show them.
