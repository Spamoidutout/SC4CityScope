# CityScope 1.1.0

by **Spamoidutout** - https://community.simtropolis.com/profile/740965-spamoidutout/

A SimCity 4 DLL plugin that shows the neighboring cities around the city you play, in high definition, at every zoom of the game. It photographs the cities of your region once (afterwards only the ones that changed) and draws them around your city, so your city no longer floats in the void. Hover a neighbor with the query tool to see its name, click it to go there. It can also build an html map of the whole region.

The player's guide (installation, commands, settings, known limits) is `dist/README.txt`, shipped in the release ZIP.


## Requirements

- SimCity 4 Deluxe / Rush Hour, **version 1.1.641**, on Windows.


## Installation

Download the ZIP of the latest release (Releases, on the right of this page) and follow its `README.txt`: `CityScope.dll`, `CityScope.ini` and `CityScope.dat` go to the root of your Plugins folder.


## Verifying a release

Every release ZIP is built by GitHub from this repository, on GitHub's own servers, and attested thanks to [sc4-dll-actions](https://github.com/memo33/sc4-dll-actions) by memo33. With the [GitHub CLI](https://cli.github.com/):

    gh attestation verify CityScope-v1.1.0.zip --repo Spamoidutout/SC4CityScope \
      --deny-self-hosted-runners --signer-repo memo33/sc4-dll-actions \
      --signer-digest a2b19afc2acfaf78bc23191c019955022725e514

The attestations are also listed on https://github.com/Spamoidutout/SC4CityScope/attestations.


## Building from source

No Visual Studio and no Windows SDK are needed, only LLVM (`clang-cl`, `lld-link`, `llvm-rc`, `llvm-dlltool`) and Python 3, on Linux:

    LLVM=20 ./build.sh        builds build/CityScope.dll (LLVM=20: the tools are named clang-cl-20, lld-link-20, ...)

The release build uses LLVM 20 on Ubuntu (`.github/workflows/build.yaml`). The DLL is built without the C runtime or the C++ standard library, using the 32-bit MSVC ABI of the game; `build.sh` also makes a test build in `build/bench/`, never shipped.

- `src/`: the plugin. `viewer/viewer.html` (the html map) and `dist/CityScope.ini` (the default settings) are embedded into the DLL by `tools/embed_viewer.py`.
- `dist/`: the files of the release ZIP besides the DLL. `CityScope.dat` holds the plugin's windows, menu and icons; it is committed as built.
- `ui/`: the scripts that made `CityScope.dat` and the menu icons. `make_dialog.py` also needs pictures taken from the game (its dialogs and background), which are not in this repository.
- `tools/`: `gen_ifaces.py` (makes `src/sc4_ifaces.h` from the gzcom-dll headers), `check_sigs.py` (checks the game code the DLL relies on against your own copy of the game's executable, given in `SC4_EXE`), `dbpf_read.py`, `re/` (reverse engineering helpers), `def/` (import definitions of the Windows DLLs).


## Credits

- **Spamoidutout**: author.
- **memo33**: [sc4-dll-actions](https://github.com/memo33/sc4-dll-actions), the attested build of the releases.
- **gzcom-dll**, the SimCity 4 DLL SDK by Nelson Gomez, Nicholas Hayes and contributors (https://github.com/nsgomez/gzcom-dll). The interface declarations used by this plugin are derived from it.
- **stb_image / stb_image_write** by Sean Barrett (public domain or MIT).
- **hde32** from MinHook by Tsuda Kageyu (BSD 2-clause).


## License

GNU Lesser General Public License, version 2.1 or later. See `LICENSE.txt`. The code in `third_party/` keeps its own license.


## Changelog

**1.1.0**:
- The cities of the northern row of a region get their neighbors too.
- A right click on the mayor button goes round three views: full view, haze (the neighbors paler and bluish, `NeighborHaze`) and CityScope off.
- Far less memory for the neighbors: their textures compressed (DXT1 / DXT5: an eighth to a quarter of the memory), the empty parts of their pictures left out, up to 1 km beyond the city at zoom 3, no picture loaded while less than 400 MB is left to the game (`NeighborTextures`, `NeighborShownZoomOnly`, `NeighborDistanceZoom3`, `NeighborMemoryFloor`). The compression uses the computer's cores (`AllCores`).
- From zoom 3 on, the camera is kept near the city.
- "Save, photograph and go" works at night too: the city is saved, then photographed as the cities of a region are, by day.
- Quitting: CityScope's windows are closed as the game closes its own. If the game still runs 8 s after its last shutdown step, CityScope notes in its log where it is stuck and ends it (`ExitGuard`).

**1.0.0**: first release.
