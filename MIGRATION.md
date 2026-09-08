# Original-code runtime and native backend migration

The long-term goal remains a portable source reimplementation of Burnout 3.
The current Windows/x86 runtime is an intermediate step: load the verified
original executable, preserve its game and RenderWare control flow, and replace
Xbox platform services at identified boundaries. It is not yet the finished
independent codebase.

## Current evidence

The runtime parses the supported retail XBE, maps its 17 sections at their
original addresses, prepares its 147 kernel imports, and applies section
protections. `--verify-only` and `--prepare` do not execute game instructions.
Eight Win32 test suites pass, including synthetic kernel-call and data-fault
boundaries. The real-image map-only check passes. Verification also checks all
147 canonical import identities and 28 RenderWare signatures/pointers, locating
12 candidate callback slots without installing hooks.

The explicit entry-to-thread-bootstrap mode is experimental and has not been
executed. No original RenderWare initialization, frontend rendering, or gameplay
has been demonstrated by this runtime. Game launches remain outside the current
validation pass.

## Original code and replacement boundaries

Burnout's RenderWare 3.6 implementation is statically linked into the XBE. Keep
its object model, cameras, worlds, atomics, materials, streams, and game-facing
control flow. The native renderer will implement the Xbox device callbacks and
the semantic graphics operations reached by Criterion's render-list code.

The original frontend also reaches Xbox D3D operations through Criterion's
render-list flush, bypassing RenderWare's public Im2D callbacks. Replacing only
the Im2D table cannot cover that path. Every interception therefore needs exact
binary evidence and a verified calling convention before installation.

The target flow is:

```text
original game and frontend update
  -> original RenderWare camera/render-list code
  -> verified device and semantic graphics boundaries
  -> native PC renderer and presentation
```

No replacement menu, forced race state, captured push-buffer replay, empty
translated function, or fallback asset is accepted as original game behavior.
Unsupported platform operations must stop with useful diagnostics.

## Windows image layout

A tiny no-CRT `reburn3.exe` reserves low addresses through a 128 MiB PE section.
It transfers control to `reburn3host.dll`, based at `0x10000000`. The host can
then map the original XBE over the disposable loader at
`0x00010000-0x00778200`. It must terminate the process rather than return through
the overwritten loader.

Windows import, debug, constant and resource metadata is placed above the low
placeholder and checked for overlap before mapping. A process accepts only one
mapped image; a second mapping attempt requires a fresh process.

The shared base address contains either the host's PE header or the guest's XBE
header. Raw copies switch between them at execution boundaries. This mechanism
has synthetic coverage; it does not by itself establish correct guest exception
dispatch, concurrent execution, Xbox FS/TLS, or thread startup.

## Work sequence

1. Validate the supported XBE, section layout, imports, and graphics boundary
   metadata through read-only and map-only checks.
2. Validate the original entry's first `PsCreateSystemThreadEx` request, stopping
   before starting the guest thread.
3. Implement the Xbox per-thread environment, FS/TLS, stack and exception
   handling, then the platform services reached by original startup. Use one
   canonical import manifest for names and function/data kinds; verify each
   function ABI separately before implementing it.
4. Reach original RenderWare initialization and original frontend draw
   submissions. Install only checked callbacks and semantic graphics hooks.
5. Render those submissions through a native PC backend, then advance into a
   race. Resolve original texture formats, resource lifetimes, shader semantics,
   depth/blending, and render ordering against live original behavior.
6. Replace filesystem/streaming, input, audio and movies. FFmpeg remains a useful
   decoder behind the original movie lifecycle; external XWB soundtracks require
   a separate audio path.
7. Replace original x86 subsystems with portable source in measured increments.
   Keep the original execution path as a behavioral reference until it is no
   longer needed.

True widescreen, higher internal resolution, and high refresh presentation need
the native backend and verified camera/UI behavior. Higher simulation rates
need separate timing work. An INI value alone does not establish either feature.

## PC enhancement priorities

The first playable target is the original interactive frontend/menu, not a race
or a synthetic renderer window. The D3D11 frame path now supports normalized
RGBA8 textures, straight-alpha composition, point/linear clamp sampling, ordered
submissions and scissoring. This remains disconnected from guest execution.

The startup blocker is concrete: the original system routine at `0x001D1818`
reads `fs:[0x28]` at `0x001D1828`, then dereferences the thread TLS pointer at
offset `0x28`. The start routine at `0x001D2793` also reads `fs:[0x20]` and
`fs:[4]` before calling `0x00156400`. Those original reads cannot safely run
against Windows' native thread layout. Establish and synthetically validate
the guest thread environment and host/guest exception transitions before
enabling general startup; do not skip these routines to force the menu.

The bounded system-thread probe now executes the early TLS setup and uncontended
critical-section operations using three temporary, byte-checked FS MOV redirects.
It reaches original `0x001D3F34`, which faults on `XboxHardwareInfo` ordinal 322.
This does not implement general thread execution. The next XAPI initializer at
`0x001D3F2F` selects Xbox-kernel hotpatch addresses, uses CLI/STI, and can call
`0x001D3ECB`, which reads the Xbox kernel PE at `0x8001003C`. Simply inventing a
hardware/version value will not provide a native PC implementation. This
platform-initialization routine needs a source-level native equivalent together
with the process/thread and memory services its subsequent initialization uses.

Networking is excluded from the playable-build work sequence. It is optional
end-stage work, if pursued at all, and no P2P/online multiplayer is planned.
Only ABI-verified offline/unavailable status handling required by original local
startup belongs in the platform-service work; do not implement connectivity or
report successful online operations to bypass missing functionality.

After original scenes render correctly, prioritize higher internal resolution,
real widescreen camera projection with correct UI placement, and high refresh
presentation with verified simulation timing. Preserve the original simulation
cadence unless its update logic is proven independent of frame count; investigate
render interpolation before changing physics cadence.

HDR follows those features. Plan explicit color spaces and floating-point scene
buffers into the renderer, then implement and validate SDR and HDR tone mapping.
Original SDR assets and clipped shader lighting require careful adaptation;
an HDR swapchain alone is not an HDR lighting pipeline. None of these enhancements
is active in the current preparation-only milestone.

## Prior work

The portable asset catalog, path mapping, XMV metadata and display/timing helpers
remain useful tested components. The legacy Cxbx launcher and movie bridge can
be built with `REBURN_BUILD_LEGACY_CXBX=ON` for reference. They are not linked
into the default original-code runtime.

The reconstructed frontend experiment is recoverable in the local Git stash.
The existing generated recompilation is research material: its missing code,
mixed replacements and shifted kernel mappings must not become silent runtime
behavior in this implementation.
