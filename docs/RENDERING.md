# Rendering Architecture

PvZ-Portable keeps the game-facing drawing API separate from the graphics API
that ultimately executes the work. The same `Graphics` calls run on every
platform; only the backend implementation at the bottom changes.

```
gameplay / widgets
        │  Graphics (DrawImage, FillRect, DrawString, ...)
        ▼
RenderImage : MemoryImage            (GPU-backed Image implementation)
        │
        ▼
RenderInterface                      (backend-neutral render front end)
  transforms · clipping · texture subdivision · UV clamping · batching
        │  RenderBackend (normalized GPU boundary)
        ├── GLBackend     OpenGL ES 2.0 / desktop OpenGL 2.1 compatibility
        ├── VulkanBackend Vulkan 1.0 (desktop; preferred when available)
        └── D3D11Backend  Direct3D 11 (Windows; fallback before OpenGL in auto mode)
```

The important rule is that anything under `src/Lawn/` and `src/PvzpLib/` only
uses `Graphics` and `Image` (or `MemoryImage` for CPU pixel access). Those
directories contain no renderer-front-end, backend, OpenGL, or Vulkan headers,
casts, or state.

## Source layout

| Path | Responsibility |
| :--- | :--- |
| `src/SexyAppFramework/graphics/Graphics.*` | Retained game-facing 2D drawing API. Computes transforms and clip rectangles and dispatches to the destination `Image`. |
| `src/SexyAppFramework/graphics/RenderTypes.h` | API-neutral draw vocabulary: vertex layout, draw state, draw commands, backend kind. |
| `src/SexyAppFramework/graphics/RenderBackend.h` | The low-level abstract backend interface, capabilities, and renderer-internal texture pixel formats. |
| `src/SexyAppFramework/graphics/RenderInterface.*` | Shared render front end: batching, clipping, transformed blits, triangle fans, screen image, viewport math, frame flush, and the private per-image texture/hint registry. |
| `src/SexyAppFramework/graphics/RenderTexture.*` | Internal per-image texture cache: subdivision, CPU format conversion, UV calculation, per-piece blits, and multi-texture triangle clipping. Owned by `RenderInterface`, never by `MemoryImage`. |
| `src/SexyAppFramework/graphics/RenderImage.*` | `MemoryImage` subclass that forwards image drawing operations to its private `RenderInterface`. |
| `src/SexyAppFramework/graphics/RenderBootstrap.*` | Window-system/renderer integration: backend selection, API-specific window flags, graphics context/surface creation, and first `RenderInterface::Init()`. |
| `src/SexyAppFramework/graphics/RenderBackend.cpp` | Backend factory and availability helpers. |
| `src/SexyAppFramework/graphics/backends/opengl/` | Existing OpenGL implementation (`GLBackend`, `GLPlatform`/glad loader). |
| `src/SexyAppFramework/graphics/backends/vulkan/` | Vulkan implementation (`VulkanBackend`) and its GLSL/SPIR-V shaders. |
| `src/SexyAppFramework/graphics/backends/d3d11/` | Windows Direct3D 11 implementation (`D3D11Backend`) with runtime-compiled HLSL. |

The previous concrete `GLInterface`/`GLImage` classes were renamed to the neutral
`RenderInterface`/`RenderImage`; the OpenGL code that used to live inside them is
now confined to `backends/opengl/GLBackend.cpp`.

## The two layers

### RenderInterface — shared front end

`RenderInterface` is the shared render front end behind `Graphics`/`Image`;
game drawing code does not name or reach it directly. It owns:

- the screen image (`RenderImage`) and the image registry;
- the transform stack (`PushTransform`/`PopTransform`);
- geometry clipping and UV clipping helpers;
- texture cache orchestration through `TextureData`, stored in a private
  `mTextureData` table keyed by `MemoryImage*`;
- the private per-image render-hint registry (`mImageHints`);
- batching: it accumulates vertices and `RenderDrawCommand` records, then submits
  them when the command is full, textures change, or a frame is flushed;
- view updates: letterboxed 4:3 viewport calculation and `mPresentationRect`;
- frame flow: `Redraw()` → `GfxFlush()` → `RenderBackend::Present()`.

It flattens `GL_TRIANGLE_FAN`-style geometry into plain triangles in `GfxEnd()`
because Vulkan has no triangle-fan topology. Everything else — triangle strips,
lines, transforms, alpha/additive/mixed blending state, texture pieces, UV
bounds — is described with backend-neutral types from `RenderTypes.h`.

