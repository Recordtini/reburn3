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

Explicit execution probes have now also reached the original thread-creation
call, then executed original system-thread TLS initialization and uncontended
critical-section enter/leave. The latter enters the original start routine and
stops on the unsupported `XboxHardwareInfo` data read at `0x001D3F34` (ordinal
322). This is original-code execution evidence, not menu rendering.

The import manifest distinguishes 129 function exports from 18 data exports;
unsupported data reads/writes fault on protected pages. The runtime also checks
28 RenderWare signatures/pointers and locates 12 callback slots, without
installing hooks whose calling conventions have not yet been verified.

It does **not** render the frontend or run gameplay yet. Xbox thread startup,
FS/TLS/SEH, kernel services, filesystem I/O, graphics, audio, input,
and movie playback still need native implementations. The current executable is
a Windows/x86 research runtime, not yet the final portable reimplementation.

Offline play is the target. Networking is optional, deferred until the very end
if pursued at all; P2P and online multiplayer are not planned. If original startup
requires network-status calls, implement only verified offline/unavailable
responses needed for local play, not connectivity or fabricated online success.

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

## Windows renderer groundwork

The first native backend is D3D11, independent of Cxbx. `reburn_d3d11` currently
provides ordered offscreen indexed triangles, optional RGBA8 textures, point/linear
clamp sampling, straight-alpha blending and per-draw clipping, with an SDR RGBA8
target and CPU readback. It is not yet linked into the game host. Each probe call
creates a fresh device; this is a correctness slice, not the eventual frame loop.

The portable Im2D adapter copies bounded 28-byte guest vertices into owned clip-space
draw packets, preserves reciprocal W and ARGB color, and expands triangle lists,
strips and fans. The stride matches the original `0x001E6250` call at `0x001E6281`;
field layout also matches the bundled `RwD3D8Vertex` declaration. Its integer-center
to half-integer-center conversion follows the legacy Direct3D convention described
in [Microsoft's coordinate documentation](https://learn.microsoft.com/en-us/windows/win32/direct3d10/d3d10-graphics-programming-guide-resources-coordinates).
Xbox-specific raster offsets and actual game output still require validation.

`reburn_d3d11_pixels` checks every pixel of synthetic geometry at 64x48 and
1920x1080 using WARP, including guest-format decoding into the backend. Run
`build/Release/reburn_d3d11_tests.exe --hardware` for the same hardware-device check.
Neither command reads or executes the game. This proves native target resolution,
**not** game widescreen, game rendering, or high-refresh timing.

Synthetic tests additionally check texture orientation, filtering, transparency,
draw ordering, clipping and state changes. Frames are validated before GPU uploads;
unknown states, malformed textures and nonfinite vertices are rejected.

Xbox texture decoding, guest blend/depth state translation, Xbox shaders and
original-call integration are still missing. The frontend also uses semantic Xbox D3D calls outside the
public Im2D callbacks; installing Im2D hooks alone will not render it. No guessed
hooks or handwritten menu are introduced by this backend.

The next playable milestone is the original interactive menu. This requires both
original thread/platform startup and authentic draw submission integration; the
renderer tests are not a substitute for either. There is no menu-capable native
EXE yet, and networking is not part of reaching this milestone.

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

Opt-in execution diagnostics (these do execute original instructions):

```powershell
build\Release\reburn3.exe --execute-entry-to-thread-bootstrap
build\Release\reburn3.exe --execute-system-thread-to-boundary
```

The second probe checks and temporarily redirects exactly three early FS MOV
instructions into private guest state, then restores their original bytes. It
keeps the Windows exception chain untouched. It requires an empty original TLS
callback list and an inaccessible next kernel-data boundary; it cannot run an
arbitrary guest thread. Contended locks, general FS/TLS, and guest exception
dispatch remain unsupported. Original game files on disk are not patched.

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
