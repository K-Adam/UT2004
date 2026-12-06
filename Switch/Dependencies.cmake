# What devkitPro's portlibs lack is built from source, at the versions vcpkg ships to the other platforms.
include(FetchContent)

# egl.pc brings libdrm_nouveau, which Mesa's driver needs.
pkg_check_modules(SWITCH_GL REQUIRED IMPORTED_TARGET GLOBAL egl glesv2)
set(GLES_TARGET PkgConfig::SWITCH_GL)

# devkitPro's SDL 3.4 with its Switch backend, which it does not package yet. The patch keeps the screen surface at
# the window's size when it goes fullscreen and when the console is docked, shows message boxes through the error
# applet, reads the controllers' gyro and accelerometer, vibrates them and runs the audio thread above the game's.
set(SDL_SHARED OFF)
set(SDL_STATIC ON)
set(SDL_TEST_LIBRARY OFF)
set(SDL_TESTS OFF)
set(SDL_EXAMPLES OFF)
ut_fetch(SDL3 https://github.com/devkitPro/SDL.git c329016c0e338ab4397ad930f83330c9fe058348
  PATCHES . ${CMAKE_CURRENT_LIST_DIR}/sdl3-switch.patch
  OVERRIDE_FIND_PACKAGE)

# The portlib's OpenAL Soft plays through SDL2, which cannot be linked beside SDL3.
set(LIBTYPE STATIC)
set(ALSOFT_UTILS OFF)
set(ALSOFT_EXAMPLES OFF)
set(ALSOFT_TESTS OFF)
set(ALSOFT_INSTALL OFF)
# Ninja gets two rules for the same module file from its sources.
set(ALSOFT_ENABLE_MODULES OFF)
set(ALSOFT_BACKEND_SDL3 ON)
set(ALSOFT_REQUIRE_SDL3 ON)
FetchContent_Declare(openal-soft
  GIT_REPOSITORY https://github.com/kcat/openal-soft.git
  GIT_TAG b2c48f7718ef3fcf67921a8b6534c4914e328970)
FetchContent_MakeAvailable(openal-soft)
set(OPENAL_INCLUDE_DIR ${openal-soft_SOURCE_DIR}/include)

# devkitPro has no OpenSSL and its Mbed TLS is 2.28, libdatachannel needs 3.
set(ENABLE_PROGRAMS OFF)
set(ENABLE_TESTING OFF)
set(MBEDTLS_FATAL_WARNINGS OFF)
FetchContent_Declare(mbedtls
  URL https://github.com/Mbed-TLS/mbedtls/releases/download/mbedtls-3.6.8/mbedtls-3.6.8.tar.bz2
  URL_HASH SHA256=bc54b818e87f49c0b3281dd85d24adaede0e63b4e822e3fbd49c005a38b9595b)
FetchContent_MakeAvailable(mbedtls)
target_compile_definitions(mbedcrypto PUBLIC MBEDTLS_USER_CONFIG_FILE="${CMAKE_CURRENT_LIST_DIR}/mbedtls-config.h")
add_library(MbedTLS::MbedTLS INTERFACE IMPORTED GLOBAL)
target_link_libraries(MbedTLS::MbedTLS INTERFACE mbedtls)
set(USE_MBEDTLS ON)

FetchContent_Declare(nlohmann_json
  GIT_REPOSITORY https://github.com/nlohmann/json.git
  GIT_TAG 55f93686c01528224f448c19128836e7df245f72
  OVERRIDE_FIND_PACKAGE)
FetchContent_MakeAvailable(nlohmann_json)

# Its own CMake turns on OpenMP and SSE2 by default, the plain sources are all the game needs.
FetchContent_Declare(squish
  URL https://downloads.sourceforge.net/project/libsquish/libsquish-1.15.tgz
  URL_HASH SHA512=5b569b7023874c7a43063107e2e428ea19e6eb00de045a4a13fafe852ed5402093db4b65d540b5971ec2be0d21cb97dfad9161ebfe6cf6e5376174ff6c6c3e7a
  SOURCE_SUBDIR none)
FetchContent_MakeAvailable(squish)
add_library(squish STATIC)
foreach(src alpha clusterfit colourblock colourfit colourset maths rangefit singlecolourfit squish)
  target_sources(squish PRIVATE ${squish_SOURCE_DIR}/${src}.cpp)
endforeach()
target_include_directories(squish SYSTEM PUBLIC ${squish_SOURCE_DIR})
set(SQUISH_TARGET squish)

# Its build is autotools only.
FetchContent_Declare(speexdsp
  GIT_REPOSITORY https://github.com/xiph/speexdsp.git
  GIT_TAG 1b28a0f61bc31162979e1f26f3981fc3637095c8
  SOURCE_SUBDIR none)
FetchContent_MakeAvailable(speexdsp)
file(GLOB SPEEXDSP_SOURCES ${speexdsp_SOURCE_DIR}/libspeexdsp/*.c)
list(FILTER SPEEXDSP_SOURCES EXCLUDE REGEX "/test[^/]*\\.c$")
set(INCLUDE_STDINT "#include <stdint.h>")
set(SIZE16 int16_t)
set(USIZE16 uint16_t)
set(SIZE32 int32_t)
set(USIZE32 uint32_t)
configure_file(${speexdsp_SOURCE_DIR}/include/speex/speexdsp_config_types.h.in ${speexdsp_BINARY_DIR}/speex/speexdsp_config_types.h @ONLY)
add_library(speexdsp STATIC ${SPEEXDSP_SOURCES})
target_include_directories(speexdsp PUBLIC ${speexdsp_SOURCE_DIR}/include ${speexdsp_BINARY_DIR} PRIVATE ${speexdsp_BINARY_DIR}/speex)
target_compile_definitions(speexdsp PRIVATE FLOATING_POINT USE_KISS_FFT EXPORT= VAR_ARRAYS)
target_link_libraries(speexdsp PRIVATE m)
set(SPEEXDSP_TARGET speexdsp)
