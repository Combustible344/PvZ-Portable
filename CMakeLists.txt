cmake_minimum_required(VERSION 3.12...4.0)

project(pvz-portable LANGUAGES C CXX)

if(NOT WIN32 AND NOT ANDROID)
	message(FATAL_ERROR "The native platform layer currently implements Windows and Android only.")
endif()

include(CMake/ProjectVersion.cmake)

option(BUILD_STATIC "Statically link dependencies for a standalone exe (Windows MinGW, Linux)" OFF)
if(BUILD_STATIC)
	if(WIN32 AND NOT MSVC)
		set(CMAKE_FIND_LIBRARY_SUFFIXES ".a")
		set(BUILD_SHARED_LIBS OFF)
		add_link_options(-static)
	elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
		set(CMAKE_FIND_LIBRARY_SUFFIXES ".a")
		set(BUILD_SHARED_LIBS OFF)
	elseif(MSVC)
		message(WARNING "BUILD_STATIC is not supported for MSVC. Use a vcpkg -static triplet instead.")
		set(BUILD_STATIC OFF)
	else()
		message(WARNING "BUILD_STATIC is only supported on Windows with MinGW-based toolchains and on Linux.")
		set(BUILD_STATIC OFF)
	endif()
endif()

find_path(VORBIS_INCLUDE_DIR vorbis/vorbisfile.h REQUIRED)
find_library(VORBISFILE_LIBRARY NAMES vorbisfile REQUIRED)
find_library(VORBIS_LIBRARY NAMES vorbis REQUIRED)
find_library(OGG_LIBRARY NAMES ogg REQUIRED)
set(VORBIS_LIBRARIES ${VORBISFILE_LIBRARY} ${VORBIS_LIBRARY} ${OGG_LIBRARY})

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
if (CMAKE_GENERATOR MATCHES "Ninja")
	set(CMAKE_CXX_SCAN_FOR_MODULES OFF)
endif()

if(MSVC)
	if(DEFINED VCPKG_TARGET_TRIPLET AND VCPKG_TARGET_TRIPLET MATCHES "-static")
		set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
	elseif(DEFINED VCPKG_TARGET_TRIPLET)
		set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>DLL")
	endif()
endif()

