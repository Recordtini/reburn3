# Reburn 3 migration direction

Reburn remains an incremental, source-level reimplementation that uses Cxbx to
run every game subsystem which has not yet been replaced. A change only counts
as progress when the normal Burnout 3 boot still works after it is applied.

## Useful material from the recomp work

- XBE parsing, section layout, function discovery, and named-address evidence.
- Original-data format research for TXD, streamed track data, BGV, and AWD.
- Small algorithms that can be separated from the recomp's custom D3D, APU,
  kernel, and emulated-memory layers and validated against original assets.
- XboxRecomp tooling for disassembly and call-graph investigation.

## Material that does not belong in Reburn

- Generated translated functions or the global emulated-register state.
- Stubbed kernel/D3D calls and forced game-state transitions.
- The replacement frontend, captured push-buffer replay, or guessed renderer.
- Claims based only on a successful compile or a synthetic frame.

## Migration order

1. Keep the existing Cxbx launch and game boot as the regression baseline.
2. Identify the exact supported XBE before installing address-based hooks.
3. Replace blind writes with named, reversible, logged patches.
4. Port asset parsers as platform-independent libraries with fixture tests.
5. Hook one game subsystem at a time and compare it with the original runtime.
6. Remove a Cxbx dependency only after the replacement passes the same boot and
   gameplay path that the original subsystem handled.

The first slice implements steps 2 and 3 structurally: the known NTSC-U address
profile is centralized, writes use protected patching with instruction-cache
flushes, and injection no longer stops on a debug message box.

The later RenderWare `CB3GraphicsManager` replacement is deliberately disabled
by default. The November 2023 release that reaches the original game UI only
installs the six boot patches; enabling the replacement currently introduces a
null-address crash on the tested setup. It can be built for isolated development
with `-DREBURN_REPLACE_GRAPHICS_MANAGER=ON`, but must pass the normal boot path
before becoming the default.

## First portable subsystem seam: assets and movies

`reburn_core` now owns host-independent Xbox path normalization, safe
case-insensitive resolution, deterministic install catalogs, bounded XMV v2/v4
metadata parsing, and movie playback policy. `reburn3-inspect` exercises this
code directly against an original game folder without loading Cxbx.

The launcher derives the disc root from the selected `default.xbe`, excludes
unrecognized top-level folders from the live catalog, validates the stock short
fallback movie, and publishes a small inherited launch configuration. The
injector performs no filesystem scan under loader lock.

For the supported NTSC-U 1.0 image, `sub_000151D0` indexes a 129-entry XMV path
table at `0x00383600` and a matching external `movie.xwb` cue table at
`0x00383808`. The adjacent flags table at `0x00383A10` marks IDs 26
(`Tracks/_FEMain.xmv`), 34 (`ovid/credits.xmv`), and 82-128 (track movies) as
full-loop playback. Reburn checks the exact XBE SHA-256, original boot bytes,
lookup instruction, table shapes, strings, loop flags, cue values, and sentinels
before updating them. Only the 80 finite IDs are redirected to the stock silent
3.634-second `D:\ovid\englis30.xmv` and cue 36 (the game's explicit no-audio
sentinel); original game files are never renamed or overwritten.

This moves discovery, path mapping, XMV container parsing, and movie selection
policy outside Cxbx. An opt-in development bridge (`REBURN_MOVIE_MODE=native`)
now validates one finite XMV, decodes it with an external FFmpeg process, and
composites BGRA frames in a launcher-owned overlay. The selected movie's
external `movie.xwb` cue is muted; looping movies, XWB parsing, and every other
game subsystem remain Cxbx-owned. The bridge has standalone decoder/probe and
build coverage, but it still needs a normal in-game smoke test before it can
replace the compatibility-layer movie path or be enabled by default.

## Display and timing boundary

The launcher now has a platform-neutral display profile and aspect-fit math.
`reburn3.ini` beside the launcher can specify `width=1920`, `height=1080`, and
`aspect=16:9` for a native-size PC client window; the default profile still
preserves the original 4:3 surface. Environment variables remain a fallback
when no INI exists. The old absolute-address display writes remain disabled
because they were not a verified renderer/timing seam. A `FramePacer` utility uses
steady-clock/integer rational arithmetic for future native loops and for fixed
rate media timestamps; it is deliberately not used to rewrite the game's XDK
vblank or simulation clock.

True high-FPS gameplay requires the native renderer to own D3D present and the
simulation clock, with fixed-step or measured-step game logic validated against
the original. Until that boundary is ported, a configured FPS cap is recorded
as a PC profile but Cxbx remains responsible for the actual game cadence.