Gameplay-visible rendering capabilities are queried through the `Image` and
`Graphics` abstractions instead of casting a destination image to a concrete
class:

- `Image::IsHardwareAccelerated()` replaces the former `RenderImage::Check3D`
  RTTI checks used by `Graphics` and gameplay helpers.
- `Image::SupportsMixedBlend()` / `Graphics::SupportsMixedBlend()` report whether
  normal and additive triangle runs can share a batch. Only the screen
  `RenderImage` answers true, and only when the active backend advertises
  `RenderBackendCapabilities::supportsMixedBlend`.
- `Image::BltTrianglesTexMixed()` is the mixed-draw-mode entry point.
  `RenderImage` forwards it to `RenderInterface::DrawTrianglesTexMixed()`; the
  default CPU implementation groups contiguous draw-mode runs and calls
  `BltTrianglesTex()`.
- The `Image::BltMatrix` overload taking `const Rect*` expresses an optional
  clip rectangle. `RenderImage` forwards the pointer directly to
  `RenderInterface::BltTransformed()` (nullptr means the full-target path),
  while the default implementation supplies the historical CPU one-pixel
  overscan and delegates to the regular `BltMatrix` overload.

`RenderImage::mRenderInterface` is private. `PvzpLib` (including `EffectSystem`
and `PvzpCommon`) draws only through `Graphics`/`Image` methods and never casts
`Image*` to `RenderImage*` or reaches into the render front end.

### Image state belongs to the renderer

`MemoryImage` contains only CPU pixels and image metadata. It has no GPU cache
pointer and no renderer bitfield: the former `mRenderData` and `mRenderFlags`
members are gone. `RenderInterface` owns that state privately and removes it
when an image is destroyed or its native data is discarded.

Image-specific rendering preferences are expressed through typed methods on
`Image`, so callers never encode texture formats or subdivision policies:

- `SetSamplingMode(ImageSamplingMode::Clamp | Repeat)` replaces the old repeat
  texture flag (used by the pool caustics);
- `SetColorPreference(Automatic | LowColor | HighColor)` replaces the old
  `UseA4R4G4B4` / `UseA8R8G8B8` bits set by the resource loader;
- `SetMemoryPreference(Default | FavorFewerTextures)` replaces the old
  minimize-subdivision hint.

The default `Image` implementations are no-ops. `MemoryImage` forwards the
preferences to `RenderInterface`; the bitmask, pixel format selection,
subdivision, and texture creation stay private to the render framework.

Gameplay also no longer branches on the legacy `Is3DAccelerated()` / `Is3D()`
state or edits `mRenderFlags`. Hardware rendering is the only mode in this port,
so the old software-renderer paths were removed. The transient alpha-sanding
marker lives in a `PvzpLib`-private set instead of a renderer flag on the image.

### RenderBackend — graphics API boundary

A backend implements only normalized GPU work:

- lifecycle: `Init`, `Shutdown`, `Present`, `SetViewport`;
- capabilities: `GetName`, `GetCapabilities` (maximum texture size, supported
  pixel formats, and mixed-blend support);
- texture resources: `CreateTexture`, `UploadTexture`, `DestroyTexture`,
  `ReadTexture`;
- drawing: `Submit(vertices, commands)` where each command carries primitive
  type, first vertex, vertex count, and a `RenderDrawState` (texture handle,
  blend mode, linear filter, UV clamp/UV bounds, mixed-blend flag).

`RenderInterface` handles CPU pixel conversion (ARGB → RGBA8/RGBA4444/RGB565),
padding, texture subdivision, texture coordinate bounds, and all geometry
clipping. Backends do not call into `Graphics`, widgets, or gameplay logic; the
only host object they touch is the owning app's platform window/logical size for
surface creation and presentation. The `PixelFormat` enum and
`RenderVertex::additive` / mixed-blend draw state are renderer-level contract
details in `RenderBackend.h` / `RenderTypes.h`, not gameplay state.

## OpenGL backend

`GLBackend` is the original OpenGL ES 2.0 renderer with desktop OpenGL 2.1
compatibility fallback extracted behind `RenderBackend`. It keeps the unified
GLSL shader, dynamic VBO uploads, tracked blend/uniform/texture state, and FBO
readback used by `RecoverBits`. It remains the fallback backend on Windows;
future platform adapters can provide their native OpenGL ES context through
`PlatformBackend` while reusing the same renderer.

