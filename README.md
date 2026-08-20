# Reburn 3

<p align="center">
  <img src="https://github.com/reburndev/reburn3/blob/master/src/res/r3.png?raw=true">
</p>

A work-in-progress open source reimplementation of *Burnout 3: Takedown*.

## Goals

**Reburn 3** is a faithful recreation of *Burnout 3: Takedown* via reverse engineering the original game. It is not intended to be a byte-accurate decompilation, it is more akin to a rewrite (hence "open source reimplementation"). The code will be ported to use platform-independent libraries, and support high resolutions and frame rates.

<p align="center">
  <img src="https://github.com/reburndev/reburn3/blob/master/img/ss1.png?raw=true">
</p>

The ultimate goal is to allow the Burnout community to easily expand and modify the game, adding content or running the game on new hardware.

## Method

Reburn 3 is currently playable on Windows (and Wine) utilizing [Cxbx-Reloaded](https://github.com/Cxbx-Reloaded/Cxbx-Reloaded) as a compatibility layer (see [Proof of Concept](https://github.com/reburndev/reburn3/releases/tag/proof-of-concept)). Eventually, as the game becomes fully reimplemented, it will become a fully portable/independent codebase with no dependency on any compatibility layers, however that will be fairly late in the process.

## Current architecture

Reburn now has a platform-neutral `reburn_core` library for the first pieces of
that migration:

- safe Xbox `D:` and `\Device\CdRom0` asset-path mapping;
- deterministic, case-insensitive game-asset catalogs;
- bounded XMV v2/v4 container and frame metadata parsing; and
- movie classification/policy that distinguishes finite cinematics from the
  looping frontend, credits, and track movies.

The Windows launcher validates the selected game tree and the supported NTSC-U
1.0 `default.xbe` before Cxbx starts. By default, Reburn redirects the game's 80
finite movie path-table entries to the stock silent `ovid/englis30.xmv` clip and
sets their separate `movie.xwb` cue entries to the game's no-audio sentinel.
The original files remain unchanged, while `_FEMain.xmv`, credits, and all track
movies retain their original looping paths and cue policy. Set
`REBURN_MOVIE_MODE=original` before launching to disable both redirects.

The default path is still an incremental compatibility-layer boundary. Cxbx owns
XBE execution, game filesystem calls, XMV video decoding/rendering,
`movie.xwb` audio, graphics, input, and all game code which has not been
reimplemented. See [MIGRATION.md](MIGRATION.md) for the replacement order.

An opt-in native movie bridge is now available for development. Set
`REBURN_MOVIE_MODE=native`, `REBURN_FFMPEG_PATH` to an FFmpeg executable, and
optionally `REBURN_NATIVE_MOVIE_ID` (the default is finite movie ID 19). The
launcher validates the selected XMV, decodes it through FFmpeg, and displays
BGRA frames in a sibling overlay while the injected x86 hook supplies the game
movie lifecycle. This is intentionally not the default: only the selected
finite movie is bridged, looping movies and the rest of the game remain
Cxbx-owned, and a full in-game smoke test is still required before removing
the compatibility-layer movie path. The decoder can be exercised without
booting the game:

```powershell
build\Release\reburn3-movie-probe.exe `
  --ffmpeg "C:\path\to\ffmpeg.exe" `
  --input "D:\path\to\Burnout 3\XBOX\ovid\englis30.xmv"
```

## Build

Configure a 32-bit Windows build with Visual Studio 2022:

```powershell
cmake -S . -B build -A Win32 -DBUILD_TESTING=ON
cmake --build build --config Release --parallel
ctest --test-dir build -C Release --output-on-failure
```

`build/Release` contains the launcher, injection DLL, and native inspector. The
portable core, inspector, and tests also build without the Windows launcher on
non-Windows hosts.

Inspect an original game folder without starting Cxbx:

```powershell
build\Release\reburn3-inspect.exe --game-root "D:\path\to\Burnout 3"
```

Add `--json` for machine-readable output. No original game assets or generated
movie files are stored in this repository.

## PC display profile (no game boot required to configure)

Copy `reburn3.ini.example` to `reburn3.ini` beside `reburn3.exe`. The
compatibility-safe default, used when no INI exists, remains 640x480 with a 4:3
child surface. A 1080p widescreen profile looks like this:

```ini
[display]
width=1920
height=1080
aspect=16:9
fullscreen=false
vsync=true
fps_cap=144
```

`fullscreen=true` selects a borderless monitor-sized window. `aspect=4:3`
pillarboxes a legacy game surface inside a wide client; `16:9` fills a 16:9
surface; and `stretch` opts into scaling without aspect preservation. Width and
height are bounded to safe PC ranges and must be provided together.
`fps_cap=0` leaves the future native present backend uncapped/backend-defined.

This profile currently controls the Reburn launcher window and child layout.
It does not patch Cxbx's XDK vblank, simulation clock, or D3D present interval,
and the game's compatibility-layer path therefore remains timing-bound by Cxbx
and the original 60 Hz assumptions. The validated FPS value is a native-renderer
configuration seam, not a claim that the current Cxbx build already runs the
game simulation at 120/144/240 Hz. Environment variables with the old
`REBURN_WIDTH`, `REBURN_HEIGHT`, `REBURN_ASPECT`, `REBURN_FULLSCREEN`,
`REBURN_VSYNC`, and `REBURN_FPS_CAP` names remain available when no INI is
present for automation. The native movie bridge likewise keeps the source XMV
cadence at 30 fps; a faster monitor must not duplicate movie frames.

## Support

If you'd like to help this project continue, I have a [Patreon](https://www.patreon.com/mattkc), and also regularly show progress of my work on [YouTube](https://www.youtube.com/mattkc) and [Twitch](https://twitch.tv/mattkclive).
