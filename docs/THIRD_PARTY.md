# Third-party dependencies

The sources under `third_party/` are build inputs, not part of this repository.
The whole directory is ignored by Git and was removed from the `plugin`
branch history. A fresh checkout must restore the following files before
configuring CMake.

The build does not use system libcurl, OpenSSL or Schannel. Windows and
Android both build the same in-tree libcurl + mbedTLS HTTPS stack. The only
network transport code in the project is `src/Plugin/PvzpLlmHttp.cpp`.

## Required versions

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

## Directory layout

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

## CMake configuration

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

## After switching branches

Because `third_party/` is ignored, switching from an old commit that tracked
it to the rewritten history can leave the directory present but untracked.
Keep the local copies when running `git clean`; restore them from the archives
above if they are missing. Build caches under `build/` and Android's `.cxx/`
are disposable but contain the generated `curl_config.h` and `PvzpCaBundle.h`.
