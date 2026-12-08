# tstore

`tstore` is the storage engine for Toucan ES. It is a C++23 static library that
owns everything written to disk: the record batch codec, log segments and their
indexes, crash recovery, retention and compaction.

The broker is written in Go and links `libtstore` in-process through cgo. The
only boundary between the two is the plain C11 header
[`include/tstore/tstore.h`](include/tstore/tstore.h); no C++ types cross it.

The interface and formats are specified in [`docs/contracts/`](../docs/contracts):

- [`storage-abi.md`](../docs/contracts/storage-abi.md): the C interface, memory
  ownership and concurrency rules
- [`record-batch.md`](../docs/contracts/record-batch.md): the record batch
  format shared with the Go codec
- [`on-disk.md`](../docs/contracts/on-disk.md): every file under a log dir, and
  crash recovery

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

## Development container

[`.devcontainer/`](../.devcontainer) defines a Fedora-based image with the
whole toolchain at pinned versions: GCC, Clang with the sanitizer and libFuzzer
runtimes, clang-format and clang-tidy from the same LLVM release, CMake, Ninja,
vcpkg at the manifest's `builtin-baseline`, and pkg-config, ccache, gcovr, gdb,
lldb, strace and perf. CI uses the same image, published as
`ghcr.io/makeshift-engineering/toucan-es-devcontainer`.

Open the repository in VS Code with the Dev Containers extension (or any tool
that supports `devcontainer.json`) and run:

```sh
make bootstrap storage storage-test
```

The vcpkg binary cache and the ccache directory live in Docker volumes, so
dependencies are only built once, even when the container is rebuilt.

The container is started with `SYS_PTRACE`, which gdb, lldb, strace and
LeakSanitizer need. `perf` also needs the host to allow it: set
`kernel.perf_event_paranoid` to 1 or lower on the host, or run the container
with `--privileged`.

To update a tool, change its version in the
[`Dockerfile`](../.devcontainer/Dockerfile) and rebuild. The vcpkg commit is
always read from `vcpkg.json`, so bumping the baseline there is enough.

## Make targets

The `Makefile` at the repository root wraps the commands in the next sections.
Every storage target takes a preset through `PRESET` (default `dev`):

| Target         | What it does                                                                         |
| -------------- | ------------------------------------------------------------------------------------ |
| `bootstrap`    | Checks tool versions, fetches vcpkg dependencies, installs the pre-commit hook       |
| `storage`      | Configures, builds and installs into `build/install/<preset>/`                       |
| `storage-test` | Builds and runs the unit and golden tests (`ctest -L "unit\|golden"`)                |
| `golden`       | Builds and runs the golden corpus tests only                                         |
| `coverage`     | Runs the tests with the `coverage` preset and writes an HTML line coverage report    |
| `fmt`          | Formats every C and C++ file under `storage/` with clang-format                      |
| `fmt-check`    | Fails if any of those files is not formatted                                         |
| `lint`         | Runs clang-tidy over `storage/`; with `LINT_BASE=<rev>`, only files changed since it |

```sh
make bootstrap                        # once per checkout
make storage storage-test             # dev preset
PRESET=asan make storage storage-test # with AddressSanitizer and UBSan
PRESET=release make storage           # the build the broker links against
make lint LINT_BASE=origin/main       # clang-tidy on files changed since main
```

`bootstrap` works outside the container too: it reports anything missing or
too old, and fetches the baseline commit into your vcpkg checkout if it is not
there yet. It warns if your clang-format's major version differs from the
container's, because other versions may format code differently from CI.

The pre-commit hook rejects commits whose staged C and C++ files under
`storage/` are not formatted; run `make fmt` and stage the result. It does not
replace an existing `pre-commit` hook. To bypass it for a single commit, use
`git commit --no-verify`.

## Continuous integration

[`.github/workflows/ci.yml`](../.github/workflows/ci.yml) runs these targets
inside the devcontainer image on every pull request and push to `main`:

