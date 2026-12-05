## blah
A small 2D C++ Game Framework, using few dependencies and simple code to maintain easy building and portability.

**☆ This will likely see breaking changes! Use at your own risk! ☆**

#### a sample application

```cpp
#include <blah.h>
using namespace Blah;

Batch batch;

int main()
{
    Config config;
    config.name = "blah app";
    config.on_render = []()
    {
        auto target = App::backbuffer();
        target->clear(Color::black);

        auto center = Vec2(target->width(), target->height()) / 2.f;
        auto rotation = float(Time::seconds) * Math::tau;
        auto transform = Math::affine(center, Vec2(0), Vec2(1), rotation);

        batch.push_matrix(transform);
        batch.rect(Rectf(-32, -32, 64, 64), Color::red);
        batch.pop_matrix();

        batch.render(target);
        batch.clear();
    };

    return App::run(&config);
}

```

#### building
 - Requires C++17 and CMake 4.0+
 - Enable at least one renderer in CMake. To select a specific backend, use the matching `Config` assignment before calling `App::run`.

| Renderer | CMake option | Application configuration |
| --- | --- | --- |
| [OpenGL](src/internal/blah_renderer_opengl.cpp) | `-DBLAH_RENDERER_OPENGL=ON` | `config.renderer_type = RendererType::OpenGL;` |
| [D3D11](src/internal/blah_renderer_d3d11.cpp) | `-DBLAH_RENDERER_D3D11=ON` | `config.renderer_type = RendererType::D3D11;` |
| [D3D12](src/internal/blah_renderer_d3d12.cpp) | `-DBLAH_RENDERER_D3D12=ON` | `config.renderer_type = RendererType::D3D12;` |
| [Vulkan](src/internal/blah_renderer_vulkan.cpp) | `-DBLAH_RENDERER_VULKAN=ON` | `config.renderer_type = RendererType::Vulkan;` |
| [Metal](src/internal/blah_renderer_metal.cpp) | `-DBLAH_RENDERER_METAL=ON` | `config.renderer_type = RendererType::Metal;` |

`RendererType::None` lets Blah choose the backend. On Windows it prefers D3D11, then D3D12, when enabled. Otherwise it prefers OpenGL, then Metal, then Vulkan, among the enabled backends. D3D12 is opt-in and requires Windows 10 or later. Metal is opt-in and requires an SDL3 build with the Metal GPU driver on an Apple platform.

Additional renderers can be added by implementing the [renderer interface](src/internal/blah_renderer.h).

#### 2D math

Include `<blah_math.h>` for renderer-independent math and `<blah_geometry.h>`
for shape queries. `<blah.h>` includes both. Link the `blah` CMake target so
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

Functions in the table are in `Blah::Math`. Matrices use column vectors and
`matrix[column][row]` indexing. `parent * child` applies the child's transform
first. Angles use radians, with positive rotation turning +X toward +Y. Blah's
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

#### Building shaders

CMake looks for a host `slangc` on PATH and in the Vulkan SDK. To use a
specific compiler, configure with `-DBLAH_SLANGC=/path/to/slangc`. If CMake
finds no compiler, it downloads and verifies the pinned Slang prebuilt for
the build host.

Write shaders in Slang and register each entry point on the target that uses it.
For example, after `add_subdirectory(blah)` and `add_executable(my_game ...)`:

```cmake
blah_compile_shader(my_game example_vertex example.slang vs_main vertex)
blah_compile_shader(my_game example_fragment example.slang ps_main fragment)
target_link_libraries(my_game PRIVATE blah)
```

Include the generated `example_vertex.hpp` and `example_fragment.hpp` headers.
Their functions in `Blah::CompiledShaders` select the embedded stage for the active
renderer. Pass both stages to `shader_data`, add the Direct3D vertex semantics or
Metal layout when applicable, and pass the result to `Shader::create`. Effects
with Blah's batch vertex layout can use `batch_shader_data` with a custom
fragment stage, as DEFEND.EXE does for its recon feed.

The build emits GLSL 330 (GLSL ES 300 for WebGL), SPIR-V, MSL, or DXBC for
the enabled renderers. Direct3D builds use Slang's FXC downstream compiler.
Use explicit SDL GPU bindings for SPIR-V resources and named uniforms for
material values. The GLSL conversion supports Blah's named uniforms in
simple constant buffers and pairs stage varyings by location.

#### Post-processing

Create a `PostProcess` and your effect materials while the app is running.
During rendering, use `capture()` to acquire a reusable target at the drawable
size. Draw your scene into it, then apply one or more passes before drawing
any UI that should stay sharp.