## Vulkan backend

`VulkanBackend` is a Vulkan 1.0 implementation for Windows and Android. It is
built when the CMake option `PVZP_ENABLE_VULKAN` is on (the default) and
Vulkan headers are found (on Android, from the NDK). The Vulkan loader is
opened through the platform backend (`vulkan-1.dll` on Windows,
`libvulkan.so` on Android) and all entry points are resolved at runtime with
`vkGetInstanceProcAddr`;
there is no load-time dependency on `vulkan-1.dll` or `libvulkan.so`.

Implementation highlights:

- one graphics queue family with present support; a discrete GPU is preferred;
- FIFO swapchain, requiring only `VK_KHR_swapchain`; UNORM 8-bit R/B swapchain
  formats are preferred so colors stay in the same gamma space as the OpenGL
  backend; on Android, `VK_KHR_android_surface` is used and the compositor
  handles display rotation (the swapchain uses an identity pre-transform);
- one render pass per swapchain and triple-buffered blend pipelines:
  normal alpha, additive, and the mixed premultiplied blend used by particle
  triangles, across triangle-list, triangle-strip and line-strip topology;
- a single combined image-sampler descriptor set layout and four samplers
  (nearest/linear × clamp/repeat); texture descriptors use two sets per image so
  the per-draw filter choice needs no sampler mutation;
- a 92-byte push constant block (orthographic matrix, UV bounds, use-texture,
  clamp-UV and mixed-blend flags) identical to the shader's GLSL block;
- per-frame vertex chunks in host-visible, host-coherent memory, reused after
  the slot's fence signals;
