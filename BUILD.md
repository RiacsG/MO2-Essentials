# Building MO2 Essentials 1.0.0

Internal source revision: `4.6.3d.2tjo` (leave `src/REVISION.txt` unchanged for this release).

## Environment

Use Windows x64, Visual Studio 2022 with C++ desktop development tools, CMake 3.30 or newer, Git, and Qt 6.7.1 with a compatible MSVC 64-bit kit (the archived project used the `msvc2019_64` Qt kit). The original CMake project fetches Boost 1.85.0, MO2 2.5.2 source and UIBase, and usvfs v0.5.6.2. Internet access and working upstream archives are required. Set `PYTHON_ROOT` if your MO2 CMake environment requires it. The original native header patches in `diff/` are applied by CMake.

## Configure and compile

Open a Visual Studio developer terminal (PowerShell). Set the Qt path to your installed kit:

```powershell
$env:QT_ROOT = 'C:/Qt/6.7.1/msvc2019_64'
cmake --preset msvc-2022 -DMO2_ESSENTIALS_DIAGNOSTIC:BOOL=OFF
cmake --build build --config RelWithDebInfo --target SubSeparator --parallel
```

Copy `build/src/RelWithDebInfo/SubSeparator.dll` to a separate output directory and rename the copy `MO2_essentials.dll` (Normal). For Diagnostic, reconfigure with `-DMO2_ESSENTIALS_DIAGNOSTIC:BOOL=ON`, build the same target, and copy the DLL to a different output directory. Restore the option to OFF for subsequent Normal builds. Never install both editions simultaneously. The default build is Normal.

The shipped DLLs are the user-tested privacy-safe Windows builds. The 24 source-manifest inputs match the verified build snapshot; the public CMake preset uses portable environment variables rather than local machine paths. The MSVC linker records only the PDB filename via `/PDBALTPATH:SubSeparator.pdb`. These generalized build instructions and portable preset have not been exercised in an independent fresh Windows environment; an independent clean rebuild is not asserted. Build and test in a disposable MO2 2.5.2 instance before distributing replacement binaries.

## Upstream source and build dependencies

The exact versioned archive URLs and patches are in the root `CMakeLists.txt`. In particular, MO2's version-pinned source and UIBase are obtained from [MO2 2.5.2](https://github.com/ModOrganizer2/modorganizer/releases/tag/v2.5.2), usvfs from [usvfs v0.5.6.2](https://github.com/ModOrganizer2/usvfs/tree/v0.5.6.2), and Boost source from [Boost 1.85.0](https://www.boost.org/users/history/version_1_85_0.html). Qt source is available from [Qt's source archives](https://download.qt.io/archive/qt/6.7/6.7.1/single/). Consult each dependency's license. The MO2 source and UIBase development archives, usvfs source and Boost development archive were obtained during release preparation; the Qt source archive was located on its official server. The dependency sources are not bundled here. The exact MO2 source archive includes UIBase implementation sources. See the pinned archive locations in CMakeLists.txt; Boost and Qt source are linked above. Maintain availability of the required corresponding sources when distributing binaries.