| Job           | Runs                                                      | When                          |
| ------------- | --------------------------------------------------------- | ----------------------------- |
| `lint`        | `make fmt-check`, then `make lint` on the changed files   | storage changes               |
| `cpp (gcc)`   | `make storage-test` with the `dev` preset on GCC          | storage changes               |
| `cpp (clang)` | the same on Clang                                         | storage changes               |
| `cpp (asan)`  | `make storage-test` with the `asan` preset                | storage changes               |
| `tsan`        | `make storage-test` with the `tsan` preset                | concurrency-sensitive changes |
| `go-tstore`   | `release` build, installed and linked through `tstore.pc` | storage changes               |

"Storage changes" covers `storage/`, `spec/`, the devcontainer, the Makefile,
`scripts/`, the clang-format and clang-tidy configs and the workflow itself. A
job that does not apply is skipped, which counts as passing. Run the workflow
by hand (`workflow_dispatch`) to force every job. `tsan` runs when
`src/capi/handle_table.h`, `src/engine/`, `src/partition/` or `src/cleaner/`
changes. `go-tstore` only checks the link until the cgo binding exists; it then
runs the Go tests as well.

vcpkg binaries and ccache are cached per job, so a typical run rebuilds only
what changed. If a job fails, its CTest and vcpkg logs are attached to the run
as an artifact.

[`.github/workflows/nightly.yml`](../.github/workflows/nightly.yml) runs at
02:00 UTC, and by hand, for checks too slow for every pull request. It only
alerts; nothing in it is a required check.

| Job        | Runs                                                                   |
| ---------- | ---------------------------------------------------------------------- |
| `tsan`     | every test with the `tsan` preset, whatever changed                    |
| `coverage` | `make coverage`; the HTML report is attached to the run as an artifact |

## Golden corpus tests

`tstore_golden_tests` checks the engine against the golden corpus in
[`spec/testdata/`](../spec/testdata), as described in "Golden corpus" in
[`record-batch.md`](../docs/contracts/record-batch.md). CTest gets one test
per case directory, named `golden.<recordbatch|segments>.<case>`, which runs
the binary with that directory as its argument. The directory list is globbed
again on every build, so a new case gets its test on the next build. To use a
corpus elsewhere, configure with `-DTSTORE_TESTDATA_DIR=<path>`.

Until the record batch codec exists, a case only has to contain an
`expected.json`; it is then reported as skipped. With no corpus at all, a
single `golden.corpus` test is reported as skipped.

## Building

All commands are run from this directory (`storage/`).

```sh
export VCPKG_ROOT=/path/to/vcpkg

cmake --preset dev          # configure
cmake --build --preset dev  # build
ctest --preset dev          # run unit and golden tests
cmake --install build/dev   # install the header, libraries and tstore.pc
```

Each preset builds into `build/<preset>/` and installs into
`build/install/<preset>/`:

```
build/install/<preset>/
├── include/tstore/tstore.h
└── lib/
    ├── libtstore.a
    ├── libspdlog.a, libfmt.a, libsnappy.a, liblz4.a,
    │   libzstd.a, libcrc32c.a, libz.a
    └── pkgconfig/tstore.pc
```

Debug builds install the debug variants of some dependencies (`libspdlogd.a`,
`libfmtd.a`, `liblz4d.a`); `tstore.pc` always names the right ones. With MSVC
the archives use the `.lib` extension instead.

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

## Linking from Go

The broker links `libtstore.a` through cgo and finds it with pkg-config. A
static archive does not record its own dependencies, so the final link has to
list every dependency archive and the C++ runtime explicitly, in the right
order. The install step writes all of that into `tstore.pc`, which means the Go
side only needs:

```go
// #cgo pkg-config: tstore
// #include <tstore/tstore.h>
import "C"
```

and `PKG_CONFIG_PATH` pointing at the install tree when building:

```sh
cmake --preset release && cmake --build --preset release
cmake --install build/release

PKG_CONFIG_PATH="$PWD/build/install/release/lib/pkgconfig" go build ...
```

A few things to know:

- **Link against `release`.** Each preset has its own install tree so that a
  sanitizer or coverage build never replaces the library the broker links. An
  ASan-instrumented `libtstore.a` linked into a normal Go binary fails with
  undefined `__asan_*` symbols.
- **Only `tstore.h` is installed.** The dependency archives are installed so the
  linker can find them, but their headers are not. Go code talks to the C ABI
  and nothing else.