- texture uploads via a staging buffer and temporary command buffers; if a
  texture is modified after being referenced by a recorded frame, a fresh
  image/descriptor set is created and the old one is retired until its frame
  fence completes (copy-on-write, preserving OpenGL's immediate semantics);
- readback supports RGBA8, RGBA4444 and RGB565, including conversion back to
  RGBA8 bytes for `MemoryImage::GetBits()`;
- swapchain recreation on resize/surface loss, letterboxed viewport and scissor,
  and a window-pixel-size guard for minimized windows.

### Driver note

Both `vkAllocateDescriptorSets` and `vkFreeDescriptorSets` are called one
descriptor set at a time. Some Intel Windows Vulkan drivers have been observed
to access-violate when asked to allocate two descriptor sets in a single call;
the per-set calls are standard Vulkan and work across drivers.

## Direct3D 11 backend

`D3D11Backend` is the Windows Direct3D 11 implementation. It is built by
default when the Windows SDK or MinGW-w64 provides the Direct3D 11 and DXGI
headers/libraries; disable it with `-DPVZP_ENABLE_D3D11=OFF`. CMake defines
`PVZP_HAVE_D3D11` when it is compiled in.

Implementation highlights:

- creates an `IDXGISwapChain` from the Win32 `HWND` exposed by the platform backend, using a
  `B8G8R8A8_UNORM` back buffer, one buffer, `Present(1, 0)` by default, and
  the discard swap effect;
- accepts devices at feature level 10.0 through 11.0, preferring hardware and
  retrying with WARP if hardware device creation fails;
- compiles the vertex and pixel shader from inline HLSL at initialization using
  `d3dcompiler_47.dll` loaded with `LoadLibraryW`, so no shader build step or
  extra link library is required. The same orthographic projection, UV clamping,
  premultiplied mixed blend, and per-vertex additive flag as the GL/Vulkan
  shaders are implemented;
- maps the normalized texture formats to `R8G8B8A8_UNORM`, `B5G6R5_UNORM`, and
  `B4G4R4A4_UNORM`; the front end's RGBA4444 packing is swizzled on upload and
  decoded on readback, and RGB565/RGBA4444 readback is expanded to RGBA8;
- uses a single 96-byte constant buffer (column-major orthographic matrix, UV
  bounds, use-texture/clamp/mixed-blend flags), a dynamic vertex buffer, and
  cached blend/sampler/SRV state per submit;
- clears the back buffer after `Present`, matching the OpenGL backend's
  post-swap clear; re-creates the swapchain and render target view when the
  window pixel size changes and uses a scissor rectangle for letterboxing;
- reads textures through a staging copy and handles resize/minimized-size
  conditions without tearing down the device.

## Backend selection

`PVZP_RENDER_BACKEND` selects the runtime backend:

| Value | Behavior |
| :--- | :--- |
| `auto` (default) | Try Vulkan first when compiled in. On Windows with Direct3D 11 compiled in, try Direct3D 11 next; finally try OpenGL. A failed candidate destroys only its own window/interface before moving on. On non-Windows builds without Vulkan, OpenGL is used directly. |
| `vulkan` (`vk`) | Require Vulkan. A build without Vulkan or a failed initialization is fatal and logs the reason. |
| `d3d11` (`dx11`, `direct3d11`) | Require Direct3D 11. Requires a Windows build with `PVZP_ENABLE_D3D11=ON`; failed initialization is fatal. |
| `opengl` (`gl`) | Force OpenGL. |

The CMake option `-DPVZP_ENABLE_VULKAN=OFF` omits the Vulkan backend;
`PVZP_ENABLE_D3D11=OFF` omits the Windows Direct3D 11 backend. The OpenGL
backend remains available on all platforms. `PVZP_HAVE_VULKAN` and
`PVZP_HAVE_D3D11` are defined only for backends compiled into the binary.

For D3D11 latency testing, set `PVZP_D3D11_VSYNC=0` (also `off` or
`false`) to call `Present(0, 0)` instead. The default is VSync on
(`Present(1, 0)`), and the active value is written to the log at backend
initialization. Disabling VSync may tear but removes the present wait.

The native platform abstraction lives in `platform/PlatformBackend.h` and
`platform/Platform.cpp`, with the current Windows implementation under
`platform/win32/`. The backend-neutral window layer
(`platform/Window.cpp`) calls `InitializeRenderPlatform(this)`; the integration
code in `graphics/RenderBootstrap.cpp` asks the active platform backend for the
native window, OpenGL context, Vulkan loader/surface or D3D11 HWND. In `auto`
mode it tries Vulkan first, then Direct3D 11 on Windows, then OpenGL. It hands
the initialized `RenderInterface` back to the app.

Backends still need access to the owning platform window, logical 2D size, and
native swap/present operations; that host access is the unavoidable platform
integration edge. It is not part of the `Graphics`/`Image` API seen by gameplay
or widgets, and no backend includes gameplay headers.

## Adding another backend

1. Implement `RenderBackend` under `src/SexyAppFramework/graphics/backends/<name>/`.
   Use only types from `RenderTypes.h`; do not include `Graphics`, `Widget`, or
   gameplay headers.
2. Add the implementation file to `CMakeLists.txt` and a factory branch in
   `RenderBackend.cpp` (plus availability/kind-name handling if it is selectable).
3. Add the candidate's window flag/context/surface setup to
   `graphics/RenderBootstrap.cpp` (or the platform-specific Emscripten/Switch
   window implementation). `platform/default/Window.cpp` itself stays
   backend-agnostic and must not gain backend-specific branches.
4. Add the compile-time capability flag if the backend is optional and document
   how it is selected. `RenderInterface` and all game code stay unchanged.

## Shader regeneration

The Vulkan GLSL sources live in
`src/SexyAppFramework/graphics/backends/vulkan/shaders/pvz_render.{vert,frag}`.
Their compiled SPIR-V words are embedded in `VulkanShaderData.inc` by:

```bash
python scripts/update-vulkan-shader-data.py
```

The script locates `glslangValidator` on `PATH` (or uses `GLSLANG_VALIDATOR`)
and compiles for Vulkan 1.0. The generated header is checked in so builds do not
require `glslangValidator`.

The Direct3D 11 backend's HLSL is embedded in `D3D11Backend.cpp` and compiled at
runtime with the system's `d3dcompiler_47.dll`; it has no generated shader
artifact to update.

## Performance notes

- The OpenGL path keeps its original single-shader state-tracked batch model.
- Vulkan vertices are copied into per-frame host-visible chunks and recorded
  into per-frame command buffers; there is no per-draw buffer allocation.
- Direct3D 11 uploads one vertex batch per submit, updates its small constant
  buffer per draw, and caches the currently bound blend state, sampler, and
  shader resource view to avoid redundant state changes.
- Texture uploads are synchronous (one temporary command buffer per upload) and
  descriptor sets are allocated one at a time for driver robustness. This is
  simple and correct for the game's 2D workload; larger future workloads could
  batch uploads or use a memory suballocator without changing `RenderBackend`
  consumers.
