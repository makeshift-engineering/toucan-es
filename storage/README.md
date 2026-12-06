# tstore

`tstore` is the storage engine for Toucan ES. It is a C++23 static library that
owns everything written to disk: the record batch codec, log segments and their
indexes, crash recovery, retention and compaction.

The broker is written in Go and links `libtstore` in-process through cgo. The
only boundary between the two is the plain C11 header
[`include/tstore/tstore.h`](include/tstore/tstore.h); no C++ types cross it.

## Requirements

| Tool           | Version                                                                                     |
| -------------- | ------------------------------------------------------------------------------------------- |
| CMake          | 4.5 or newer                                                                                |
| Ninja          | any recent release                                                                          |
| C/C++ compiler | GCC or Clang with C++23 support; MSVC on Windows                                            |
| vcpkg          | a checkout of [vcpkg](https://github.com/microsoft/vcpkg), with `VCPKG_ROOT` pointing at it |

Third-party libraries (zlib, snappy, lz4, zstd, crc32c, fmt, spdlog,
GoogleTest, Google Benchmark) are declared in [`vcpkg.json`](vcpkg.json). vcpkg
downloads and builds them during the first configure, so that step takes a
while. Later configures reuse vcpkg's binary cache.

The sanitizer and fuzzing presets need Clang, and `fuzz` needs a Clang build
that includes libFuzzer. Apple Clang does not, so on macOS install LLVM from
Homebrew instead.

## Building

All commands are run from this directory (`storage/`).

```sh
export VCPKG_ROOT=/path/to/vcpkg

cmake --preset dev          # configure
cmake --build --preset dev  # build
ctest --preset dev          # run unit and golden tests
cmake --install build/dev   # install headers and libtstore.a
```

Each preset builds into `build/<preset>/` and installs into
`build/install/<preset>/`:

```
build/install/<preset>/
├── include/tstore/tstore.h
└── lib/libtstore.a        (tstore.lib with MSVC)
```

## Presets

| Preset     | Build type     | Compiler | Platforms    | Purpose                                        |
| ---------- | -------------- | -------- | ------------ | ---------------------------------------------- |
| `dev`      | Debug          | default  | all          | Day-to-day development and unit tests          |
| `release`  | RelWithDebInfo | default  | all          | The library linked into the broker, benchmarks |
| `asan`     | Debug          | Clang    | Linux, macOS | AddressSanitizer + UndefinedBehaviorSanitizer  |
| `tsan`     | Debug          | Clang    | Linux, macOS | ThreadSanitizer for concurrency tests          |
| `fuzz`     | Debug          | Clang    | Linux, macOS | libFuzzer instrumentation (no tests run)       |
| `coverage` | Debug          | GCC      | Linux        | gcov coverage data                             |

"default" means whatever compiler CMake finds first on the system (usually
GCC on Linux, Apple Clang on macOS, MSVC on Windows). The next section explains
how to pick a different one.

Warnings are treated as errors in every preset except `fuzz`. To turn this off
for a local build, pass `-DTSTORE_WARNINGS_AS_ERRORS=OFF` at configure time.

## Choosing a compiler

CMake picks the compiler once, the first time a build directory is configured,
and caches the choice. To switch compilers, either reconfigure with `--fresh`
or use a separate build directory.

### Environment variables

Set `CC` and `CXX` for the configure step:

```sh
CC=clang CXX=clang++ cmake --preset dev --fresh
cmake --build --preset dev
```

```sh
CC=gcc-14 CXX=g++-14 cmake --preset dev --fresh
```

`--fresh` throws away the cached compiler from the previous configure.
Without it, CMake keeps using the old one and ignores `CC`/`CXX`.

### Command-line overrides

Set the compiler with `-D`. Add `-B` to give the build its own directory, so it
sits next to the default one instead of replacing it:

```sh
cmake --preset release -B build/release-clang \
      -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++
cmake --build build/release-clang
ctest --test-dir build/release-clang -L "unit|golden"
```

Build and test presets point at the preset's own directory, so for a
directory chosen with `-B`, call `cmake --build` and `ctest` on that path
directly, as above.

### Personal presets

If you switch compilers often, define your own presets in
`CMakeUserPresets.json` in this directory. The file is gitignored, and its
presets can inherit from the ones in `CMakePresets.json`:

```json
{
  "version": 6,
  "configurePresets": [
    {
      "name": "dev-clang",
      "inherits": "dev",
      "cacheVariables": {
        "CMAKE_C_COMPILER": "clang",
        "CMAKE_CXX_COMPILER": "clang++"
      }
    }
  ],
  "buildPresets": [{ "name": "dev-clang", "configurePreset": "dev-clang" }],
  "testPresets": [
    { "name": "dev-clang", "inherits": "base", "configurePreset": "dev-clang" }
  ]
}
```

```sh
cmake --preset dev-clang
cmake --build --preset dev-clang
ctest --preset dev-clang
```

Personal presets also show up in IDEs that read CMake presets (VS Code CMake
Tools, CLion, Visual Studio).

### Windows

The MSVC compiler is only found from a Developer Command Prompt or Developer
PowerShell for Visual Studio, because Ninja does not set up the MSVC
environment itself. Run the commands above from one of those. To use
`clang-cl` instead, add `-DCMAKE_C_COMPILER=clang-cl -DCMAKE_CXX_COMPILER=clang-cl`.

## Platform notes

The project builds and links its dependencies statically, so the broker binary
needs no shared libraries beyond the C++ runtime.

- **Linux and macOS**: vcpkg's default triplets (`x64-linux`, `arm64-linux`,
  `arm64-osx`, `x64-osx`) are already static. Nothing to configure.