- **The install tree can be moved.** `tstore.pc` locates everything relative to
  itself, so copying `build/install/release` elsewhere (into a container image,
  for example) keeps working. Relocation requires both `CMAKE_INSTALL_LIBDIR`
  and `CMAKE_INSTALL_INCLUDEDIR` to be relative paths, as they are by default;
  nested ones such as `lib/x86_64-linux-gnu` are fine. If either is absolute,
  `tstore.pc` refers to that absolute location, which must then exist wherever
  the tree is used.
- **pkg-config is required** on the machine running `go build`. Use
  [pkgconf](https://github.com/pkgconf/pkgconf), which is what current Linux
  distributions, Homebrew and MSYS2 ship as `pkg-config`. On Windows, install it
  from MSYS2 alongside the MinGW toolchain.
- **Paths containing spaces** work with pkgconf, which escapes the install
  location when it expands `tstore.pc`. The older freedesktop `pkg-config`
  (0.29.x) has not been tested and may split such paths into separate
  arguments; if you are stuck with it, install to a path without spaces.

### Adding a dependency

1. Add the port to [`vcpkg.json`](vcpkg.json).
2. Add a `find_package` call in `CMakeLists.txt`.
3. Add its target to `TSTORE_DEPENDENCIES`. The list is in link order: put a
   library before any library it uses (`spdlog::spdlog` before `fmt::fmt`).

The target must be the one that owns the archive. Some vcpkg packages document
an alias that only forwards to the real target, and those cannot be installed
or written into `tstore.pc`. For example, use `LZ4::lz4_static` rather than
`lz4::lz4`, and `zstd::libzstd_static` rather than `zstd::libzstd`. If a
configure fails with "is not an executable or library", the target is such an
alias; its real name is in the package's `*Targets.cmake` file under
`build/<preset>/vcpkg_installed/<triplet>/share/<package>/`.

## Platform notes

The project builds and links its dependencies statically, so the broker binary
needs no shared libraries beyond the C++ runtime.

- **Linux and macOS**: vcpkg's default triplets (`x64-linux`, `arm64-linux`,
  `arm64-osx`, `x64-osx`) are already static. Nothing to configure.
- **Windows**: vcpkg defaults to a dynamic triplet, so when none is given
  `CMakeLists.txt` selects the static one for the target architecture
  (`x64-windows-static`, `arm64-windows-static` or `x86-windows-static`),
  taken from the Visual Studio developer prompt or the host CPU. The MSVC
  runtime follows the triplet: `/MT` for `*-static`, `/MD` for anything else.
- **Windows with cgo**: Go's cgo needs a MinGW toolchain and cannot link MSVC
  libraries. To build a `libtstore.a` the broker can link, use MinGW's
  `gcc`/`g++` with the `x64-mingw-static` triplet, either by passing
  `-DVCPKG_TARGET_TRIPLET=x64-mingw-static` or by setting
  `VCPKG_DEFAULT_TRIPLET=x64-mingw-static` in the environment. Configuring
  MinGW against an MSVC triplet (or the reverse) stops with an error.
- **Choosing a triplet** explicitly works the same on every platform: an
  explicit `-DVCPKG_TARGET_TRIPLET` wins, then the `VCPKG_DEFAULT_TRIPLET`
  environment variable, then the defaults above. The triplet is fixed when a
  build directory is first configured, so change it with `--fresh`.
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

Only tstore itself is instrumented; the vcpkg dependencies are prebuilt
without sanitizer flags. ASan and UBSan cope with that, but ThreadSanitizer
cannot see synchronization done inside uninstrumented code (spdlog's async
logger, for example) and may report false data races in tstore code that relies
on it. Treat TSan reports involving dependency code with suspicion until the
dependencies are built with a sanitizer triplet (see TODO).

## TODO

- **Reject sanitizers on MSVC** at configure time with a clear error.
- **Test `tstore.pc` on macOS and Windows (MinGW).** It takes the C++ runtime
  from the compiler CMake detected, but so far it has only been exercised end
  to end on Linux.
- **Sanitizer triplets.** Once tstore uses threads and spdlog, add vcpkg overlay
  triplets that build the dependencies with `-fsanitize=thread` (and
  `address`) and point the `tsan`/`asan` presets at them.
