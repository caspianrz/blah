# Virtual assets in Blah

A virtual identifier has the form `@namespace/relative.identifier.ext`.
`@namespace.relative.identifier.ext` also resolves to the same entry. An index maps `ui/icons/settings.aseprite` to `ui.icons.settings.aseprite` and
records the original path. Identifiers use case-sensitive UTF-8 byte comparisons
on every platform. A literal dot stays a dot, so indexing both
`ui/icons/settings.aseprite` and `ui/icons.settings.aseprite` reports a
collision. Adding a different mount under the same namespace is how applications
intentionally override an identifier.

## Mounts and resource loading

```cpp
#include <blah_resource_manager.h>

Blah::ResourceManager resources;
auto& vfs = resources.filesystem();

auto base = development
    ? vfs.mount_directory("@assets", "assets")
    : vfs.mount_archive("@assets", "assets.pak");
auto font = resources.load<Blah::Font>("@assets/fonts.monocraft.ttf");
auto sound = resources.load<Blah::Audio>("@assets/audio.click.wav");
auto sprite = resources.load<Blah::Aseprite>("@assets/ui.button.aseprite");

auto file = vfs.resolve("@assets/ui.button.aseprite");
if (file) {
    auto stream = file.open(); // Blah::Stream
    const auto& original_path = file.metadata().path;
}

auto overlay = vfs.mount_archive("@assets", "override.pak", 20);
vfs.unmount(overlay);
```

Mount operations validate and index before publishing a mount. Higher priority
wins, with the most recently mounted provider winning ties. Unmount by id to
remove one provider or by namespace to remove every provider in it.
`exists()` and `files()` report the current visible index. File handles retain
the selected provider, and open streams survive unmounts. Each stream has its
own cursor. Use separate streams for concurrent reads.

`mount_memory` accepts a complete PAK image and copies it. Custom providers
implement `ResourceProvider::files` and `open` with relative identifiers and
original paths. Providers must support concurrent calls to `open` and retain
backing storage as long as it is referenced. Mount functions, resource I/O
failures, and malformed PAK data report errors with exceptions.

For loose assets, call `base = vfs.refresh_directory(base)` from your file
watcher or reload command. Refresh rebuilds the index atomically, notices
additions and removals, and assigns a new cache identity at the same priority.
Loose file contents can change on disk, including through an already resolved
file handle. Treat mounted archives as immutable and publish replacements via
a new mount.

ResourceManager caches by mount id, relative resource identifier, resource
type, and loader parameter key. Custom loaders can specialize `ResourceLoader`
or supply a decoder and parameter key to `load` and `finish`. Include all
options that affect the decoded result in the key. `clear_cache` releases the
manager's cache ownership and allows physical paths to reload. Existing handles
retain their objects. Existing physical-path asset APIs still work, and the
manager also accepts physical paths. Built-in stream loaders cover fonts, audio,
textures, and Aseprite files. Atlas-enabled builds also provide
`ResourceLoader<SpriteAsset>` and the atlas policies described below.

Construct and use the manager on the graphics thread for GPU-backed loads.
In threaded builds, `load_async(path)` reads bytes on a worker; poll or wait
for its future, then pass the prepared data to `finish<T>` on the manager
thread. The prepared data retains the original mount identity across overrides.
Non-threaded builds, including the default WebAssembly build, use synchronous
loading.

## Command line

Build the tool without SDL or graphics dependencies.

```sh
cmake -S tools/pak -B build/pak
cmake --build build/pak --config Release
blah-pak pack assets shared-assets -o assets.pak --mount assets --exclude '**/*.tmp'
blah-pak list assets.pak
blah-pak inspect assets.pak
blah-pak verify assets.pak
blah-pak extract assets.pak -o extracted
```

The mount argument validates the intended namespace. Archive identifiers
are namespace-relative so the same archive can be mounted under another
namespace at runtime. Include and exclude patterns match relative paths. `*`
and `?` stay within a component, and `**` can span directory separators.
Exclusions take precedence. An unchanged archive keeps its original bytes and
timestamp. Extraction stages files and publishes the directory after validating
all entries. The destination must be new. Source roots and entries reached
through symlinks are rejected, as are Windows reparse points. Package and
extract under parent directories you control.

`blah-pak pack --config resources.toml` builds every package in the file.
`--package NAME` selects one and permits an `-o` override. The configuration
supports `[[package]]` tables with string values and string arrays, comments,
and multiline arrays. Paths are relative to the configuration file.

```toml
[[package]]
name = "assets"
mount = "@assets"
output = "packages/assets.pak"
directories = ["assets", "shared-assets"]
include = ["**/*"]
exclude = ["**/.DS_Store", "**/*.tmp"]
compression = "none"
```

## CMake

After adding Blah, declare each package against its consuming executable.

```cmake
blah_add_resource_package(
    TARGET example
    NAME assets
    MOUNT assets
    DIRECTORIES "${CMAKE_CURRENT_SOURCE_DIR}/assets"
    EXCLUDE "**/*.tmp"
    OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/assets.pak"
)
```

For a configuration file, replace `MOUNT`, `DIRECTORIES`, and filters with
`CONFIG resources.toml`. `NAME` selects the package and `OUTPUT` sets its
build-tree location. A depfile tracks included files and scanned directories
for modifications, additions and removals. A native build copies the archive
alongside the executable. Installation defaults to the executable install
directory and accepts `INSTALL_DESTINATION` or `NO_INSTALL`.

Cross-builds build a separate host executable, or use one supplied through
`BLAH_HOST_PAK_TOOL`. Emscripten delivers each PAK with `--preload-file`
at `/archive-name.pak` by default. Override the virtual runtime location
with `WEB_PATH` and distribute the generated Emscripten data file with the
application. Set `BLAH_RESOURCE_TESTS=ON` for the native regression suite.

