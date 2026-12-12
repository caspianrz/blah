<h1 align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="docs/brand/banner-dark.svg">
    <img src="docs/brand/banner.svg" alt="noon — One framework. Many possibilities." width="900">
  </picture>
</h1>
<p align="center">
  <img alt="C++17" src="https://img.shields.io/badge/C%2B%2B-17-FFD56B?style=flat&amp;labelColor=493B38">
  <img alt="CMake 4.0 or newer" src="https://img.shields.io/badge/CMake-4.0%2B-C9B9F2?style=flat&amp;labelColor=493B38">
  <a href="LICENSE"><img alt="MIT license" src="https://img.shields.io/badge/license-MIT-FFB59E?style=flat&amp;labelColor=493B38"></a>
</p>

**noon** is a lightweight C++17 framework for building 2D games. Its long-term
goal is a modular, cross-platform toolkit for native applications and games,
from desktop utilities to 2D and 3D games on desktop and mobile.

[Build your first window](#getting-started) · [Explore the roadmap](#development-roadmap) · [Read the reference](#documentation)

## What works today

The current build exposes one CMake library target, `noon`. The library includes the following features.

- An [application loop](include/noon/app.h) with fixed timestep updates, [input](include/noon/input.h) and [audio](include/noon/audio.h).
- [2D scenes](include/noon/scene2d.h), [animation](include/noon/scene2d_animation.h), [batched drawing](include/noon/batch.h), text and post-processing.
- Renderer-independent [math and geometry](#2d-math) and a shared shader workflow across five renderers.
- [Virtual assets](tools/pak/README.md) from directories, PAK archives or memory, plus [hardware detection](#host-hardware-detection) and [resource monitoring](include/noon/resource_monitor.h).

Independent libraries, a native UI framework, mobile support, a 3D engine and
scripting are roadmap goals.

## Modular architecture

![Proposed noon modules](docs/brand/modules.svg)

The proposed design lets developers include and link only the static libraries
they need. A desktop utility could use UI and platform services without a game
engine. A game could use 2D rendering and audio without the application UI.
Keeping dependencies local to each library should make it easier to control
build size and runtime overhead.

These are proposed names and responsibilities. The [dependency rules](https://github.com/noon-in-jar/noon/issues/5)
are still open for discussion.

| Proposed library | Responsibility |
| --- | --- |
| `libnoon-core` | Shared types and fundamental utilities |
| `libnoon-platform` | Platform interfaces and native integrations |
| `libnoon-ui` | Application lifecycle and user interfaces |
| `libnoon-2d` | 2D scenes, sprites and animation |
| `libnoon-3d` | 3D rendering and game systems |
| `libnoon-audio` | Audio playback and mixing |
| `libnoon-script` | Optional scripting bindings |

## Platform support

The current [platform layer](src/internal/platform.cpp) uses SDL3. The aim is
to reuse operating-system services where available. The middle column describes
code in this repository. Runtime availability depends on the build and drivers.

| Platform | Current implementation | Proposed native integration |
| --- | --- | --- |
| Linux | SDL3, OpenGL and Vulkan | Wayland and X11 |
| Windows | SDL3, Direct3D 11/12, OpenGL and Vulkan | Win32 |
| macOS | SDL3, OpenGL and Metal | AppKit and Cocoa |
| Web | [Emscripten and WebGL 2](#emscripten) | — |
| Android | Planned | Android native APIs and NDK |
| iOS | Planned | UIKit and native system APIs |

## Getting started

Install CMake 4.0 or newer, Git and a C++17 toolchain. The default native build
fetches GLM and SDL3, plus SPIRV-Reflect when Vulkan is enabled. Allow network
access on the first build. CMake also [locates or downloads Slang](#building-shaders).

### Build the library

From the repository root, run

```sh
cmake -S . -B build/native -DBUILD_SHARED_LIBS=OFF
cmake --build build/native --target noon
```

### Draw a sun

To build an executable, create a parent directory containing the checkout as
`noon/`. Save these two files in the parent directory.

**`CMakeLists.txt`**

```cmake
cmake_minimum_required(VERSION 4.0)
project(sunrise LANGUAGES C CXX)
add_subdirectory(noon)
add_executable(sunrise main.cpp)
target_compile_features(sunrise PRIVATE cxx_std_17)
target_link_libraries(sunrise PRIVATE noon)
```

**`main.cpp`**

```cpp
#include <noon.h>

int main() {
    Noon::Config config;
    config.name = "sunrise";
    config.on_render = [] {
        Noon::App::backbuffer()->clear(Noon::Color(0xFFF8E7));
        Noon::Batch batch;
        batch.circle({160, 120}, 48, 64, Noon::Color(0xFFD56B));
        batch.render();
    };
    return Noon::App::run(&config) ? 0 : 1;
}
```

From the parent directory, run

```sh
cmake -S . -B build
cmake --build build --target sunrise
```

Launch `sunrise` from the build directory (or its configuration subdirectory).
You should see a yellow circle on a cream background. Closing the window
triggers the default exit handler.

### Choose a renderer

Enable at least one backend. OpenGL and Vulkan default to on for native builds,
as do D3D11 on Windows and Metal on Apple platforms. To select a compiled
backend, set `config.renderer_type` before calling `Noon::App::run`.

| Renderer | CMake option | Application configuration |
| --- | --- | --- |
| [OpenGL](src/internal/renderer_opengl.cpp) | `-DNOON_RENDERER_OPENGL=ON` | `config.renderer_type = Noon::RendererType::OpenGL;` |
| [D3D11](src/internal/renderer_d3d11.cpp) | `-DNOON_RENDERER_D3D11=ON` | `config.renderer_type = Noon::RendererType::D3D11;` |
| [D3D12](src/internal/renderer_d3d12.cpp) | `-DNOON_RENDERER_D3D12=ON` | `config.renderer_type = Noon::RendererType::D3D12;` |
| [Vulkan](src/internal/renderer_vulkan.cpp) | `-DNOON_RENDERER_VULKAN=ON` | `config.renderer_type = Noon::RendererType::Vulkan;` |
| [Metal](src/internal/renderer_metal.cpp) | `-DNOON_RENDERER_METAL=ON` | `config.renderer_type = Noon::RendererType::Metal;` |

`RendererType::None` lets noon choose the backend. On Windows it prefers D3D11, then D3D12, when enabled. Otherwise it prefers OpenGL, then Metal, then Vulkan, among the enabled backends. D3D12 is opt-in and requires Windows 10 or later. Metal requires an SDL3 build with the Metal GPU driver on an Apple platform.

Additional renderers can be added by implementing the [renderer interface](src/internal/renderer.h).

## Development roadmap

M0 is tracked through [open issues](https://github.com/noon-in-jar/noon/issues).
GitHub has no formal milestones yet. M1–M9 are proposed priorities and may
change as the module boundaries take shape.

| Stage | Objective | Major deliverables | Status |
| --- | --- | --- | --- |
| M0 | Modular static libraries | [Independent targets](https://github.com/noon-in-jar/noon/issues/27), header-only math, [CMake aliases](https://github.com/noon-in-jar/noon/issues/28) and [package exports](https://github.com/noon-in-jar/noon/issues/31) | Open issues |
| M1 | Stabilize core APIs | Shared utilities, public headers and compatibility guidelines | Proposed |
| M2 | Separate platform services | Common interfaces, isolated SDL3 backend and native adapters | Proposed |
| M3 | Build the application framework | Window lifecycle, UI controls and event handling | Proposed |
| M4 | Improve the 2D engine | Scene, animation and rendering improvements | Proposed |
| M5 | Bring noon to mobile | Android and iOS builds, touch input and lifecycle handling | Proposed |
| M6 | Add 3D rendering | Meshes, cameras and 3D scenes | Proposed |
| M7 | Offer optional scripting | Runtime integration and API bindings | Proposed |
| M8 | Improve developer tools | Project templates, examples and API guides | Proposed |
| M9 | Prepare a stable release | Regression tests, profiling, optimization and release validation | Proposed |

## Documentation

[Brand kit](docs/brand/) · [Public headers](include/noon/) · [Shaders](#building-shaders) · [Post-processing](#post-processing) · [Virtual assets and packages](#virtual-assets-and-packages)

### 2D math

Include `<noon/math.h>` for renderer-independent math and `<noon/geometry.h>`
for shape queries. `<noon.h>` includes both. Link the `noon` CMake target so
GLM's pinned headers and configuration are consistent across translation units.
Initialize GLM vectors and matrices explicitly, for example `Vec2(0)` and
`Mat3(1)`.

| API | Use |
| --- | --- |
| `Vec2`, `IVec2`, `UVec2`, `Mat2`, `Mat3` | Packed GLM aliases for 2D vectors, linear transforms, and affine transforms |
| `Vec4`, `Mat4` | Packed rendering and color data |
| `dot`, `cross`, `length`, `distance`, `normalize` | Vector measurements. Normalizing zero returns zero |
| `rotate`, `perpendicular`, `angle`, `signed_angle`, `project`, `reflect` | Direction and angle operations. Zero axes project to zero and zero normals leave the vector unchanged |
| `translation`, `rotation`, `scaling`, `around_pivot`, `affine` | Build and compose affine transforms. `affine(position, pivot, scale, angle)` maps the local pivot to position |
| `determinant`, `transpose`, `try_inverse` | Matrix operations. The checked inverse returns an empty optional for a singular matrix or an inverse outside float range |
| `transform_point`, `transform_direction`, `local_to_world`, `world_to_local` | Affine coordinate conversion. Directions ignore translation |
| `orthographic`, `world_to_screen`, `screen_to_world`, `screen_to_viewport`, `viewport_to_screen` | Map world coordinates through clip space to screen pixels or normalized viewport coordinates. Checked conversions return an empty optional for degenerate inputs |
| `radians`, `degrees`, `wrap_angle`, `lerp_angle`, `lerp`, `smoothstep`, `clamp`, `nearly_equal` | Angle conversion, interpolation, and comparisons |

Functions in the table are in `Noon::Math`. Matrices use column vectors and
`matrix[column][row]` indexing. `parent * child` applies the child's transform
first. Angles use radians, with positive rotation turning +X toward +Y. noon's
top-left screen origin and downward +Y axis make positive rotation appear
clockwise on screen. Viewport coordinates run from (0, 0) at top-left to (1, 1)
at bottom-right. These conversions allow coordinates outside the viewport.
`wrap_angle` returns angles in [-pi, pi), and `lerp_angle` follows the shortest
arc.

`Math::Rectangle`, `Math::Circle`, and `Math::Segment` reuse `Rectf`, `Circlef`,
and `Linef`. `AABB` stores ordered minimum and maximum corners. `OBB` stores a
center, nonnegative half extents, and an angle in radians. A `Ray` takes any
direction length, with zero direction representing a point. `Polygon` borrows a
vertex array for a simple boundary in either winding. Geometry functions accept
finite coordinates and include boundary contact. The overloads provide point
containment, shape overlap, closest points on segments, transformed rectangle
bounds, and first-hit intersections for segments and rays. Parallel infinite
lines return an empty optional. Collinear segment hits return the first shared
point along the first segment.

The batch stack accepts and returns `Mat3`. Existing `Vec2f` drawing calls
interoperate with the packed vector types. Use
`Math::embed_affine(projection)` to submit a 2D projection with the explicit
`Batch::render(target, matrix)` overload. Orthographic projection maps the 2D
plane to clip z = 0. Batch converts canonical clip depth [-w, w] to [0, w] for
Direct3D and SDL GPU. SDL GPU manages its backend viewport orientation.

The batch vertex shader declares a row-major Slang uniform and multiplies a row
vector by it. This consumes the same packed bytes as a GLM column-major
`Mat4` multiplying a column vector on the CPU. Materials upload those floats
directly, and the renderer handles uniform buffer packing.

### Building shaders

CMake looks for a host `slangc` on PATH and in the Vulkan SDK. To use a
specific compiler, configure with `-DNOON_SLANGC=/path/to/slangc`. If CMake
finds no compiler, it downloads and verifies the pinned Slang prebuilt for
the build host.

Write shaders in Slang and register each entry point on the target that uses it.
For example, after `add_subdirectory(noon)` and `add_executable(my_game ...)`, use the following calls.

```cmake
noon_compile_shader(my_game example_vertex example.slang vs_main vertex)
noon_compile_shader(my_game example_fragment example.slang ps_main fragment)
target_link_libraries(my_game PRIVATE noon)
```

Include the generated `example_vertex.hpp` and `example_fragment.hpp` headers.
Their functions in `Noon::CompiledShaders` select the embedded stage for the active
renderer. Pass both stages to `shader_data`, add the Direct3D vertex semantics or
Metal layout when applicable, and pass the result to `Shader::create`. Effects
with noon's batch vertex layout can use `batch_shader_data` with a custom
fragment stage, as DEFEND.EXE does for its recon feed.

The build emits GLSL 330 (GLSL ES 300 for WebGL), SPIR-V, MSL, or DXBC for
the enabled renderers. Direct3D builds use Slang's FXC downstream compiler.
Use explicit SDL GPU bindings for SPIR-V resources and named uniforms for
material values. The GLSL conversion supports noon's named uniforms in
simple constant buffers and pairs stage varyings by location.

### Post-processing

Create a `PostProcess` and your effect materials while the app is running.
During rendering, use `capture()` to acquire a reusable target at the drawable
size. Draw your scene into it, then apply one or more passes before drawing
any UI that should stay sharp.

```cpp
// Keep these objects between frames. Create the material in on_startup.
Noon::PostProcess post;
Noon::MaterialRef grayscale = Noon::PostProcess::grayscale(0.75f);

// In on_render, after filling scene_batch with the scene:
if (auto scene = post.capture()) {
    scene->clear();
    scene_batch.render(scene);
    post.render(scene->texture(0), {grayscale});
}
```

Pass a third argument to render into another target. An empty pass list copies
the scene. Multiple passes run in order using two reusable intermediate targets
at the source resolution. The final pass fills the destination. Use
`post.sampler` to choose the filter and wrap mode.

For custom effects, compile a Slang fragment stage with
`noon_compile_shader`, then use `Noon::CompiledShaders::batch_shader_data` to
pair it with the batch vertex shader. Take the scene UV from `TEXCOORD0` and
sample `u_texture` using `u_texture_sampler`. The built-in
[grayscale shader](shaders/post_grayscale.slang) uses
[the shared batch texture declarations](shaders/batch_texture.slangh).
Attach any extra Metal uniform layouts to `ShaderData` when creating the material.

### Rendering limits
 - Custom shaders use the source or binary format required by the selected renderer.
 - Only floatN/mat3x2/mat4x4 uniforms are supported.
 - Keep rendering on a single thread.

### Vulkan shaders

The Vulkan backend uses SDL3's Vulkan GPU driver. The default batch shader is
embedded. For custom shaders, compile the vertex and fragment stages to SPIR-V
with a `main` entry point and put the words in `ShaderData::spirv_vertex` and
`ShaderData::spirv_fragment`.

Use descriptor sets 0 and 1 for vertex samplers and uniform blocks, and sets 2
and 3 for the corresponding fragment resources. Use consecutive binding numbers
starting at 0 in each set, and keep resource and uniform names for reflection.
A combined `sampler2D image` maps to the material texture `image` and sampler
`image_sampler`. Uniform blocks support noon's float, vector, and matrix types,
including fixed-length arrays. CPU texture upload and readback support color
formats. Depth/stencil textures support attachments and clears.

### Metal shaders

Metal uses SDL3's Metal GPU driver and includes a built-in batch shader.
For custom shaders, put MSL source in `ShaderData::vertex` and
`ShaderData::fragment`. The default entry points are `vertex_main` and
`fragment_main`. Set `metal_vertex.entrypoint` or `metal_fragment.entrypoint`
to use a different function name. Declare vertex inputs with `[[stage_in]]`
and match each `[[attribute(n)]]` to its noon vertex attribute index.

For each stage, list the material texture names in `metal_vertex.textures` or
`metal_fragment.textures` in consecutive binding order starting at 0. Pair
`[[texture(n)]]` with `[[sampler(n)]]`. A texture named `image` gets the
material sampler name `image_sampler`.

List each uniform buffer in `metal_vertex.uniform_buffers` or
`metal_fragment.uniform_buffers` in consecutive `[[buffer(n)]]` order
starting at 0. Within a buffer, list each member's name, noon uniform type,
and optional array length in MSL declaration order. Use ordinary MSL float,
vector, and column-major matrix types and fixed-length arrays. noon calculates
their offsets using standard MSL alignment. For example, a buffer containing
only a `float4x4 transform` can be described as follows.

```cpp
data.metal_vertex.uniform_buffers.expand()->push_back({"transform", UniformType::Mat4x4});
```

Metal supports up to 16 sampled texture and sampler pairs
and four uniform buffers per stage. CPU texture upload and readback support color
formats. Depth/stencil textures support attachments and clears.

### Emscripten

Use an activated current Emscripten SDK with the SDL3 port (`-sUSE_SDL=3`).
Configure your application with `emcmake cmake`, then build with `cmake --build`.
Linking `noon` propagates the SDL3 compile/link flags, WebGL 2 requirement, GL
function lookup support, and memory growth setting. The web build defines
`NOON_NO_THREADING` and requires `NOON_RENDERER_OPENGL=ON` and the Direct3D, Vulkan, and Metal backends disabled.

The application owns the HTML shell and asset preloading. Set its executable
suffix to `.html`, provide a canvas through `Module.canvas`, and use
`--preload-file` for assets. Serve all generated files over HTTP. The parent
DEFEND.EXE project includes a working configuration and a page with canvas and
log output. See its README for commands.

The browser schedules frames through `requestAnimationFrame`. Fixed timestep
updates accumulate elapsed time without sleeping on the browser thread, and
`App::exit()` cancels the loop and runs the shutdown callback. Browser filesystem
writes are temporary unless the application configures persistence.

### Host hardware detection

Include `noon/hardware.h` or `noon.h`. Call `HardwareInfo::refresh()` during startup or from a worker, then read the latest snapshot with `HardwareInfo::query()`. Refresh gathers host data and can perform system and filesystem I/O. Snapshot reads perform no probes. There is no background polling. Report the calling thread's affinity by refreshing on that thread.

To include the game and save volumes, pass the paths already resolved by the application.

```cpp
// From the application's startup callback.
const char *game = Noon::App::path();
const char *save = Noon::App::user_path();
Noon::HardwareInfo::refresh(
    game ? std::filesystem::u8path(game) : std::filesystem::path{},
    save ? std::filesystem::u8path(save) : std::filesystem::path{});
const auto hardware = Noon::HardwareInfo::query();
Noon::HardwareInfo::log_diagnostics();
```

Later refreshes sample the same volumes. For a different existing path, use `HardwareInfo::storage(path)`. Optional fields are empty when the probe cannot obtain a value. The renderer publishes its active adapter and capabilities with its normal initialization. OS inventory can expose additional adapters, and SDL GPU or browser backends may withhold memory figures. Shared GPU memory is reported separately from dedicated memory. The browser's concurrency hint and WebAssembly linear memory ceiling describe the browser environment. Host and virtual filesystem capacities can be unavailable in the browser.

### Virtual assets and packages

noon can load the same virtual resource identifiers from loose directories,
PAK archives, or embedded memory. See the [virtual assets guide](tools/pak/README.md)
for mount APIs, ResourceManager, the archive format, and CMake packaging.

## Contributing

Start with the [issue tracker](https://github.com/noon-in-jar/noon/issues).
For changes to module boundaries, describe which targets and public headers
are affected. In a pull request, include the platform, renderer and build
commands you used so others can reproduce your results.

## License

noon is maintained by Noon in Jar and distributed under the [MIT license](LICENSE).
It includes work derived from [blah](https://github.com/NoelFB/blah) by
Noel Berry. See [NOTICE](NOTICE) for attribution and third-party licensing.