```cpp
// Keep these objects between frames. Create the material in on_startup.
Blah::PostProcess post;
Blah::MaterialRef grayscale = Blah::PostProcess::grayscale(0.75f);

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
`blah_compile_shader`, then use `Blah::CompiledShaders::batch_shader_data` to
pair it with the batch vertex shader. Take the scene UV from `TEXCOORD0` and
sample `u_texture` using `u_texture_sampler`. The built-in
[grayscale shader](shaders/post_grayscale.slang) uses
[the shared batch texture declarations](shaders/batch_texture.slangh).
Attach any extra Metal uniform layouts to `ShaderData` when creating the material.

#### notes
 - Custom shaders use the source or binary format required by the selected renderer.
 - Only floatN/mat3x2/mat4x4 uniforms are supported.
 - No threaded rendering, so it will explode if you try that.


#### Vulkan shaders

The Vulkan backend uses SDL3's Vulkan GPU driver. The default batch shader is
embedded. For custom shaders, compile the vertex and fragment stages to SPIR-V
with a `main` entry point and put the words in `ShaderData::spirv_vertex` and
`ShaderData::spirv_fragment`.

Use descriptor sets 0 and 1 for vertex samplers and uniform blocks, and sets 2
and 3 for the corresponding fragment resources. Use consecutive binding numbers
starting at 0 in each set, and keep resource and uniform names for reflection.
A combined `sampler2D image` maps to the material texture `image` and sampler
`image_sampler`. Uniform blocks support Blah's float, vector, and matrix types,
including fixed-length arrays. CPU texture upload and readback support color
formats. Depth/stencil textures support attachments and clears.

#### Metal shaders

Metal uses SDL3's Metal GPU driver and includes a built-in batch shader.
For custom shaders, put MSL source in `ShaderData::vertex` and
`ShaderData::fragment`. The default entry points are `vertex_main` and
`fragment_main`. Set `metal_vertex.entrypoint` or `metal_fragment.entrypoint`
to use a different function name. Declare vertex inputs with `[[stage_in]]`
and match each `[[attribute(n)]]` to its Blah vertex attribute index.

For each stage, list the material texture names in `metal_vertex.textures` or
`metal_fragment.textures` in consecutive binding order starting at 0. Pair
`[[texture(n)]]` with `[[sampler(n)]]`. A texture named `image` gets the
material sampler name `image_sampler`.

List each uniform buffer in `metal_vertex.uniform_buffers` or
`metal_fragment.uniform_buffers` in consecutive `[[buffer(n)]]` order
starting at 0. Within a buffer, list each member's name, Blah uniform type,
and optional array length in MSL declaration order. Use ordinary MSL float,
vector, and column-major matrix types and fixed-length arrays. Blah calculates
their offsets using standard MSL alignment. For example, a buffer containing
only a `float4x4 transform` can be described with this declaration:

```cpp
data.metal_vertex.uniform_buffers.expand()->push_back({"transform", UniformType::Mat4x4});
```

Metal supports up to 16 sampled texture and sampler pairs
and four uniform buffers per stage. CPU texture upload and readback support color
formats. Depth/stencil textures support attachments and clears.

#### Emscripten

Use an activated current Emscripten SDK with the SDL3 port (`-sUSE_SDL=3`).
Configure your application with `emcmake cmake`, then build with `cmake --build`.
Linking `blah` propagates the SDL3 compile/link flags, WebGL 2 requirement, GL
function lookup support, and memory growth setting. The web build defines
`BLAH_NO_THREADING` and requires `BLAH_RENDERER_OPENGL=ON` and the Direct3D, Vulkan, and Metal backends disabled.

The application owns the HTML shell and asset preloading; set its executable
suffix to `.html`, provide a canvas through `Module.canvas`, and use
`--preload-file` for assets. Serve all generated files over HTTP. The parent
DEFEND.EXE project includes a working configuration and a page with canvas and
log output; see its README for commands.

The browser schedules frames through `requestAnimationFrame`. Fixed timestep
updates accumulate elapsed time without sleeping on the browser thread, and
`App::exit()` cancels the loop and runs the shutdown callback. Browser filesystem
writes are temporary unless the application configures persistence.

## Host hardware detection

Include `blah_hardware.h` or `blah.h`. Call `HardwareInfo::refresh()` during startup or from a worker, then read the latest snapshot with `HardwareInfo::query()`. Refresh gathers host data and can perform system and filesystem I/O. Snapshot reads perform no probes. There is no background polling. Report the calling thread's affinity by refreshing on that thread.

To include the game and save volumes, pass the paths already resolved by the application:

```cpp
// From the application's startup callback.
const char *game = Blah::App::path();
const char *save = Blah::App::user_path();
Blah::HardwareInfo::refresh(
    game ? std::filesystem::u8path(game) : std::filesystem::path{},
    save ? std::filesystem::u8path(save) : std::filesystem::path{});
const auto hardware = Blah::HardwareInfo::query();
Blah::HardwareInfo::log_diagnostics();
```

Later refreshes sample the same volumes. For a different existing path, use `HardwareInfo::storage(path)`. Optional fields are empty when the probe cannot obtain a value. The renderer publishes its active adapter and capabilities with its normal initialization. OS inventory can expose additional adapters, and SDL GPU or browser backends may withhold memory figures. Shared GPU memory is reported separately from dedicated memory. The browser's concurrency hint and WebAssembly linear memory ceiling describe the browser environment. Host and virtual filesystem capacities can be unavailable in the browser.

## Virtual assets and packages

Blah can load the same virtual resource identifiers from loose directories,
PAK archives, or embedded memory. See the [virtual assets guide](tools/pak/README.md)
for mount APIs, ResourceManager, the archive format, and CMake packaging.