## Texture atlases

Set `BLAH_ATLAS_JSON_INCLUDE_DIR` at CMake configure time to the directory
containing your existing `nlohmann/json.hpp` header. This enables atlas loading
in Blah and atlas generation in the host PAK tool. Standalone tools configured
from `tools/pak` accept the same option. If supplying `BLAH_HOST_PAK_TOOL`,
build that executable with atlas support too.

Add an `atlas = "atlas.json"` field to the existing `[[package]]` table.
The filename is relative to that TOML file. Alternatively, pass
`ATLAS_CONFIG` to `blah_add_resource_package` or `--atlas` to `blah-pak pack`.
For example:

```json
{
  "max_size": 4096,
  "padding": 2,
  "extrude": 1,
  "exclude_patterns": ["palette-swapped/**", "runtime-editable/**"],
  "groups": [
    {"name": "ui", "include": ["ui/**/*.aseprite"], "max_size": 2048},
    {"name": "environment", "include": ["environment/**/*.aseprite"]}
  ]
}
```

Group order determines which group receives a matching sprite. Unmatched and
excluded sprites remain original resources. Atlas patterns use the same
case-sensitive glob syntax as package filters. The size limit is 2048 by
default and can be set to 2048 or 4096 globally or per group. Pages are
automatically split and cropped to the smallest power-of-two square that
contains their allocated frames. Padding defaults to two pixels and edge
extrusion to one pixel. Set `"enabled": false` to disable page generation.

The packer scans the package's configured source directories and generates
pages only for eligible Aseprite entries. Aseprite files stay byte-identical
in the PAK, including files used by an atlas. Indexed sprites and assets that
exceed atlas or decoder limits stay original and are reported by the packer.
Atlas pages use full frame canvases and retain frame durations, tags, slices,
pivots, and nine-slice centers. Use an original resource when you need access
to source layers, cels, or palettes.

The `__generated/atlases/` directory in the archive contains
`manifest.json`, along with PNG and JSON files such as `ui_0.png` and
`ui_0.json`. These are regular PAK entries accessible through the VFS.
Source paths that collide with the reserved `__generated` namespace are
rejected. The archive uses the existing version 1 PAK format and version 1
atlas metadata, with fingerprints added for source and page validation.

```cpp
using Blah::AtlasPolicy;
using Blah::SpriteAsset;
auto sprite = resources.load<SpriteAsset>("@assets/ui.button.aseprite");
auto original = resources.load<SpriteAsset>(
    "@assets/ui.button.aseprite", AtlasPolicy::OriginalOnly);
auto packed = resources.load<SpriteAsset>(
    "@assets/ui.button.aseprite", AtlasPolicy::RequireAtlas);
```

- `PreferAtlas` is the default for `SpriteAsset`. Missing, stale, invalid, or
  incompatible atlas data falls back to the original sprite.
- `OriginalOnly` exposes the Aseprite source data and uses standalone textures.
  Use it for sprites with custom sampling, editable texture data, or layer and
  palette workflows. `load<Aseprite>` also provides direct source access.
- `RequireAtlas` returns an empty handle when the selected mount lacks a
  usable atlas representation. Loading policies have separate cache entries.

`SpriteAsset::subtexture` and `AnimationClip2D::from_aseprite` use the shared
page texture. Blah batches atlas pages with nearest-neighbor filtering and
clamped sampling. GPU uploads occur on first use, once per page, and subtexture
handles retain the texture. `SpriteAsset::diagnostics()` reports shared page
memory once.

CMake runs the host PAK tool after asset changes. The tool builds pages and
metadata in the build tree next to the archive, with a fingerprint cache per
group. The package depfile follows source directories, files, atlas
configuration, and generated entries. Distribution consumes the completed
archive. The packer removes stale pages, regenerates changed groups, and
publishes the finished PAK atomically. Set `BLAH_RESOURCE_GPU_TESTS=ON` along
with `BLAH_RESOURCE_TESTS=ON` to test GPU sharing on a machine with a renderer.

Mount a source directory for development without generating atlases. To use
atlases with a directory provider, mount a directory that also contains the
generated entries, such as an extracted archive. Refresh the directory mount
on the manager thread after publishing a new generation to make added or
removed paths visible. A source edit invalidates its mapping by content. The
manifest is published after the pages, and the loader checks page fingerprints
before accepting the generation. Existing sprite and subtexture handles retain
the data they loaded. Remount a replaced PAK to publish it to the manager.


## PAK v1 binary format

All integers are unsigned and little-endian. Strings are prefixed with a
32-bit byte length and contain no terminator. Offsets are relative to byte
zero. Numeric fields are written individually.

| Region | Fields in order |
| --- | --- |
| Header | ASCII `BPAK`, version u32, entry count u64, index offset u64 |
| Data | Contiguous entry payloads in ascending identifier byte order |
| Index | For each entry, identifier string, original path string, offset u64, stored length u64, decoded length u64, compression method u32, CRC-32 u32 |

Version 1 accepts method `0` for uncompressed entries. The two length fields
must match. CRC-32 uses the IEEE polynomial and covers the resource bytes.
The index ends at EOF. The reader bounds the index to 64 MiB, the entry count
to 100,000, and each path and identifier to 4,096 bytes. It checks sorted
unique identifiers, path safety, exact index length, and the contiguous
data layout before opening entries. The runtime validates checksums when
opening individual resources. `verify` reads and validates all entries.
Disk-backed mounts keep the index in memory and read payloads from the open
archive file.