- **Windows**: vcpkg defaults to a dynamic triplet, so `CMakeLists.txt` selects
  `x64-windows-static` when no triplet is given, and builds against the static
  MSVC runtime to match. Only x64 is picked automatically; on ARM64, pass
  `-DVCPKG_TARGET_TRIPLET=arm64-windows-static`.
- **Windows with cgo**: Go's cgo needs a MinGW toolchain and cannot link MSVC
  libraries. To build a `libtstore.a` the broker can link, configure with
  `-DVCPKG_TARGET_TRIPLET=x64-mingw-static` and MinGW's `gcc`/`g++`.
- **C++23 library support** is still incomplete in Apple Clang and MSVC. If a
  build fails on those platforms but passes with GCC or LLVM Clang, check the
  compiler's C++23 status before anything else.

## Build options

| Option                      | Default | Description                                    |
| --------------------------- | ------- | ---------------------------------------------- |
| `TSTORE_WARNINGS_AS_ERRORS` | `ON`    | Fail the build on compiler warnings            |
| `TSTORE_ENABLE_ASAN`        | `OFF`   | AddressSanitizer + UndefinedBehaviorSanitizer  |
| `TSTORE_ENABLE_TSAN`        | `OFF`   | ThreadSanitizer (cannot be combined with ASan) |
| `BUILD_TESTING`             | `ON`    | Build the test suite                           |

The sanitizer options pass GCC/Clang flags and are not supported with MSVC.
There is no explicit check for this yet, so enabling them with MSVC fails at
compile time rather than at configure time.

## TODO

- **pkg-config file.** The Go build is expected to link through
  `pkg-config --libs tstore`, so the install step needs to generate a
  `tstore.pc` that lists `libtstore.a` followed by every static dependency and
  the C++ runtime (`-lstdc++ -lm -lpthread` on Linux, `-lc++` on macOS). Some
  vcpkg targets are thin wrappers that cannot be installed directly:
  `lz4::lz4` wraps `LZ4::lz4_static` and `zstd::libzstd` wraps
  `zstd::libzstd_static`, so the `.pc` must refer to the static targets.
- **Link the dependencies.** vcpkg installs every dependency in `vcpkg.json`,
  but `CMakeLists.txt` does not `find_package` or link any of them yet. Add each
  one alongside the first code that uses it.
- **Reject sanitizers on MSVC** at configure time with a clear error.
- **Install location.** Each preset installs into its own
  `build/install/<preset>/`, so a sanitizer build never replaces the release
  library. The Go side must point `PKG_CONFIG_PATH` at the preset it links
  against, normally `storage/build/install/release/lib/pkgconfig`.
