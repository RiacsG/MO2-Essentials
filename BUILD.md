# Building MO2 Essentials v1.1.0

This is a Windows x64 CMake project for MO2 2.5.2. The source's internal revision
is `4.6.3d.2tjy.5rc2`. The public label is v1.1.0. The existing CMake project
version (0.3.2) and MO2 plugin metadata (0.4.4) have been preserved.

## Layout

| Path | Purpose |
| --- | --- |
| `CMakeLists.txt` | Dependency population and main CMake configuration |
| `diff/` | Three MO2 header patches applied by CMake |
| `modorganizer/` | MO2 adapter and precompiled header |
| `src/` | Plugin implementation and translations |
| `CMakePresets.json` | Portable MSVC x64 preset; reads local environment variables |
| `clean-depth-markers.patch` | Historical reference only; not applied by the current root CMake |

## Toolchain

The supplied project targets Visual Studio 2022 x64, C++20 and CMake 3.30+
with Qt 6.7.1 (MSVC 2019 x64 package), Python 3.12, Git and Windows SDK.
Exact compatible installed versions must be confirmed for your environment.
The supplied build logs identify MSVC 19.44.35230.0; a working set of
historical toolchain and dependency bytes is not established by these notes.

## Dependencies named by the source

| Component | Reference in CMake |
| --- | --- |
| Boost | MOB `2.5-dependencies/boost_prebuilt_1_85_0.7z` |
| MO2 sources | ModOrganizer2/modorganizer `v2.5.2/Mod.Organizer-2.5.2-src.7z` |
| UIBase | ModOrganizer2/modorganizer `v2.5.2/Mod.Organizer-2.5.2-uibase.7z` |
| USVFS | ModOrganizer2/usvfs tag `v0.5.6.2` |

The root CMake uses FetchContent. It can retrieve dependencies and run
`git apply` for the three MO2 header patches. It imports UIBase, includes the
MO2 CMake helpers and compiles the MO2 adapter and plugin. The historical clean-depth-markers
patch is not a separate step to apply to this source. The listed release
references and tag are configuration inputs; their use here does not
authenticate downloaded bytes. Dependency archives are not included.

Review upstream provenance, licenses, CMake imports, generated targets and
toolchain paths. Use a separate disposable local build environment. This
configuration is not a network or filesystem isolation boundary. Do not
configure against a production MO2 installation.

## Example dual-edition build

These are proposed manual commands for a reviewed Windows source copy, not
commands executed as part of packaging. Set `QT_ROOT` and `PYTHON_ROOT` to
your real local directories. Use a Visual Studio 2022 Developer Command
Prompt (cmd.exe) opened at the source root. Run one line at a time and stop after any
configure or build error. The normal and diagnostic build directories are
separate so that their cache settings cannot be mixed.

```bat
set "QT_ROOT=C:\Qt\6.7.1\msvc2019_64"
set "PYTHON_ROOT=C:\Path\To\Python312"

cmake -S . -B build/Normal -G "Visual Studio 17 2022" -A x64 "-DQT_ROOT:PATH=%QT_ROOT%" "-DCMAKE_PREFIX_PATH=%QT_ROOT%" "-DPYTHON_ROOT:PATH=%PYTHON_ROOT%" -DMO2_ESSENTIALS_DIAGNOSTIC:BOOL=OFF
cmake --build build/Normal --config RelWithDebInfo --target SubSeparator --parallel 8

cmake -S . -B build/Diagnostic -G "Visual Studio 17 2022" -A x64 "-DQT_ROOT:PATH=%QT_ROOT%" "-DCMAKE_PREFIX_PATH=%QT_ROOT%" "-DPYTHON_ROOT:PATH=%PYTHON_ROOT%" -DMO2_ESSENTIALS_DIAGNOSTIC:BOOL=ON
cmake --build build/Diagnostic --config RelWithDebInfo --target SubSeparator --parallel 8
```

Expected plugin build products:

- `build/Normal/src/RelWithDebInfo/SubSeparator.dll`
- `build/Diagnostic/src/RelWithDebInfo/SubSeparator.dll`

The distributed filename is `MO2_essentials.dll`; a binary archive contains
it under `plugins/`. Review each edition, calculate its checksum, and test
it in an isolated MO2 instance before distribution.

## Optional single-edition preset

The existing preset names `msvc-2022` and `release` are retained. The
configure preset now chooses x64 explicitly, reads `QT_ROOT` and
`PYTHON_ROOT` from the environment and defaults to the Normal edition.
The build preset selects the SubSeparator target. After setting the same
environment variables as above, a fresh source copy can use:

```bat
cmake --preset msvc-2022
cmake --build --preset release --parallel 8
```

This convenience route uses its own `build` configuration, not the
`build/Normal` and `build/Diagnostic` configurations above. Prefer the
explicit dual-edition commands when building both editions. Do not reuse
a cache from another source copy or edition. Never run both binary editions
at once.

## Verification

`SOURCE-MANIFEST.sha256` covers the files in this exported source tree except
itself. The repository includes `.gitattributes` to preserve byte-level line
endings on Git checkouts. Verify the final committed files against the
manifest as well. A release's `SHA256SUMS.txt` covers the three release ZIPs. On Windows,
`Get-FileHash -Algorithm SHA256 -LiteralPath <file>` can calculate the digest of
a specific file. These are integrity checks, not proof of build causation.

The source distribution is a curated copy of the supplied RC2 project.
The public CMake preset has been adapted for portability; the application
source, revision, dependency declarations, native patches, license and
compiled DLLs were not changed by that packaging correction.
A rebuild from this package and independent historic build/dependency
provenance have not been established by packaging. Do not claim a
reproducible build solely from matching ZIP checksums.
