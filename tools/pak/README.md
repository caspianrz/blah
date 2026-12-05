# Virtual assets in Blah

A virtual identifier has the form `@namespace/relative.identifier.ext`. An
index maps `ui/icons/settings.aseprite` to `ui.icons.settings.aseprite` and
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
textures, and Aseprite files. Builds enabling Blah's atlas feature also provide
`ResourceLoader<SpriteAsset>` for standalone Aseprite streams.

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