file(GLOB SOURCES CONFIGURE_DEPENDS
	src/*.cpp
	src/SexyAppFramework/*.cpp
	src/SexyAppFramework/graphics/*.cpp
	src/SexyAppFramework/graphics/backends/opengl/*.cpp
	src/SexyAppFramework/imagelib/*.cpp
	src/SexyAppFramework/misc/*.cpp
	src/SexyAppFramework/paklib/*.cpp
	src/SexyAppFramework/platform/*.cpp
	src/SexyAppFramework/sound/*.cpp
	src/SexyAppFramework/widget/*.cpp
	src/PvzpLib/*.cpp
	src/Plugin/*.cpp
	src/Lawn/*.cpp
	src/Lawn/Widget/*.cpp
	src/Lawn/System/*.cpp
)
file(GLOB LUA_SOURCES CONFIGURE_DEPENDS
	third_party/lua/src/*.c
)
list(REMOVE_ITEM LUA_SOURCES
	${CMAKE_CURRENT_SOURCE_DIR}/third_party/lua/src/lua.c
	${CMAKE_CURRENT_SOURCE_DIR}/third_party/lua/src/luac.c
)
list(APPEND SOURCES ${LUA_SOURCES})
file(GLOB IMGUI_SOURCES CONFIGURE_DEPENDS
	third_party/imgui/*.cpp
	third_party/imgui_lua_bindings/*.cpp
)
list(APPEND SOURCES ${IMGUI_SOURCES})
if(WIN32)
	list(APPEND SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/src/SexyAppFramework/platform/win32/Win32Platform.cpp
		${CMAKE_CURRENT_SOURCE_DIR}/src/SexyAppFramework/platform/win32/Win32Audio.cpp
		${CMAKE_CURRENT_SOURCE_DIR}/src/SexyAppFramework/platform/win32/Win32Gamepad.cpp)
elseif(ANDROID)
	list(APPEND SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/src/SexyAppFramework/platform/android/AndroidPlatform.cpp
		${CMAKE_CURRENT_SOURCE_DIR}/src/SexyAppFramework/platform/android/AndroidAudio.cpp)
	list(APPEND SOURCES ${CMAKE_ANDROID_NDK}/sources/android/native_app_glue/android_native_app_glue.c)
endif()

option(LOW_MEMORY "Enable low memory mode" OFF)
if(VCPKG_TOOLCHAIN)
	find_package(libopenmpt CONFIG REQUIRED)
	set(OPENMPT_LIB libopenmpt::libopenmpt)
else()
	find_library(OPENMPT_LIBRARY NAMES openmpt libopenmpt REQUIRED)
	find_path(OPENMPT_INCLUDE_DIR libopenmpt/libopenmpt.h REQUIRED)
	set(OPENMPT_LIB ${OPENMPT_LIBRARY})
	if(NOT EMSCRIPTEN AND NOT NINTENDO_SWITCH AND OPENMPT_LIBRARY MATCHES "\\${CMAKE_STATIC_LIBRARY_SUFFIX}$")
		include(CheckCXXSourceCompiles)
		include(CMakePushCheckState)
		cmake_push_check_state()
		set(CMAKE_REQUIRED_INCLUDES ${OPENMPT_INCLUDE_DIR})
		set(CMAKE_REQUIRED_LIBRARIES ${OPENMPT_LIBRARY})
		check_cxx_source_compiles("#include <libopenmpt/libopenmpt.h>
int main() {
	return openmpt_module_create_from_memory2(0, 0, 0, 0, 0, 0, 0, 0, 0) != 0;
}" OPENMPT_LINKS_STANDALONE)
		cmake_pop_check_state()
		if(NOT OPENMPT_LINKS_STANDALONE)
			find_library(MPG123_LIBRARY NAMES mpg123 libmpg123)
			find_library(VORBISFILE_LIBRARY NAMES vorbisfile libvorbisfile)
			find_library(VORBIS_LIBRARY NAMES vorbis libvorbis)
			find_library(OGG_LIBRARY NAMES ogg libogg)
			if(NOT MPG123_LIBRARY OR NOT VORBISFILE_LIBRARY OR NOT VORBIS_LIBRARY OR NOT OGG_LIBRARY)
				message(FATAL_ERROR "Static libopenmpt does not link standalone and some of its dependencies were not found (see the configure log for details)")
			endif()
			list(APPEND OPENMPT_LIB ${MPG123_LIBRARY} ${VORBISFILE_LIBRARY} ${VORBIS_LIBRARY} ${OGG_LIBRARY})
		endif()
	endif()
endif()

if(CMAKE_BUILD_TYPE AND CMAKE_BUILD_TYPE MATCHES "^[Dd][Ee][Bb][Uu][Gg]$")
	set(WIN_CONSOLE_DEFAULT ON)
	set(PVZ_DEBUG_DEFAULT ON)
else()
	set(WIN_CONSOLE_DEFAULT OFF)
	set(PVZ_DEBUG_DEFAULT OFF)
endif()

option(PVZ_DEBUG "Enable PVZP_DEBUG macro to enable cheats, hidden features, etc." ${PVZ_DEBUG_DEFAULT})
option(CONSOLE "Show console on Windows" ${WIN_CONSOLE_DEFAULT})
option(DO_FIX_BUGS "Define PVZP_DO_FIX_BUGS macro (Community fixes for original game bugs of 1.2.0.1073 GOTY Edition)" OFF)
option(PVZP_ENABLE_VULKAN "Build the Vulkan renderer when Vulkan headers are available" ON)

set(PVZP_VULKAN_ENABLED OFF)
if(PVZP_ENABLE_VULKAN AND NOT EMSCRIPTEN AND NOT IOS AND NOT NINTENDO_SWITCH)
	if(ANDROID)
		file(GLOB PVZP_ANDROID_VULKAN_HEADER
			"${CMAKE_ANDROID_NDK}/toolchains/llvm/prebuilt/*/sysroot/usr/include/vulkan/vulkan.h")
		if(PVZP_ANDROID_VULKAN_HEADER)
			list(GET PVZP_ANDROID_VULKAN_HEADER 0 PVZP_ANDROID_VULKAN_FILE)
			get_filename_component(Vulkan_INCLUDE_DIRS "${PVZP_ANDROID_VULKAN_FILE}" DIRECTORY)
			get_filename_component(Vulkan_INCLUDE_DIRS "${Vulkan_INCLUDE_DIRS}" DIRECTORY)
			set(Vulkan_FOUND TRUE)
		endif()
	else()
		find_package(Vulkan QUIET)
		if(NOT Vulkan_FOUND)
			find_path(PVZP_VULKAN_INCLUDE_DIR vulkan/vulkan.h HINTS ${Vulkan_INCLUDE_DIRS})
			if(PVZP_VULKAN_INCLUDE_DIR)
				set(Vulkan_FOUND TRUE)
				set(Vulkan_INCLUDE_DIRS ${PVZP_VULKAN_INCLUDE_DIR})
			endif()
		endif()
	endif()
	if(Vulkan_FOUND)
		set(PVZP_VULKAN_ENABLED ON)
		list(APPEND SOURCES src/SexyAppFramework/graphics/backends/vulkan/VulkanBackend.cpp)
		message(STATUS "Vulkan renderer: enabled")
	else()
		message(STATUS "Vulkan renderer: disabled (Vulkan headers not found; install Vulkan headers or pass Vulkan_INCLUDE_DIRS)")
	endif()
endif()

option(PVZP_ENABLE_D3D11 "Build the Direct3D 11 renderer on Windows" ON)

set(PVZP_D3D11_ENABLED OFF)
if(PVZP_ENABLE_D3D11 AND WIN32 AND NOT EMSCRIPTEN AND NOT ANDROID AND NOT IOS AND NOT NINTENDO_SWITCH)
	find_path(PVZP_D3D11_INCLUDE_DIR d3d11.h)
	find_library(PVZP_D3D11_LIBRARY NAMES d3d11)
	find_library(PVZP_DXGI_LIBRARY NAMES dxgi)
	if(PVZP_D3D11_INCLUDE_DIR AND PVZP_D3D11_LIBRARY AND PVZP_DXGI_LIBRARY)
		set(PVZP_D3D11_ENABLED ON)
		list(APPEND SOURCES src/SexyAppFramework/graphics/backends/d3d11/D3D11Backend.cpp)
		message(STATUS "Direct3D 11 renderer: enabled")
	else()
		message(STATUS "Direct3D 11 renderer: disabled (Direct3D 11 headers or libraries not found)")
	endif()
endif()

if(EMSCRIPTEN)
	set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -sUSE_ZLIB=1 -sUSE_LIBPNG=1 -sUSE_LIBJPEG=1 -sUSE_VORBIS=1 -sUSE_MPG123=1")
	set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -sUSE_ZLIB=1 -sUSE_LIBPNG=1 -sUSE_LIBJPEG=1 -sUSE_VORBIS=1 -sUSE_MPG123=1 -fexceptions")
else()
	find_package(Threads REQUIRED)
	find_package(ZLIB REQUIRED)
	find_package(JPEG REQUIRED)
	find_package(PNG REQUIRED)
endif()
# Android uses a shared library; other platforms use an executable.
if(ANDROID)
	add_library(pvz-portable SHARED ${SOURCES})
elseif(IOS)
	add_executable(pvz-portable MACOSX_BUNDLE ${SOURCES})
else()
	add_executable(pvz-portable ${SOURCES})
endif()

target_include_directories(pvz-portable PRIVATE
	${PLAT_INCLUDES}
	${OPENMPT_INCLUDE_DIR}
	${VORBIS_INCLUDE_DIR}
	${Vulkan_INCLUDE_DIRS}
	${PVZP_D3D11_INCLUDE_DIR}
	${PROJECT_BINARY_DIR}
	${PROJECT_SOURCE_DIR}/src
	${PROJECT_SOURCE_DIR}/src/SexyAppFramework
	${PROJECT_SOURCE_DIR}/third_party/lua/src
	${PROJECT_SOURCE_DIR}/third_party/imgui
	${PROJECT_SOURCE_DIR}/third_party/imgui_lua_bindings
)
if(ANDROID)
	target_include_directories(pvz-portable PRIVATE ${CMAKE_ANDROID_NDK}/sources/android/native_app_glue)
	target_link_options(pvz-portable PRIVATE -uANativeActivity_onCreate)
endif()
target_compile_definitions(pvz-portable PRIVATE
	$<$<BOOL:${PVZ_DEBUG}>:PVZP_DEBUG>
	$<$<BOOL:${DO_FIX_BUGS}>:PVZP_DO_FIX_BUGS>
)
if(PVZP_VULKAN_ENABLED)
	target_compile_definitions(pvz-portable PRIVATE PVZP_HAVE_VULKAN=1)
endif()
if(PVZP_D3D11_ENABLED)
	target_compile_definitions(pvz-portable PRIVATE PVZP_HAVE_D3D11=1)
endif()
target_compile_features(pvz-portable PRIVATE cxx_std_20)
target_compile_features(pvz-portable PRIVATE c_std_99)
set_target_properties(pvz-portable PROPERTIES CXX_EXTENSIONS OFF)

if (LOW_MEMORY)
	target_compile_definitions(pvz-portable PRIVATE PVZP_LOW_MEMORY)
endif()

target_link_libraries(pvz-portable PRIVATE
	${OPENMPT_LIB}
	${VORBIS_LIBRARIES}
)

option(PVZP_ENABLE_CURL "Build the Lua LLM HTTP client with libcurl + mbedTLS" ON)
set(PVZP_LLM_HTTP_ENABLED OFF)
if(PVZP_ENABLE_CURL AND (WIN32 OR ANDROID) AND NOT EMSCRIPTEN AND NOT IOS)
	set(BUILD_CURL_EXE OFF CACHE BOOL "" FORCE)
	set(BUILD_TESTING OFF CACHE BOOL "" FORCE)
	set(BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
	set(BUILD_LIBCURL_DOCS OFF CACHE BOOL "" FORCE)
	set(BUILD_MISC_DOCS OFF CACHE BOOL "" FORCE)
	set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
	set(BUILD_STATIC_LIBS ON CACHE BOOL "" FORCE)
	set(CURL_ENABLE_SSL ON CACHE BOOL "" FORCE)
	set(CURL_USE_MBEDTLS ON CACHE BOOL "" FORCE)
	set(CURL_USE_OPENSSL OFF CACHE BOOL "" FORCE)
	set(CURL_USE_SCHANNEL OFF CACHE BOOL "" FORCE)
	set(CURL_USE_LIBPSL OFF CACHE BOOL "" FORCE)
	set(CURL_ZLIB OFF CACHE BOOL "" FORCE)
	set(CURL_BROTLI OFF CACHE BOOL "" FORCE)
	set(CURL_ZSTD OFF CACHE BOOL "" FORCE)
	set(USE_LIBIDN2 OFF CACHE BOOL "" FORCE)
	set(CURL_USE_LIBSSH2 OFF CACHE BOOL "" FORCE)
	set(CURL_USE_LIBSSH OFF CACHE BOOL "" FORCE)
	set(CURL_USE_WOLFSSH OFF CACHE BOOL "" FORCE)
	set(CURL_USE_GSSAPI OFF CACHE BOOL "" FORCE)
	set(CURL_DISABLE_LDAP ON CACHE BOOL "" FORCE)
	set(CURL_DISABLE_LDAPS ON CACHE BOOL "" FORCE)
	set(CURL_USE_ARES OFF CACHE BOOL "" FORCE)
	set(CURL_USE_LIBUV OFF CACHE BOOL "" FORCE)
	set(USE_NGHTTP2 OFF CACHE BOOL "" FORCE)
	set(USE_NGTCP2 OFF CACHE BOOL "" FORCE)
	set(USE_QUICHE OFF CACHE BOOL "" FORCE)
	set(CURL_CA_BUNDLE "none" CACHE STRING "" FORCE)
	set(ENABLE_PROGRAMS OFF CACHE BOOL "" FORCE)
	set(ENABLE_TESTING OFF CACHE BOOL "" FORCE)
	set(USE_STATIC_MBEDTLS_LIBRARY ON CACHE BOOL "" FORCE)
	set(USE_SHARED_MBEDTLS_LIBRARY OFF CACHE BOOL "" FORCE)
	set(MBEDTLS_FATAL_WARNINGS OFF CACHE BOOL "" FORCE)
	add_subdirectory(third_party/mbedtls EXCLUDE_FROM_ALL)
	set(MBEDTLS_INCLUDE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party/mbedtls/include" CACHE PATH "" FORCE)
	set(MBEDTLS_LIBRARY mbedtls CACHE STRING "" FORCE)
	set(MBEDX509_LIBRARY mbedx509 CACHE STRING "" FORCE)
	set(MBEDCRYPTO_LIBRARY tfpsacrypto CACHE STRING "" FORCE)
	add_subdirectory(third_party/curl EXCLUDE_FROM_ALL)
	file(READ "${CMAKE_CURRENT_SOURCE_DIR}/third_party/cacert.pem" PVZP_CA_BUNDLE_PEM)
	configure_file("${CMAKE_CURRENT_SOURCE_DIR}/src/Plugin/PvzpCaBundle.h.in"
		"${CMAKE_CURRENT_BINARY_DIR}/PvzpCaBundle.h" @ONLY)
	target_include_directories(pvz-portable PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
	set(PVZP_LLM_HTTP_ENABLED ON)
	target_compile_definitions(pvz-portable PRIVATE PVZP_HAVE_LLM_HTTP=1)
	target_include_directories(pvz-portable PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/third_party/curl/include")
	target_link_libraries(pvz-portable PRIVATE libcurl_static)
	message(STATUS "LLM HTTP client: libcurl + mbedTLS")
endif()

if(EMSCRIPTEN)
	set_property(TARGET pvz-portable APPEND PROPERTY LINK_DEPENDS
		"${CMAKE_CURRENT_SOURCE_DIR}/wasm/shell.html"
	)
	target_link_options(pvz-portable PRIVATE
		"SHELL:-sUSE_ZLIB=1"
		"SHELL:-sUSE_LIBPNG=1"
		"SHELL:-sUSE_LIBJPEG=1"
		"SHELL:-sUSE_VORBIS=1 -sUSE_MPG123=1"
		"SHELL:-fexceptions"
		"SHELL:-sASYNCIFY"
		"SHELL:-sSTACK_SIZE=1048576"
		"SHELL:-sALLOW_MEMORY_GROWTH=1"
		"SHELL:-sMAXIMUM_MEMORY=1073741824"
		"SHELL:-sGROWABLE_ARRAYBUFFERS=0"
		"SHELL:-sFORCE_FILESYSTEM=1"
		"SHELL:-sMODULARIZE=1"
		"SHELL:-sEXPORT_NAME=createPvzModule"
		"SHELL:-sEXPORTED_RUNTIME_METHODS=[\"FS\",\"IDBFS\",\"callMain\",\"ccall\"]"
		"SHELL:-sINVOKE_RUN=0"
		"SHELL:-lidbfs.js"
		"SHELL:--shell-file ${CMAKE_CURRENT_SOURCE_DIR}/wasm/shell.html"
	)
	set_target_properties(pvz-portable PROPERTIES SUFFIX ".html")
else()
	target_link_libraries(pvz-portable PRIVATE
		PNG::PNG
		JPEG::JPEG
		ZLIB::ZLIB
		Threads::Threads
	)
endif()

if (WIN32)
	if(MSVC)
		target_compile_options(pvz-portable PRIVATE /utf-8)
	endif()

	target_sources(pvz-portable PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src/SexyAppFramework/LawnProject.rc)

	set_source_files_properties(
		${CMAKE_CURRENT_SOURCE_DIR}/src/SexyAppFramework/LawnProject.rc
		PROPERTIES
			COMPILE_DEFINITIONS "APP_ICON_PATH=\"${CMAKE_CURRENT_SOURCE_DIR}/icon.ico\""
			OBJECT_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/icon.ico"
	)

	target_link_libraries(pvz-portable PRIVATE ws2_32 user32 gdi32 winmm imm32 shlwapi opengl32 xinput)
	if(PVZP_D3D11_ENABLED)
		target_link_libraries(pvz-portable PRIVATE ${PVZP_D3D11_LIBRARY} ${PVZP_DXGI_LIBRARY})
	endif()

	if(NOT CONSOLE)
		if(MSVC)
			set_target_properties(pvz-portable PROPERTIES WIN32_EXECUTABLE TRUE)
		else()
			target_link_options(pvz-portable PRIVATE -mwindows)
		endif()
	endif()
elseif (NINTENDO_SWITCH)
	target_link_libraries(pvz-portable PRIVATE GLESv2 EGL glapi drm_nouveau)

	nx_generate_nacp(pvz-portable.nacp
		NAME "PvZ Portable"
		AUTHOR "wszqkzqk, etc., a community-driven port"
		VERSION "${PVZP_VERSION_PLAIN}"
	)

	nx_create_nro(pvz-portable
		NACP pvz-portable.nacp
		ICON ${CMAKE_CURRENT_SOURCE_DIR}/icon-switch.jpg
	)
elseif (ANDROID)
	target_link_libraries(pvz-portable PRIVATE GLESv2 EGL android log dl OpenSLES)
	set_target_properties(pvz-portable PROPERTIES OUTPUT_NAME "main")
elseif (IOS)
	target_link_libraries(pvz-portable PRIVATE
		"-framework Foundation"
		"-framework UIKit"
		"-framework OpenGLES"
		"-framework QuartzCore"
		"-framework CoreGraphics"
		"-framework CoreMotion"
		"-framework GameController"
		"-framework AVFoundation"
		"-framework AudioToolbox"
		"-framework Metal"
	)

	configure_file(ios/Info.plist.in "${CMAKE_CURRENT_BINARY_DIR}/Info.plist" @ONLY)
	set_target_properties(pvz-portable PROPERTIES
		MACOSX_BUNDLE TRUE
		MACOSX_BUNDLE_GUI_IDENTIFIER "io.github.wszqkzqk.pvz-portable"
		MACOSX_BUNDLE_BUNDLE_NAME "PvZ Portable"
		MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_BINARY_DIR}/Info.plist"
		XCODE_ATTRIBUTE_TARGETED_DEVICE_FAMILY "1,2"
		XCODE_ATTRIBUTE_IPHONEOS_DEPLOYMENT_TARGET "16.4"
		XCODE_ATTRIBUTE_PRODUCT_BUNDLE_IDENTIFIER "io.github.wszqkzqk.pvz-portable"
		XCODE_ATTRIBUTE_CODE_SIGN_IDENTITY "-"
		XCODE_ATTRIBUTE_ASSETCATALOG_COMPILER_APPICON_NAME "AppIcon"
	)

	# Add launch storyboard to the bundle
	if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/ios/LaunchScreen.storyboard")
		target_sources(pvz-portable PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/ios/LaunchScreen.storyboard")
		set_source_files_properties("${CMAKE_CURRENT_SOURCE_DIR}/ios/LaunchScreen.storyboard"
			PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
	endif()

	# Add asset catalog (app icon)
	if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/ios/Assets.xcassets")
		target_sources(pvz-portable PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/ios/Assets.xcassets")
		set_source_files_properties("${CMAKE_CURRENT_SOURCE_DIR}/ios/Assets.xcassets"
			PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
	endif()
endif()
