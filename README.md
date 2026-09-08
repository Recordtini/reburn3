# Reburn 3

<p align="center">
  <img src="https://github.com/reburndev/reburn3/blob/master/src/res/r3.png?raw=true">
</p>

Reburn 3 is a work-in-progress open-source reimplementation of *Burnout 3:
Takedown*. The long-term goal remains a portable, moddable PC codebase with no
emulator or compatibility-layer dependency.

## Current direction

The primary runtime now starts from the verified original Xbox executable. Its
x86 instructions, original game control flow, and statically linked RenderWare
3.6 code are retained while Xbox platform services are replaced at explicit,
checked boundaries.

This is intentionally different from recreating screens by eye or replaying
captured graphics commands. Reburn will not force menu/race state, substitute a
handwritten frontend, silently return success from missing kernel calls, or use
fallback assets as evidence that the game works.

The current direct-execution milestone can:

- parse and validate the exact NTSC-U 1.0 retail `default.xbe`;
- reserve the original 32-bit address range before Windows occupies it;
- map all 17 XBE sections at their original virtual addresses;
- install fail-closed boundaries for all 147 imported kernel ordinals; and
- apply the original section protection map without executing game code.

The import manifest distinguishes 129 function exports from 18 data exports;
unsupported data reads/writes fault on protected pages. The runtime also checks
28 RenderWare signatures/pointers and locates 12 callback slots, without
installing hooks whose calling conventions have not yet been verified.

It does **not** render the frontend or run gameplay yet. Xbox thread startup,
FS/TLS/SEH, kernel services, filesystem I/O, graphics, audio, input, networking,
and movie playback still need native implementations. The current executable is
a Windows/x86 research runtime, not yet the final portable reimplementation.

See [MIGRATION.md](MIGRATION.md) for the architectural boundary and milestones.

PC enhancement priorities are higher internal resolution, real widescreen and
high refresh with correct timing. HDR follows those priorities; none is active
in this image-preparation milestone.

## Why preserve RenderWare

Burnout's RenderWare implementation is statically linked into the XBE and much
of the game's behavior is built around its object model, pipelines, streaming,
and render lists. Reburn therefore keeps the original game and RenderWare logic
executing, then replaces the Xbox device/backend leaves with a native PC
renderer.

The first graphics target is the authentic frontend path:

```text
original game/UI code
  -> original RenderWare camera and render-list code
  -> checked RenderWare device + semantic Xbox D3D boundary
  -> native PC renderer
```

That preserves the real menus, state transitions, assets, animation, and draw
ordering. It also gives later source rewrites a behavioral reference instead of
requiring guessed replacements up front.

## Original game requirement

No copyrighted game files are included. The runtime currently accepts only this
known retail image:

- Title ID: `0x4541005B`
- File size: `4,308,992` bytes
- SHA-256: `9f497acd82adb8edfb72cc31aeeb35010b45d32b13a3f1fc6540717ff24d13f9`

Copy `reburn3.ini.example` to `reburn3.ini` beside the executable and point it
at your own original game folder, or pass `--xbe`/`--game-root` explicitly.

## Build

The original-code runtime requires a 32-bit Visual Studio 2022 build:

```powershell
cmake -S . -B build -A Win32 -DBUILD_TESTING=ON
cmake --build build --config Release --parallel
ctest --test-dir build -C Release --output-on-failure
```

The two runtime files must remain together:

- `build/Release/reburn3.exe` — tiny low-address, no-CRT loader;
- `build/Release/reburn3host.dll` — verified-XBE host runtime.

Safe non-execution checks:

```powershell
build\Release\reburn3.exe `
  --xbe "D:\path\to\Burnout 3\XBOX\default.xbe" `
  --verify-only

build\Release\reburn3.exe `
  --xbe "D:\path\to\Burnout 3\XBOX\default.xbe" `
  --prepare
```

`--verify-only` parses and authenticates the image. `--prepare` additionally
maps it and installs strict kernel boundaries, but does not call the original
entry point. Safe verification is the default when no mode is supplied.

The platform-neutral `reburn_core` and `reburn3-inspect` tool continue to provide
bounded Xbox path/catalog and XMV metadata parsing. The former Cxbx launcher and
movie experiment are retained only as an opt-in reference build:

```powershell
cmake -S . -B build-legacy -A Win32 -DREBURN_BUILD_LEGACY_CXBX=ON
```

They are not the main runtime and are not a completion baseline.

## Project standard

A milestone is reported at the strongest level actually tested:

- build/static analysis;
- parser or synthetic tests;
- verified original-data integration;
- mapped but not executed;
- original-code execution to a named boundary; or
- visible runtime behavior.

A successful compile, synthetic frame, replacement menu, or fallback clip is
not treated as original game execution.

## Support

If you'd like to help the original project continue, see
[MattKC's Patreon](https://www.patreon.com/mattkc),
[YouTube](https://www.youtube.com/mattkc), and
[Twitch](https://twitch.tv/mattkclive).
