# Scene2D

Enable `BLAH_SCENE2D_EXAMPLES` and build `blah_scene2d_example`. Click the lower-right panel to open the pause overlay, click its center to close it, and press Space to replace the current scene with a Slang transition. The inset demonstrates rendering a standalone scene through a secondary camera into a texture. The example uses generated texture data and needs no asset files.

```cpp
#include <blah.h>

using namespace Blah;

Scene2D scene(640, 360);
auto &group = scene.create_at<Layers2D>(100);
group.set_position({100, 200});
auto &sprite = group.create_at<Sprite2D>(-10, texture);
sprite.set_pivot({16, 16});
scene.update(Time::delta);
scene.render(target);
```

Objects are owned by their scene and keep stable addresses until destruction. Borrow references within a pass and retain `ObjectHandle2D` across passes. Objects can only be reparented within their own scene. World-preserving reparenting can fail for a singular parent or when the resulting local transform contains shear. The transform maps the sum of the pivot and origin to the local position. Rotation uses radians.

Object subtrees are destroyed child-first. Handles remain valid through removal hooks and are invalidated before the C++ destructor. In a pass, destruction is collected before queued layout and hierarchy operations are applied. Deferred operations must capture handles for any objects they may outlive. `Scene2D::defer` supports creation during callbacks that traverse an existing hierarchy. Custom drawables should call `invalidate_bounds()` when their local geometry changes and can return an empty optional to opt out of geometry culling.

Layers sort by ascending signed index within their owning container. X and Y sorting use parent-local position, with manual order breaking ties. For a custom comparator, invalidate the sort when the comparator’s inputs change. Moving to an occupied index fails. Merging appends source members and preserves the destination’s settings. Removing a layer requires an empty, nonzero layer. Clearing destroys the layer’s object subtrees. Layer zero is always available, and the protected default camera lives outside rendering layers. Disabled layers suspend updates and input. Visibility and alpha control rendering.

Camera viewports and dispatched pointer events use target pixels. Use `Input::mouse_draw()` for framebuffer-space coordinates and pass target dimensions when converting coordinates for an offscreen camera. The default fit policy centers the scene inside the viewport. Set the camera anchor to `{.5f, .5f}` for centered positioning and zoom. Secondary cameras can render separate viewports or targets. Use `set_clear(false)` when drawing multiple views into one target. A scene post-process chain applies to a scene that clears its output. Rectangular mask scissors enclose the transformed mask, and the input path uses the same enclosure.

`SceneManager` queues operations FIFO and returns a handle immediately for a pending scene. Pending scenes enter the stack at a synchronization point. Invalid indices and empty pops are ignored. Managed scenes receive create, enter, exit and destroy hooks. Pause and resume track update eligibility. Manager resize hooks report framebuffer dimensions, while standalone `Scene2D::resize` changes the logical resolution. Transparent overlays preserve existing pixels unless they explicitly set their clear policy. Update and input propagation have independent flags.

With `Config::automatic_scenes` enabled, BLAH polls host input, runs the application update callback, reports framebuffer size, dispatches scene input, and updates the scene manager on the configured timestep. It runs the application render callback before managed rendering. Shutdown releases scenes and pooled targets before the renderer. Set `automatic_scenes` to false for manual scheduling or use independent scenes and managers.

A transition captures the visible stacks before and after the operation. Retired scenes stay alive until completion or cancellation. The default transition blocks input and updates the incoming stack. A transition can update both stacks, with shared entries updated once, or freeze both. Live captures refresh each render, while still captures refresh on target resize. Operations arriving during a transition wait in the FIFO. Cancellation commits the incoming stack and omits the transition end callbacks. Nonpositive and nonfinite durations take effect immediately.

Custom Slang transitions use the existing Batch vertex stage. See [transition.slang](transition.slang) and [transition_shader.h](transition_shader.h) for the bindings and build integration. The primary framebuffer texture is `u_outgoing`. The uniforms `u_progress`, `u_elapsed` and `u_resolution` describe the current transition. The example uses the standard Batch position and UV inputs.

## Migrating

Use `Scene2D::create<T>()`, `create_at<T>()`, `ObjectHandle2D`, setters, and `Drawable2D::on_draw()` in place of the old `Node2D` registry, typed scene components and `RenderQueue2D` adapter. Use `Scene2D::render()` to render to a target, or `Scene2D::submit()` to append scene geometry to a caller-owned Batch. Immediate-mode `Batch` remains available on its own.

## Tests and measurements

Enable `BLAH_SCENE2D_TESTS` to build the CPU regression suite and benchmark. Run the tests through CTest in the BLAH build directory. Run `blah_scene2d_tests --graphics` for framebuffer readback tests on an OpenGL-capable environment. SDL's offscreen driver can run these tests with Mesa software rendering on Linux. Run `blah_scene2d_benchmark` for hierarchy timings and add `--graphics` for textured batching, tile and particle submission, and transition timings. These are CPU timings and submission counts. Linux runs also report peak resident process memory. GPU execution time and allocator-level memory are outside the measurements.


The current renderer submits sprite batches and particles through dynamic Batch geometry. Per-instance GPU submission and scene-wide object allocation pools are future optimizations. Masking uses scissors, and tile chunks cache quads and their transforms for Batch submission. Text layout wraps at glyph boundaries and uses SpriteFont glyphs and kerning. It does not provide bidirectional shaping or a text widget's caret rendering.
