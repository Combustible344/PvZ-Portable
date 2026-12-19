# Third-party libraries and build configuration

This document covers the third-party libraries used by the engine and by the
plugin stack on the `plugin` branch. The engine builds with the system/MSYS2
packages listed in the engine section; the optional plugin stack additionally
uses the vendored sources under `third_party/`, which Git ignores. The
`original` branch builds without the vendored plugin stack.

## Engine dependencies

### Direct native dependencies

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

### Windows build (MSYS2 UCRT64)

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

### Android build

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

### CMake switches used by the engine build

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

## Vendored plugin dependencies

The sources under `third_party/` are build inputs, not part of this repository.
The whole directory is ignored by Git and was removed from the `plugin`
branch history. A fresh checkout must restore the following files before
configuring CMake.

The build does not use system libcurl, OpenSSL or Schannel. Windows and
Android both build the same in-tree libcurl + mbedTLS HTTPS stack. The only
network transport code in the project is `src/Plugin/PvzpLlmHttp.cpp`.

### Required versions

| Local directory | Version | Source archive | SHA-256 |
| --- | --- | --- | --- |
| `third_party/lua` | Lua 5.4.7 | [lua-5.4.7.tar.gz](https://www.lua.org/ftp/lua-5.4.7.tar.gz) | `9fbf5e28ef86c69858f6d3d34eccc32e911c1a28b4120ff3e84aaa70cfbf1e30` |
| `third_party/imgui` | Dear ImGui 1.92.7-docking (`IMGUI_VERSION_NUM` 19270) | `imgui-1.92.7-docking.zip` | `59a30664ea9dd80803f936ba9726c9ddbee431dfe1708e217da86bb069f251a8` |
| `third_party/imgui_lua_bindings` | gomgen fork snapshot (generated against ImGui 1.92) | `imgui_lua_bindings_gomgen-master.zip` | `df67ba01547e4df0087a88f12a393fa25cec4acd87d7df89bab3a5872fdbfe7a` |
| `third_party/curl` | curl master snapshot, reports libcurl 8.24.1-DEV | `curl-master.zip` | `554ca28bcdd8de1e978d71b725cf713e9d24e9fc5211b4cf19913ce6b13503a1` |
| `third_party/mbedtls` | Mbed TLS 4.3.0 official release, including `framework` and `tf-psa-crypto` | [mbedtls-4.3.0.tar.bz2](https://github.com/Mbed-TLS/mbedtls/releases/download/mbedtls-4.3.0/mbedtls-4.3.0.tar.bz2) | `1c87cba094cb40f097ebe0eba440a74939b71dab4e1d0d566bc90749ff381d18` |
| `third_party/cacert.pem` | Mozilla CA bundle, 180,979 bytes, copied from MSYS2 UCRT64 `etc/ssl/cert.pem` | [curl CA bundle](https://curl.se/ca/cacert.pem) | `fcc1dad553ea6fcf9a8d631f9bb58601bc58b78c03d456a9ef781b44fd1a7660` |

The ImGui docking sources must be the 1.92.7-docking revision, not the 1.92.9
archive. The generated Lua bindings use the gomgen fork; the only local change
in those generated files is removing the nonexistent
`ImGuiPopupFlags_MouseButtonDefault_` constant registration.

For mbedTLS, do **not** use GitHub's automatically generated "Source code
(zip)" snapshot. Use the official `mbedtls-4.3.0.tar.bz2` release asset; the
official archive includes the `framework` and `tf-psa-crypto` submodules that
CMake requires. Extract it so these paths exist:

```text
third_party/mbedtls/CMakeLists.txt
third_party/mbedtls/framework/CMakeLists.txt
third_party/mbedtls/tf-psa-crypto/CMakeLists.txt
```

### Directory layout

After extraction, the build expects:

```text
third_party/
    cacert.pem
    curl/                       # curl-master, including include/ and lib/
    imgui/                      # imgui 1.92.7-docking
    imgui_lua_bindings/         # generated .cpp files + luawrap_runtime.h
    lua/src/                    # Lua 5.4.7 C sources
    mbedtls/                    # official Mbed TLS 4.3.0 release
```

Restore the archives from their temporary download directory (the names
above are what the previous working copies used). Extract:

```powershell
# Lua tar.gz, ImGui zip, bindings zip, curl zip: extract normally.
# mbedTLS: Windows tar may lack bzip2; use 7-Zip/Python or an MSYS2 tar with
# bzip2 available. Do not flatten away its subdirectories.
```

For the CA bundle, copy the MSYS2 file into place:

```powershell
Copy-Item D:\RUNTIME\msys64\ucrt64\etc\ssl\cert.pem third_party\cacert.pem
```

The CA SHA-256 above corresponds to the bundle used for the current build; if
you refresh the Mozilla bundle, update this document and the archived
`third_party/cacert.pem` together.

### Plugin network-stack CMake configuration

No dependency is downloaded at configure time. On Windows and Android the
top-level `CMakeLists.txt` adds the in-tree sources with
`add_subdirectory(third_party/mbedtls EXCLUDE_FROM_ALL)` and
`add_subdirectory(third_party/curl EXCLUDE_FROM_ALL)`.

The important options are set centrally and should not be overridden:

```text
PVZP_ENABLE_CURL=ON           # default on Windows and Android
BUILD_CURL_EXE=OFF
BUILD_TESTING=OFF
BUILD_SHARED_LIBS=OFF
CURL_ENABLE_SSL=ON
CURL_USE_MBEDTLS=ON
CURL_USE_OPENSSL=OFF
CURL_USE_SCHANNEL=OFF
USE_NGHTTP2=OFF
CURL_USE_LIBSSH2=OFF
CURL_USE_GSSAPI=OFF
CURL_CA_BUNDLE=none           # CA bundle is embedded by the project
ENABLE_PROGRAMS=OFF
ENABLE_TESTING=OFF
USE_STATIC_MBEDTLS_LIBRARY=ON
USE_SHARED_MBEDTLS_LIBRARY=OFF
```

The build links the static `libcurl_static` target plus its mbedTLS
dependencies. HTTP/2, HTTP/3, SSH, LDAP, zlib, brotli and zstd support are not
needed for the LLM endpoint and are deliberately disabled.

At configure time, CMake reads `third_party/cacert.pem` and generates
`PvzpCaBundle.h` in the build directory from
`src/Plugin/PvzpCaBundle.h.in`. `PvzpLlmHttp.cpp` passes this blob through
`CURLOPT_CAINFO_BLOB`, so both platforms verify TLS with the same bundled CA
set. A missing `third_party/cacert.pem` stops configuration.

The Android manifest must keep `android.permission.INTERNET`; HTTPS itself is
handled by libcurl + mbedTLS, not by a platform networking API.

### After switching branches

Because `third_party/` is ignored, switching from an old commit that tracked
it to the rewritten history can leave the directory present but untracked.
Keep the local copies when running `git clean`; restore them from the archives
above if they are missing. Build caches under `build/` and Android's `.cxx/`
are disposable but contain the generated `curl_config.h` and `PvzpCaBundle.h`.
