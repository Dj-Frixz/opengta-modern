# OpenGTA Modern

[![Built for gasm](https://gasm.emdzej.pl/badge/built-for-gasm-flat.svg)](https://gasm.emdzej.pl)

OpenGTA Modern is an unofficial fork of [OpenGTA](https://github.com/emdzej/opengta)
with a Windows x64 preview. It adds widescreen and a smoother driving camera,
keyboard and mouse controls, Xbox controller support, an in-game city map and
Navigator, and mission checkpoints. The launcher also offers a Classic mode with
the original 4:3 framing and camera.

See [START-HERE.txt](START-HERE.txt) for setup, [MAP-CONTROLS.txt](MAP-CONTROLS.txt)
for the map, and [CHANGELOG.md](CHANGELOG.md) for changes. The Windows bundle
requires the original game data from your own copy. Earlier OpenGTA City Map
builds use the same game data and save locations.

## Upstream engine

A from-scratch, portable reimplementation of **Grand Theft Auto** (DMA Design, 1997) in C11, based on the
Windows version of the game. It runs as `opengta.wasm`, a module for the
[gasm](https://gasm.emdzej.pl) WebAssembly game runtime (macOS, Linux, Windows, browser). It contains no
original code, assets or data: it reads the data files, and the tables of the original game program,
from your own copy of the game.

**Status: early.** The whole single-player game runs: the intro movie, the menus, and the three cities
with traffic, police, trains, explosions, the HUD and the mission script. Whole missions haven't been
played through and compared with the original yet, so expect differences and bugs. Details: [opengta.emdzej.pl/guide/status](https://opengta.emdzej.pl/guide/status).

How the game is designed and how it works, for anyone who wants to build one like it:
[How GTA works](https://opengta.emdzej.pl/guide/theory).

## High resolution and skins

Optional additions that aren't part of the original: `--param hires=2|3|4` renders the game, HUD and menus
at up to 2560x1920 (the game itself runs unchanged underneath), `--param upscale=xbr` upscales the
original art, and `--param skin=<name>` layers your own replacement art over it. See
[High resolution](https://opengta.emdzej.pl/hires) and [Creating a skin](https://opengta.emdzej.pl/howto/create-a-skin).

## Game data

OpenGTA uses the Windows version of Rockstar's 2002 re-release (`GTAINSTALLER.zip`). It reads either the installed game
folder (with `GTADATA/` and `WINO/`) or the unzipped installer (`data1.cab`, `data2.cab`, ...): no need to run
the Windows setup.

## Build

```sh
tools/fetch-gasm-sdk.sh
cmake -S . -B build-gasm -DOPENGTA_PLATFORM=gasm -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_TOOLCHAIN_FILE=.deps/gasm-c-sdk/cmake/gasm-toolchain.cmake -DWASI_SDK_PREFIX="$PWD/.deps/wasi-sdk"
cmake --build build-gasm -j                 # -> build-gasm/opengta.wasm
gasm-run build-gasm/opengta.wasm --asset-dir <GTA folder or unzipped installer>
```

Native build (tools and headless tests): `cmake -S . -B build && cmake --build build -j`.

## License

OpenGTA is free software under the [GNU GPL v3](LICENSE). Grand Theft Auto is © 1997 DMA Design / Rockstar
Games; OpenGTA contains none of its code or assets and is not affiliated with them.
