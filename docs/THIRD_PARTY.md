# Third-party libraries and build configuration

This document describes the third-party libraries used by the `original`
branch (the gamepad-adapted game without the Lua/LLVM plugin stack). It
records the versions and configuration of the build validated on 2026-12-20.

There are no vendored third-party sources on this branch. `/third_party/` is
ignored in `.gitignore`; any files there belong to the separate `plugin`
branch and are not used by this build.

## Direct native dependencies

The engine links these libraries directly through CMake:

| Library | Role | Windows build (MSYS2 UCRT64) | Android build (vcpkg, arm64-v8a) |
| --- | --- | --- | --- |
| libopenmpt | Module music playback | 0.8.10+release.autotools | 0.8.7#1 |
| mpg123 | MP3 decoding used by libopenmpt | 1.34.1 | 1.33.7#1 |
| libvorbis / libvorbisfile | Ogg Vorbis decoding | 1.3.7 / 1.3.7 | 1.3.7#4 |
| libogg | Ogg container | 1.3.6 | 1.3.6#1 |
| libpng | PNG decoding | 1.6.59 | 1.6.59 |
| libjpeg-turbo (`libjpeg`) | JPEG decoding | 3.2.2 (JPEG ABI 80) | 3.2.0#1 |
| zlib | Deflate/inflate | 1.4 | 1.3.2#2 |

Android's vcpkg install also contains these transitive packages:
`libspng 0.7.4#1`, `mpg123 1.33.7#1`, `libogg 1.3.6#1` (already listed
above). Vulkan support on Android uses the headers bundled with the NDK;
`vulkan-headers` is listed in `vcpkg.json` as a manifest dependency.

## Windows build (MSYS2 UCRT64)

Validated toolchain:

- CMake 4.5.1
- GCC 16.2.0 (MinGW-w64 UCRT64)
- Ninja 1.13.2
- x86_64, `BUILD_STATIC=ON`, `CMAKE_BUILD_TYPE=Release`
- Vulkan headers 363 for the optional Vulkan renderer
- D3D11/DXGI from the MinGW-w64 Windows SDK import libraries

Configure and build:

```powershell
$env:PATH = "D:\RUNTIME\msys64\ucrt64\bin;$env:PATH"
cmake -S . -B build-gamepad -G Ninja `
  -DCMAKE_BUILD_TYPE=Release -DBUILD_STATIC=ON `
  -DCONSOLE=OFF -DDO_FIX_BUGS=OFF -DLOW_MEMORY=OFF -DPVZ_DEBUG=OFF
cmake --build build-gamepad -j 8
```

CMake locates the libraries through `find_package(ZLIB/JPEG/PNG ...)`,
`find_library(...)`, and pkg-config-like MSYS2 installation prefixes. The
Windows versions above are the packages present in this machine's MSYS2
UCRT64 installation; unlike Android they are not pinned by a vcpkg manifest.

The actual Windows link line includes:

`libopenmpt`, `libmpg123`, `libvorbisfile`, `libvorbis`, `libogg`,
`libpng`, `libjpeg`, `libz`, `d3d11`, `dxgi`, OpenGL, XInput and the normal
Windows system libraries.

FluidSynth 2.6.4, libgme 0.6.6, Opus 1.6.1, OpusFile 0.12 and WavPack 5.9.0
are installed in the same MSYS2 prefix and may be reported by dependency
probing, but they are **not** on the link line and are not required by this
build.

## Android build

Validated toolchain:

- Android Gradle Plugin 8.13.2
- Gradle 8.13 (`android/gradle/wrapper/gradle-wrapper.properties`)
- Android NDK 27.0.12077973
- Android ABI `arm64-v8a` (native library is `libpvz-portable.so`)
- Java 21 (Android Studio JBR 21.0.8)
- compileSdk 36, minSdk 24, targetSdk 36

The native dependency manifest is `vcpkg.json`:

```json
{
  "dependencies": [
    "libjpeg-turbo",
    "libopenmpt",
    "libpng",
    "libvorbis",
    "vulkan-headers",
    "zlib"
  ]
}
```

`vcpkg-configuration.json` pins the default registry baseline to
`e8709ee8703328fe121eab33cda73a406a7626b7`. The installed arm64-android
versions for this build are the ones in the dependency table above.
`android/app/build.gradle` uses `VCPKG_ROOT/installed/arm64-android` as the
prefix and sets `CMAKE_FIND_ROOT_PATH_MODE_LIBRARY/INCLUDE/PACKAGE=NEVER` for
the cross build. Without `VCPKG_ROOT`, the Gradle build does not pass a vcpkg
prefix. The Android project also uses:

- `androidx.appcompat:appcompat:1.7.1`
- `androidx.activity:activity:1.12.2`
- `androidx.documentfile:documentfile:1.0.0`

Build from the `android` directory with Gradle 8.13:

```powershell
$env:VCPKG_ROOT = "D:\RUNTIME\vcpkg"
$env:ANDROID_HOME = "D:\RUNTIME\Android\Sdk"
$env:JAVA_HOME = "D:\App\android-studio\jbr"
gradle assembleDebug
```

## CMake switches used by the original build

```text
BUILD_STATIC=ON
CMAKE_BUILD_TYPE=Release
CONSOLE=OFF
DO_FIX_BUGS=OFF
LOW_MEMORY=OFF
PVZ_DEBUG=OFF
PVZP_ENABLE_VULKAN=ON         # if Vulkan headers are found
PVZP_ENABLE_D3D11=ON          # Windows, if D3D11 headers/libs are found
```

Both the Windows and Android builds depend on the normal Windows SDK/NDK
system libraries (winsock, GDI/user32, OpenGL, XInput, Vulkan/D3D11 on
Windows; Android log/EGL/GLES/Vulkan on Android). These are platform
components, not separately versioned third-party packages.
