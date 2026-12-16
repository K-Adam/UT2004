cmake_minimum_required(VERSION 3.26)
project(UT2004 LANGUAGES C CXX)
if(EMSCRIPTEN AND EMSCRIPTEN_VERSION VERSION_LESS 7.0.0)
  message(FATAL_ERROR "The web build needs emsdk 7.0.0 or newer, this one is ${EMSCRIPTEN_VERSION}")
endif()

# UT_NO_DLOPEN: the modules are linked in and looked up in a generated table, there is no dynamic loader.
# UT_SANDBOXED: the game is an app or a page, it cannot spawn processes, relaunch itself or find its executable.
# UT_MOBILE: a phone or tablet app, with one fullscreen window that the system can send to the background.
# UT_CONTENT_DOWNLOAD: the launcher offers to download the game content on first run.
# UT_ASSETS_DOWNLOAD: the launcher also offers the hosted ten maps.
# UT_FILE_NOCASE: file names are matched without case on a file system that has case.
set(UT_NO_DLOPEN OFF)
set(UT_SANDBOXED OFF)
set(UT_MOBILE OFF)
set(UT_CONTENT_DOWNLOAD ON)
set(UT_ASSETS_DOWNLOAD OFF)
set(UT_FILE_NOCASE ON)
if(WIN32)
  enable_language(RC)
  if(CMAKE_SYSTEM_NAME STREQUAL "WindowsStore")
    if(NOT UT_STATIC_LINK)
      message(FATAL_ERROR "The UWP build is a single executable: cmake --preset uwp")
    endif()
    set(UT_UWP ON)
    set(UT_SANDBOXED ON)
    set(UT_ASSETS_DOWNLOAD ON)
    # Store projects turn the SDL checks on, which make errors of the C runtime calls the old code is full of.
    add_compile_options(/sdl-)
  endif()
elseif(ANDROID)
  if(NOT UT_STATIC_LINK)
    message(FATAL_ERROR "Android needs UT_STATIC_LINK, the app is a single libmain.so: cmake --preset android-arm64")
  endif()
  set(UT_SANDBOXED ON)
  set(UT_MOBILE ON)
elseif(EMSCRIPTEN)
  if(NOT UT_STATIC_LINK OR NOT CMAKE_SIZEOF_VOID_P EQUAL 4)
    message(FATAL_ERROR "The web build is a single wasm32 module: cmake --preset web")
  endif()
  add_compile_options(-fwasm-exceptions)
  add_link_options(-fwasm-exceptions)
  set(UT_NO_DLOPEN ON)
  set(UT_SANDBOXED ON)
  set(UT_CONTENT_DOWNLOAD OFF)
elseif(IOS)
  if(NOT UT_STATIC_LINK)
    message(FATAL_ERROR "iOS needs UT_STATIC_LINK, the app is a single executable: cmake --preset ios-arm64")
  endif()
  set(UT_NO_DLOPEN ON)
  set(UT_SANDBOXED ON)
  set(UT_ASSETS_DOWNLOAD ON)
  set(UT_MOBILE ON)
  # The haptics and the audio session have only Objective-C interfaces.
  enable_language(OBJCXX)
elseif(APPLE)
  if(NOT CMAKE_SYSTEM_PROCESSOR STREQUAL "arm64" OR CMAKE_OSX_ARCHITECTURES MATCHES "x86_64")
    message(FATAL_ERROR "macOS is built for Apple Silicon only: cmake --preset mac-arm64")
  endif()
elseif(NINTENDO_SWITCH)
  if(NOT UT_STATIC_LINK)
    message(FATAL_ERROR "The Switch build is a single NRO: cmake --preset switch")
  endif()
  set(UT_NO_DLOPEN ON)
  set(UT_SANDBOXED ON)
  set(UT_ASSETS_DOWNLOAD ON)
  # The SD card's FAT has no case.
  set(UT_FILE_NOCASE OFF)
elseif(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux" OR NOT CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|i.86|aarch64")
  message(FATAL_ERROR "Only Windows, x86, x64 or arm64 Linux, arm64 macOS, arm64 Android, iOS, the web and the Switch are supported: cmake --preset win32|win64|linux64|linux32|mac-arm64|android-arm64|ios-arm64|web|switch")
endif()
# Linux loads the modules as shared libraries, and Android links the static ones into libmain.so.
if(NOT WIN32 AND NOT EMSCRIPTEN)
  set(CMAKE_POSITION_INDEPENDENT_CODE ON)
  include(CheckPIESupported)
  check_pie_supported()
endif()

# Each build runs from its own game folder, so architectures don't overwrite each other and runtime
# files stay out of the sources. The engine loads modules, inis and localization from System/ and
# finds script packages in the shared Scripts folder through the Paths in Default.ini.
set(UT_SYSTEM_DIR ${CMAKE_BINARY_DIR}/System)
cmake_path(SET UT_SCRIPTS_DIR NORMALIZE ${CMAKE_BINARY_DIR}/../Scripts)
foreach(cfg "" _DEBUG _RELEASE _RELWITHDEBINFO _MINSIZEREL)
  set(CMAKE_RUNTIME_OUTPUT_DIRECTORY${cfg} ${UT_SYSTEM_DIR})
  set(CMAKE_LIBRARY_OUTPUT_DIRECTORY${cfg} ${UT_SYSTEM_DIR})
endforeach()
# The cache manager updates CacheRecords.ucl at runtime, so it is only seeded.
if(NOT EXISTS ${UT_SCRIPTS_DIR}/CacheRecords.ucl)
  file(COPY ${CMAKE_SOURCE_DIR}/System/CacheRecords.ucl DESTINATION ${UT_SCRIPTS_DIR})
endif()
# The game rewrites the ini it runs on, so development runs get their own, written once from the defaults.
include(Tools/IniOverride.cmake)
if(NOT CMAKE_CROSSCOMPILING)
  if(NOT EXISTS ${UT_SYSTEM_DIR}/Dev.ini)
    ut_ini_write(${UT_SYSTEM_DIR}/Dev.ini ${CMAKE_SOURCE_DIR}/System/Default.ini ${CMAKE_SOURCE_DIR}/DevIni/DevOverrides.ini)
  endif()
  if(NOT EXISTS ${UT_SYSTEM_DIR}/DevUser.ini)
    ut_ini_write(${UT_SYSTEM_DIR}/DevUser.ini ${CMAKE_SOURCE_DIR}/System/DefUser.ini ${CMAKE_SOURCE_DIR}/DevIni/DevUserOverrides.ini)
  endif()
endif()
# Dev.ini and the web page served from build/web read the content through this link.
file(TO_CMAKE_PATH "$ENV{UT_ASSETS_DIR}" UT_ASSETS_ENV_DIR)
set(UT_ASSETS_DIR "${UT_ASSETS_ENV_DIR}" CACHE PATH "Content set for development runs, with the packages in src and the packed web files in build/web")
if(UT_ASSETS_DIR AND NOT UT_MOBILE AND NOT EXISTS ${CMAKE_BINARY_DIR}/assets)
  if(CMAKE_HOST_WIN32)
    # A junction, because symbolic links need administrator rights on Windows.
    file(TO_NATIVE_PATH ${CMAKE_BINARY_DIR}/assets link)
    file(TO_NATIVE_PATH ${UT_ASSETS_DIR} target)
    # Drops a junction left dangling by a moved checkout.
    execute_process(COMMAND cmd /c rmdir ${link} OUTPUT_QUIET ERROR_QUIET)
    execute_process(COMMAND cmd /c mklink /J ${link} ${target} OUTPUT_QUIET COMMAND_ERROR_IS_FATAL ANY)
  else()
    file(CREATE_LINK ${UT_ASSETS_DIR} ${CMAKE_BINARY_DIR}/assets SYMBOLIC)
  endif()
endif()
# Copies rather than links, as the game writes CacheRecords.ucl next to the script packages and assets stays the only link.
# The data folders a game folder has beside System.
set(UT_DATA_DIRS Help Web KarmaData Foliage HDTextures)
set(UT_STAGE_DIRS "")
foreach(dir ${UT_DATA_DIRS})
  # Older configures linked these, removing the link leaves its target alone.
  if(IS_SYMLINK ${CMAKE_BINARY_DIR}/${dir})
    if(CMAKE_HOST_WIN32)
      file(TO_NATIVE_PATH ${CMAKE_BINARY_DIR}/${dir} link)
      execute_process(COMMAND cmd /c rmdir ${link} COMMAND_ERROR_IS_FATAL ANY)
    else()
      file(REMOVE ${CMAKE_BINARY_DIR}/${dir})
    endif()
  endif()
  list(APPEND UT_STAGE_DIRS COMMAND ${CMAKE_COMMAND} -E copy_directory_if_different ${CMAKE_SOURCE_DIR}/${dir} ${CMAKE_BINARY_DIR}/${dir})
endforeach()
add_custom_target(ut_stage ALL
  COMMAND ${CMAKE_COMMAND} -E copy_directory_if_different ${CMAKE_SOURCE_DIR}/System ${UT_SYSTEM_DIR}
  COMMAND ${CMAKE_COMMAND} -E copy_directory_if_different ${CMAKE_SOURCE_DIR}/Scripts ${UT_SCRIPTS_DIR}
  ${UT_STAGE_DIRS}
  VERBATIM)

option(UT_STATIC_LINK "Link the engine modules into the executables instead of loading them at runtime" OFF)

add_library(ut_common INTERFACE)
target_compile_features(ut_common INTERFACE cxx_std_17)
target_compile_definitions(ut_common INTERFACE
  UNICODE _UNICODE __STATIC_LINK=$<BOOL:${UT_STATIC_LINK}>
  UT_NO_DLOPEN=$<BOOL:${UT_NO_DLOPEN}> UT_SANDBOXED=$<BOOL:${UT_SANDBOXED}> UT_MOBILE=$<BOOL:${UT_MOBILE}> UT_UWP=$<BOOL:${UT_UWP}> UT_ASSETS_DOWNLOAD=$<BOOL:${UT_ASSETS_DOWNLOAD}>
  DO_GUARD=1 DO_CHECK=1 DO_STAT=1
  # A clock read is a JS call on the web.
  DO_CLOCK=$<IF:$<BOOL:${EMSCRIPTEN}>,0,1>
  DO_GUARD_SLOW=0 DO_STAT_SLOW=0 DO_CLOCK_SLOW=0
  # Apple's compilers tell iOS apart only through TargetConditionals.h, which Core does not include.
  $<$<BOOL:${IOS}>:UT_IOS=1>
  $<IF:$<CONFIG:Debug>,UT_DEBUG=1$<SEMICOLON>DO_CHECK_SLOW=1,DO_CHECK_SLOW=0>)
target_link_libraries(ut_common INTERFACE karma_api)

if(MSVC)
  # The prebuilt static libs expect the release DLL CRT.
  set(CMAKE_MSVC_RUNTIME_LIBRARY MultiThreadedDLL)
  set(CMAKE_MAP_IMPORTED_CONFIG_DEBUG Release)

  # Flags that reproduce the VS2003 semantics the code relies on.
  target_compile_options(ut_common INTERFACE
    $<$<COMPILE_LANGUAGE:CXX>:/Zc:wchar_t- /Zc:forScope /permissive /Zc:strictStrings- /EHa>
    /Zp4 /W3 /MP /guard:cf
    /wd4005 /wd4244 /wd4267 /wd4305 /wd4996 /wd4291 /wd4838 /wd4311 /wd4312 /wd4302)
  target_link_libraries(ut_common INTERFACE legacy_stdio_definitions)
  # Old prebuilt libs request VC6/7 CRT variants by name.
  target_link_options(ut_common INTERFACE /guard:cf $<$<EQUAL:${CMAKE_SIZEOF_VOID_P},4>:/SAFESEH:NO>
    /NODEFAULTLIB:libc.lib /NODEFAULTLIB:libcp.lib /NODEFAULTLIB:libcmt.lib
    /NODEFAULTLIB:libci.lib /NODEFAULTLIB:libcd.lib /NODEFAULTLIB:libcmtd.lib /NODEFAULTLIB:msvcrtd.lib)
else()
  # Packages store UTF-16, TCHAR must be 2 bytes like on Windows. Core supplies the wcs* functions,
  # and Clang would turn their loops back into calls to the C library's 4-byte wcslen.
  target_compile_options(ut_common INTERFACE
    -fshort-wchar -fno-builtin-wcslen -fsigned-char -fno-strict-aliasing -fno-delete-null-pointer-checks -w
    $<$<CXX_COMPILER_ID:GNU>:$<$<COMPILE_LANGUAGE:CXX>:-fpermissive>>
    # Like MSVC, template bodies that use classes declared later in the header are checked at instantiation.
    $<$<CXX_COMPILER_ID:Clang,AppleClang>:$<$<COMPILE_LANGUAGE:CXX>:-fdelayed-template-parsing>>)
  if(NOT ANDROID)
    # Ubuntu's GCC turns this on by itself, other distributions and Emscripten do not. The NDK always does.
    target_compile_options(ut_common INTERFACE -fstack-protector-strong)
  endif()
  # The engine calls destructors explicitly and reuses the object (FArray in UArrayProperty::DestroyValue),
  # so the stores a destructor makes must not be optimized away. Newer Clang does the same optimization and accepts the flag.
  include(CheckCXXCompilerFlag)
  check_cxx_compiler_flag(-fno-lifetime-dse UT_HAS_NO_LIFETIME_DSE)
  if(UT_HAS_NO_LIFETIME_DSE)
    target_compile_options(ut_common INTERFACE $<$<COMPILE_LANGUAGE:CXX>:-fno-lifetime-dse>)
  endif()
  include(CheckLinkerFlag)
  check_linker_flag(CXX LINKER:-z,relro,-z,now UT_HAS_RELRO)
  if(UT_HAS_RELRO)
    target_link_options(ut_common INTERFACE LINKER:-z,relro,-z,now)
  endif()
  if(CMAKE_SYSTEM_PROCESSOR MATCHES "^i.86$")
    # x87 math loads maps three times slower. MSVC uses SSE2 for Win32 too.
    target_compile_options(ut_common INTERFACE -msse2 -mfpmath=sse)
  endif()
endif()
if(WIN32)
  target_compile_definitions(ut_common INTERFACE
    _WIN32_IE=0x0200 _WIN32_WINNT=$<IF:$<BOOL:${UT_UWP}>,0x0A00,0x0601> WIN32_LEAN_AND_MEAN
    _CRT_SECURE_NO_WARNINGS _CRT_NON_CONFORMING_SWPRINTFS _WINSOCK_DEPRECATED_NO_WARNINGS
    WINDOWS_IGNORE_PACKING_MISMATCH)  # original code includes windows.h under /Zp4 too
else()
  # Modules are dlopen()ed by bare name, so they and the executables look next to themselves.
  if(APPLE)
    # The bundle keeps the executables in Contents/MacOS and the modules in Contents/Frameworks.
    set(CMAKE_BUILD_RPATH "@loader_path;@loader_path/../Frameworks")
  else()
    set(CMAKE_BUILD_RPATH "$ORIGIN")
  endif()
  # 32-bit stat fails with EOVERFLOW on large inode numbers (WSL drives, XFS) without 64-bit file offsets.
  target_compile_definitions(ut_common INTERFACE __FILE_NOCASE=$<BOOL:${UT_FILE_NOCASE}> _FILE_OFFSET_BITS=64)
endif()
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  # The NDK and Emscripten libraries have no glibc fortify checks.
  target_compile_options(ut_common INTERFACE $<$<NOT:$<CONFIG:Debug>>:-U_FORTIFY_SOURCE;-D_FORTIFY_SOURCE=2>)
endif()
find_package(Threads REQUIRED)
if(NOT UT_NO_DLOPEN)
  target_link_libraries(ut_common INTERFACE ${CMAKE_DL_LIBS})
endif()
target_link_libraries(ut_common INTERFACE Threads::Threads)

# ut_module(<name> SHARED|EXECUTABLE|WIN32 [OUTPUT name] SOURCES ... [PCH hdr create.cpp] [NOPCH files...] [DEPS ...])
# Sources are relative to <Mod>/Src unless absolute.
function(ut_module name type)
  cmake_parse_arguments(A "" "OUTPUT" "SOURCES;PCH;NOPCH;DEPS" ${ARGN})
  list(TRANSFORM A_SOURCES PREPEND ${CMAKE_CURRENT_SOURCE_DIR}/Src/ REGEX "^[^/]")
  if(type STREQUAL "SHARED")
    string(TOUPPER ${name} up)
    if(UT_STATIC_LINK)
      # Static IMPLEMENT_PACKAGE defines G<Package>Package, so each module's GPackage stays apart.
      add_library(${name} STATIC ${A_SOURCES})
      set_property(GLOBAL APPEND PROPERTY UT_LINKED_PACKAGES ${name})
      target_compile_definitions(${name} PRIVATE ${up}_API= GPackage=G${name}Package)
    elseif(MSVC)
      add_library(${name} SHARED ${A_SOURCES})
      target_compile_definitions(${name} PRIVATE ${up}_API=__declspec\(dllexport\))
    else()
      add_library(${name} SHARED ${A_SOURCES})
      # Every module exports GPackage, ELF would bind all of them to the first one loaded.
      target_compile_definitions(${name} PRIVATE ${up}_API= GPackage=GPackage${name})
      set_target_properties(${name} PROPERTIES PREFIX "")
    endif()
  elseif(ANDROID)
    # SDLActivity loads the app as libmain.so and calls its SDL_main.
    add_library(${name} SHARED ${A_SOURCES})
    set(A_OUTPUT main)
  elseif(type STREQUAL "WIN32")
    add_executable(${name} WIN32 ${A_SOURCES})
  else()
    add_executable(${name} ${A_SOURCES})
  endif()
  if(A_OUTPUT)
    set_target_properties(${name} PROPERTIES OUTPUT_NAME ${A_OUTPUT})
  endif()
  if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/Inc)
    target_include_directories(${name} PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/Inc)
  endif()
  target_include_directories(${name} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/Src)
  target_link_libraries(${name} PUBLIC ${A_DEPS} PRIVATE ut_common)
  if(NOT type STREQUAL "SHARED")
    # Executables need the staged data next to them, also when built as single targets.
    add_dependencies(${name} ut_stage)
    # The launchers' FMallocAnsi is GMalloc for every module.
    if(TARGET mimalloc-static)
      target_link_libraries(${name} PRIVATE mimalloc-static)
      target_compile_definitions(${name} PRIVATE UT_MIMALLOC=1)
    endif()
    # appGetDllHandle finds linked modules by their exported GLoaded<Package> symbol.
    set_target_properties(${name} PROPERTIES ENABLE_EXPORTS ${UT_STATIC_LINK})
  endif()
  if(MSVC AND NOT type STREQUAL "SHARED")
    # Garbage collection recurses through the object graph, x64 Debug overflows the 1 MB default.
    # 8 MB matches the Linux default.
    target_link_options(${name} PRIVATE /STACK:8388608)
  endif()
  # Explicit /Yc and /Yu because target_precompile_headers would force-include the header everywhere.
  if(A_PCH AND MSVC)
    list(GET A_PCH 0 hdr)
    list(GET A_PCH 1 create)
    foreach(src ${A_SOURCES})
      if(src MATCHES "\\.cpp$")
        set_source_files_properties(${src} TARGET_DIRECTORY ${name} PROPERTIES COMPILE_OPTIONS "/Yu${hdr}")
      endif()
    endforeach()
    set_source_files_properties(${CMAKE_CURRENT_SOURCE_DIR}/Src/${create} TARGET_DIRECTORY ${name} PROPERTIES COMPILE_OPTIONS "/Yc${hdr}")
    foreach(src ${A_NOPCH})
      set_source_files_properties(${CMAKE_CURRENT_SOURCE_DIR}/Src/${src} TARGET_DIRECTORY ${name} PROPERTIES COMPILE_OPTIONS "")
    endforeach()
  endif()
endfunction()

# Builds a dependency from a fixed commit with the patches its vcpkg port applies, for where vcpkg is not used.
# PATCHES takes pairs of a subdirectory and a patch file, COPY files go into the source root.
# OVERRIDE_FIND_PACKAGE makes find_package(<name>) take the fetched targets.
# A changed patch or patch command gets a fresh source dir, since patching an already patched tree fails.
function(ut_fetch name repo commit)
  cmake_parse_arguments(A "OVERRIDE_FIND_PACKAGE" "" "PATCHES;COPY" ${ARGN})
  set(override "")
  if(A_OVERRIDE_FIND_PACKAGE)
    set(override OVERRIDE_FIND_PACKAGE)
  endif()
  find_package(Git REQUIRED)
  set(hash ${commit})
  set(commands "")
  while(A_PATCHES)
    list(POP_FRONT A_PATCHES dir patch)
    file(SHA256 ${patch} h)
    string(APPEND hash ${h})
    list(APPEND commands COMMAND ${GIT_EXECUTABLE} -C ${dir} apply --whitespace=nowarn ${patch})
  endwhile()
  foreach(f ${A_COPY})
    file(SHA256 ${f} h)
    string(APPEND hash ${h})
    list(APPEND commands COMMAND ${CMAKE_COMMAND} -E copy ${f} .)
  endforeach()
  # PATCH_COMMAND takes its first command without the COMMAND keyword.
  list(POP_FRONT commands)
  string(SHA256 hash "${hash}${commands}")
  string(SUBSTRING ${hash} 0 12 hash)
  include(FetchContent)
  FetchContent_Declare(${name}
    SOURCE_DIR ${CMAKE_BINARY_DIR}/_deps/${name}-src-${hash}
    GIT_REPOSITORY ${repo}
    GIT_TAG ${commit}
    # A git source updates on every configure, which would patch the tree again and fail
    UPDATE_DISCONNECTED ON
    PATCH_COMMAND ${commands}
    ${override})
  FetchContent_MakeAvailable(${name})
endfunction()

find_package(ZLIB REQUIRED)
if(VCPKG_TOOLCHAIN)
  find_package(Vorbis CONFIG REQUIRED)
  if(ANDROID)
    find_package(OpenAL CONFIG REQUIRED)
    find_library(GLES_TARGET GLESv3 REQUIRED)
  elseif(IOS)
    find_package(OpenAL CONFIG REQUIRED)
    # ANGLE runs OpenGL ES on Metal, linked in with its EGL, which SDL calls directly.
    find_package(unofficial-angle CONFIG REQUIRED)
    set(GLES_TARGET unofficial::angle::libGLESv2 unofficial::angle::libEGL)
  elseif(WIN32)
    # vcpkg has no mimalloc for packaged apps, which keep the C runtime's heap.
    if(NOT UT_UWP)
      find_package(mimalloc CONFIG REQUIRED)
    endif()
    find_package(OpenAL CONFIG REQUIRED)
    find_package(unofficial-angle CONFIG REQUIRED)
    set(GLES_TARGET unofficial::angle::libGLESv2)
  elseif(APPLE)
    find_package(OpenAL CONFIG REQUIRED)
    # macOS has no OpenGL ES, ANGLE runs it on Metal.
    find_package(unofficial-angle CONFIG REQUIRED)
    set(GLES_TARGET unofficial::angle::libGLESv2)
  else()
    # Emscripten links its own OpenAL on Web Audio (-lopenal), and WebGL sits behind the GLES3 headers.
    set(GLES_TARGET "")
  endif()
  find_package(unofficial-libsquish CONFIG REQUIRED)
  set(SQUISH_TARGET unofficial::libsquish::squish)
  # ports/speex patches in the voice formats retail clients use, see ports/speex/ut2004.patch.
  find_path(SPEEX_INCLUDE_DIR speex/speex.h REQUIRED)
  find_library(SPEEX_LIBRARY speex REQUIRED)
  find_library(SPEEXDSP_LIBRARY speexdsp REQUIRED)
  add_library(speex INTERFACE)
  target_include_directories(speex INTERFACE ${SPEEX_INCLUDE_DIR})
  target_link_libraries(speex INTERFACE ${SPEEX_LIBRARY} ${SPEEXDSP_LIBRARY})
  find_package(Opus CONFIG REQUIRED)
else()
  find_package(PkgConfig REQUIRED)
  pkg_check_modules(VORBISFILE REQUIRED IMPORTED_TARGET GLOBAL vorbisfile)
  add_library(Vorbis::vorbisfile ALIAS PkgConfig::VORBISFILE)
  if(NINTENDO_SWITCH)
    include(Switch/Dependencies.cmake)
  else()
    pkg_check_modules(GLESV2 REQUIRED IMPORTED_TARGET GLOBAL glesv2)
    set(GLES_TARGET PkgConfig::GLESV2)
    # Ubuntu's libsquish.pc has an empty prefix and a wrong library name.
    # Sonames differ between distributions (libsquish.so.0, libsquish.so.0.0), so the archive is preferred.
    find_path(SQUISH_INCLUDE_DIR squish.h REQUIRED)
    find_library(SQUISH_LIBRARY NAMES libsquish.a squish REQUIRED)
    add_library(squish UNKNOWN IMPORTED)
    set_target_properties(squish PROPERTIES IMPORTED_LOCATION ${SQUISH_LIBRARY} INTERFACE_INCLUDE_DIRECTORIES ${SQUISH_INCLUDE_DIR})
    if(SQUISH_LIBRARY MATCHES "\\.a$")
      # Debian's archive is built with OpenMP.
      target_link_libraries(squish INTERFACE gomp)
    endif()
    set(SQUISH_TARGET squish)
    pkg_check_modules(SPEEXDSP REQUIRED IMPORTED_TARGET GLOBAL speexdsp)
    set(SPEEXDSP_TARGET PkgConfig::SPEEXDSP)
  endif()
  # No distribution ships the patched Speex, so it is built from the commit and patch of the vcpkg port.
  file(STRINGS ${CMAKE_SOURCE_DIR}/ports/speex/portfile.cmake SPEEX_REF REGEX "^ *REF [0-9a-f]+")
  if(NOT SPEEX_REF MATCHES "REF ([0-9a-f]+)")
    message(FATAL_ERROR "No REF commit found in ports/speex/portfile.cmake")
  endif()
  ut_fetch(speex https://github.com/xiph/speex.git ${CMAKE_MATCH_1}
    PATCHES . ${CMAKE_SOURCE_DIR}/ports/speex/ut2004.patch
    COPY ${CMAKE_SOURCE_DIR}/ports/speex/CMakeLists.txt)
  target_link_libraries(speex PUBLIC ${SPEEXDSP_TARGET})
  # Static at the version vcpkg ships, distributions lag behind.
  FetchContent_Declare(opus
    # The mirror xiph.org redirects to has a chain older CA bundles lack, the devkitPro image among them.
    URL https://downloads.xiph.org/releases/opus/opus-1.6.1.tar.gz
        https://mirror.csclub.uwaterloo.ca/xiph/releases/opus/opus-1.6.1.tar.gz
    URL_HASH SHA256=6ffcb593207be92584df15b32466ed64bbec99109f007c82205f0194572411a1)
  FetchContent_MakeAvailable(opus)
  set_target_properties(opus PROPERTIES POSITION_INDEPENDENT_CODE ON)
  # Distributions change Bullet's soname every release, so it is linked statically, at the version vcpkg ships.
  # Its own CMake is skipped, the unity sources build the three libraries Karma needs.
  include(FetchContent)
  FetchContent_Declare(bullet3
    URL https://github.com/bulletphysics/bullet3/archive/3.25.tar.gz
    URL_HASH SHA512=7086e5fcf69635801bb311261173cb8d173b712ca1bd78be03df48fad884674e85512861190e45a1a62d5627aaad65cde08c175c44a3be9afa410d3dfd5358d4
    SOURCE_SUBDIR none)
  FetchContent_MakeAvailable(bullet3)
  foreach(lib LinearMath BulletCollision BulletDynamics)
    add_library(${lib} STATIC ${bullet3_SOURCE_DIR}/src/bt${lib}All.cpp)
    target_include_directories(${lib} SYSTEM PUBLIC ${bullet3_SOURCE_DIR}/src)
  endforeach()
  target_link_libraries(BulletCollision PUBLIC LinearMath)
  target_link_libraries(BulletDynamics PUBLIC BulletCollision)
  # Karma's install export would otherwise need these targets, the game never installs Karma.
  file(WRITE ${CMAKE_FIND_PACKAGE_REDIRECTS_DIR}/bullet-config.cmake
    "set(BULLET_ROOT_DIR ${bullet3_SOURCE_DIR})\nset(BULLET_INCLUDE_DIRS ${bullet3_SOURCE_DIR}/src)\nset(BULLET_LIBRARIES \$<BUILD_INTERFACE:BulletDynamics>)\n")
endif()
# OpenAL itself is loaded at runtime (ALFuncs.h) unless UT_NO_DLOPEN, only its headers are needed.
find_path(OPENAL_INCLUDE_DIR AL/al.h REQUIRED)
if(UT_UWP)
  # SDL dropped UWP after SDL2, this fork carries the backend on. Its CMake build leaves the DLL loader out, without
  # which SDL cannot load ANGLE, it reports fullscreen it did not get, and it claims an on-screen keyboard on the
  # desktop, which would give a PC the phone menus.
  set(SDL_SHARED ON)
  set(SDL_STATIC OFF)
  set(SDL_TEST_LIBRARY OFF)
  # Branch uwp-3.4.20
  ut_fetch(SDL3 https://github.com/XboxEmulationHub/SDL3-uwp.git ec2e0e7c77ec9a04437eb3ae884d62ae0e6129b4
    PATCHES . ${CMAKE_SOURCE_DIR}/Uwp/sdl3-uwp.patch)
else()
  find_package(SDL3 3.4 CONFIG REQUIRED)
endif()
add_subdirectory(Tools/NVTriStrip)
add_subdirectory(metoolkit-karma)

set(UT_MODULES Http Core Engine Fire IpDrv UWeb Editor OpenGLDrv ALAudio
    XGame XInterface Onslaught SDLDrv SDLLaunch)
# UCC is a tool for the build host, a cross build would not run it.
if(NOT CMAKE_CROSSCOMPILING)
  list(APPEND UT_MODULES UCC)
endif()
# StaticLink.h registers no UTV2004 classes, so it only works as a loaded module.
if(NOT UT_STATIC_LINK)
  list(APPEND UT_MODULES UTV2004)
endif()
# Read at configure time, so the log and the crash reports of a build name the commit it was configured at.
execute_process(COMMAND git describe --always --dirty WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
  OUTPUT_VARIABLE UT_PORT_VERSION OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
# Only a build of a release tag has a version to compare with the web master's, every other build is develop.
# The tag CI builds is named, as a release candidate and the release can be tags on one commit.
set(UT_VERSION develop)
set(UT_TAG "$ENV{GITHUB_REF_NAME}")
if("$ENV{GITHUB_REF_TYPE}" STREQUAL "tag")
  string(REGEX REPLACE "^v" "" UT_VERSION "${UT_TAG}")
else()
  execute_process(COMMAND git describe --tags --abbrev=0 --match v[0-9]* WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    OUTPUT_VARIABLE UT_TAG OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
endif()
# Windows Installer versions are three numbers, so a tag like v1.0.0-rc.2 gives 1.0.0.
set(UT_MSI_VERSION 0.0.0)
if(UT_TAG MATCHES "^v([0-9]+\\.[0-9]+\\.[0-9]+)")
  set(UT_MSI_VERSION ${CMAKE_MATCH_1})
endif()
foreach(m ${UT_MODULES})
  add_subdirectory(${m})
endforeach()
if(ANDROID)
  add_subdirectory(Android)
  return()
endif()
if(EMSCRIPTEN)
  add_subdirectory(Emscripten)
  return()
endif()
if(NINTENDO_SWITCH)
  add_subdirectory(Switch)
  return()
endif()
if(UT_UWP)
  add_subdirectory(Uwp)
  return()
endif()
if(IOS)
  add_subdirectory(iOS)
  return()
endif()

# -NOH keeps the checked-in *Classes.h headers. The source path is relative because the engine's
# command line parser stops at spaces.
cmake_path(RELATIVE_PATH CMAKE_SOURCE_DIR BASE_DIRECTORY ${UT_SYSTEM_DIR} OUTPUT_VARIABLE UT_SOURCE_FROM_SYSTEM)
# Online servers reject packages that differ from retail, even by GUID, so Scripts/ tracks the retail
# packages and ucc make only compiles this port's own ones, which no server checks.
set(UT_OWN_SCRIPTS ${UT_SCRIPTS_DIR}/GUI2K4Fix.u ${UT_SCRIPTS_DIR}/XAdminFix.u)
set(UT_RETAIL_DIR "$ENV{UT_RETAIL_DIR}" CACHE PATH "Installed UT2004 that provides the content ucc_make loads")
if(EXISTS "${UT_RETAIL_DIR}/Textures")
  # The retail packages import sounds and meshes, so they only load with the install's content in reach.
  file(READ ${CMAKE_SOURCE_DIR}/System/Default.ini UT_MAKE_INI)
  foreach(dir Maps Textures Sounds Music StaticMeshes Animations)
    string(REPLACE "Paths=../${dir}/" "Paths=${UT_RETAIL_DIR}/${dir}/" UT_MAKE_INI "${UT_MAKE_INI}")
  endforeach()
  file(WRITE ${UT_SYSTEM_DIR}/Make.ini "${UT_MAKE_INI}")
  set(UT_MAKE_INI -INI=Make.ini)
endif()
# ucc make skips packages that exist, so the own ones are removed first and the result goes back into Scripts/.
add_custom_target(ucc_make
  COMMAND ${CMAKE_COMMAND} -E rm -f ${UT_OWN_SCRIPTS}
  COMMAND $<TARGET_FILE:UCC> make -NOH -SOURCE=${UT_SOURCE_FROM_SYSTEM} ${UT_MAKE_INI}
  COMMAND ${CMAKE_COMMAND} -E copy ${UT_OWN_SCRIPTS} ${CMAKE_SOURCE_DIR}/Scripts
  WORKING_DIRECTORY ${UT_SYSTEM_DIR}
  DEPENDS ut_stage UCC Core Engine Editor IpDrv UWeb Fire XGame XInterface Onslaught $<TARGET_NAME_IF_EXISTS:UTV2004>
  USES_TERMINAL VERBATIM)

if(TARGET UCC)
  enable_testing()
  # The first run's zip and ISO readers and path filter, built apart from the engine.
  add_executable(content_test SDLLaunch/Src/ContentTest.cpp SDLLaunch/Src/SDLLaunchContent.cpp)
  target_link_libraries(content_test PRIVATE SDL3::SDL3 ZLIB::ZLIB)
  # Outside System, which is what gets packaged.
  foreach(cfg "" _DEBUG _RELEASE _RELWITHDEBINFO _MINSIZEREL)
    set_target_properties(content_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY${cfg} ${CMAKE_BINARY_DIR}/Test)
  endforeach()
  add_test(NAME content
    COMMAND ${CMAKE_COMMAND} -DTEST=$<TARGET_FILE:content_test> -DDIR=${CMAKE_BINARY_DIR}/Test/content -P ${CMAKE_SOURCE_DIR}/Tools/ContentTest.cmake)
  set_tests_properties(content PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${UT_SYSTEM_DIR}")
  add_test(NAME foliage_pack
    COMMAND ${CMAKE_COMMAND} -DDIR=${CMAKE_SOURCE_DIR}/Foliage -P ${CMAKE_SOURCE_DIR}/Tools/FoliagePack.cmake)
  find_package(GTest CONFIG QUIET)
  if(GTest_FOUND)
    add_subdirectory(Tests)
  endif()
endif()
if(UT_ASSETS_DIR AND TARGET UCC)
  add_test(NAME test_ini
    COMMAND ${CMAKE_COMMAND} -DSOURCE=${CMAKE_SOURCE_DIR} -P ${CMAKE_SOURCE_DIR}/Tools/TestIni.cmake
    WORKING_DIRECTORY ${UT_SYSTEM_DIR})
  set_tests_properties(test_ini PROPERTIES FIXTURES_SETUP ini)
  add_test(NAME server_smoke
    COMMAND ${CMAKE_COMMAND} -DUCC=$<TARGET_FILE:UCC> -P ${CMAKE_SOURCE_DIR}/Tools/ServerSmoke.cmake
    WORKING_DIRECTORY ${UT_SYSTEM_DIR})
  add_test(NAME package_sweep
    COMMAND ${CMAKE_COMMAND} -DUCC=$<TARGET_FILE:UCC> "-DPACKAGES=../../Scripts/*.u ../assets/src/Maps/*.ut2" -P ${CMAKE_SOURCE_DIR}/Tools/PackageSweep.cmake
    WORKING_DIRECTORY ${UT_SYSTEM_DIR})
  add_test(NAME render_smoke
    COMMAND ${CMAKE_COMMAND} -DCLIENT=$<TARGET_FILE:SDLLaunch> -P ${CMAKE_SOURCE_DIR}/Tools/RenderSmoke.cmake
    WORKING_DIRECTORY ${UT_SYSTEM_DIR})
  set(UT_SERVER_TESTS server_smoke package_sweep render_smoke)
  if(TARGET ut_tests)
    add_test(NAME engine
      COMMAND ut_tests DM-Rankin?game=XGame.xDeathMatch?MinPlayers=4?QuickStart=true -INI=Smoke.ini -USERINI=SmokeUser.ini -nohomedir -multihome=127.0.0.1 -PORT=7800
      WORKING_DIRECTORY ${UT_SYSTEM_DIR})
    list(APPEND UT_SERVER_TESTS engine)
  endif()
  # They share the inis. Each server gets ports of its own, as on Linux a killed server holds its ports until its exit
  # is done, which can be after the next test started. They listen on loopback only, which keeps the Windows firewall
  # from asking about network access.
  set_tests_properties(${UT_SERVER_TESTS} PROPERTIES FIXTURES_REQUIRED ini RESOURCE_LOCK server)
endif()

# cpack -G ZIP -C Release gives the game folder a player unpacks and runs. It has no shared Scripts
# folder beside it, so the script packages and cache records go into System and its Default.ini looks there.
if(TARGET UCC)
  # A macOS bundle holds the game folder in its resources, the binaries go where macOS looks for them.
  if(APPLE)
    set(UT_APP UT2004.app/Contents)
    set(UT_GAME_DIR ${UT_APP}/Resources)
  else()
    set(UT_GAME_DIR .)
  endif()
  set(CMAKE_INSTALL_SYSTEM_RUNTIME_DESTINATION ${UT_GAME_DIR}/System)
  # The physics submodule and the fetched libraries have install rules of their own, the archive only takes this component.
  set(CMAKE_INSTALL_DEFAULT_COMPONENT_NAME game)
  include(InstallRequiredSystemLibraries)
  install(DIRECTORY System ${UT_DATA_DIRS} DESTINATION ${UT_GAME_DIR})
  if(APPLE)
    install(DIRECTORY ${UT_SYSTEM_DIR}/ DESTINATION ${UT_APP}/MacOS USE_SOURCE_PERMISSIONS
      FILES_MATCHING PATTERN "*-bin" PATTERN LIPSincData EXCLUDE)
    install(DIRECTORY ${UT_SYSTEM_DIR}/ DESTINATION ${UT_APP}/Frameworks USE_SOURCE_PERMISSIONS
      FILES_MATCHING PATTERN "*.dylib" PATTERN LIPSincData EXCLUDE)
    configure_file(Mac/Info.plist.in ${CMAKE_BINARY_DIR}/Info.plist @ONLY)
    install(FILES ${CMAKE_BINARY_DIR}/Info.plist DESTINATION ${UT_APP})
    # The launcher icon is the only artwork, at the one size macOS scales down from.
    set(UT_ICNS ${CMAKE_BINARY_DIR}/UT2004.icns)
    if(NOT EXISTS ${UT_ICNS})
      execute_process(COMMAND sips -z 512 512 -s format icns ${CMAKE_SOURCE_DIR}/Android/app/src/main/res/mipmap-mdpi/ic_launcher.png --out ${UT_ICNS}
        OUTPUT_QUIET COMMAND_ERROR_IS_FATAL ANY)
    endif()
    install(FILES ${UT_ICNS} DESTINATION ${UT_GAME_DIR})
  else()
    install(DIRECTORY ${UT_SYSTEM_DIR}/ DESTINATION System USE_SOURCE_PERMISSIONS
      FILES_MATCHING PATTERN "*.exe" PATTERN "*.dll" PATTERN "*.so" PATTERN "*.so.*" PATTERN "*-bin"
      PATTERN "ut_tests*" EXCLUDE)
  endif()
  install(DIRECTORY Scripts/ DESTINATION ${UT_GAME_DIR}/System)
  install(CODE "set(UT_GAME_DIR ${UT_GAME_DIR})")
  install(CODE [[set(INI "$ENV{DESTDIR}${CMAKE_INSTALL_PREFIX}/${UT_GAME_DIR}/System/Default.ini")]])
  install(SCRIPT Tools/ReleaseIni.cmake)
  install(FILES README.md NOTICE.md LICENSE DESTINATION .)
  if(APPLE)
    # Ad-hoc unless an identity is given. The modules first, a bundle's signature covers what is signed inside it.
    set(UT_CODESIGN_IDENTITY "-" CACHE STRING "Identity codesign signs the bundle with, - for an ad-hoc signature")
    install(CODE "set(UT_CODESIGN_IDENTITY \"${UT_CODESIGN_IDENTITY}\")")
    install(CODE [[
      set(app "$ENV{DESTDIR}${CMAKE_INSTALL_PREFIX}/UT2004.app")
      file(GLOB code "${app}/Contents/Frameworks/*.dylib" "${app}/Contents/MacOS/ucc-bin")
      execute_process(COMMAND codesign --force --sign ${UT_CODESIGN_IDENTITY} ${code} COMMAND_ERROR_IS_FATAL ANY)
      execute_process(COMMAND codesign --force --sign ${UT_CODESIGN_IDENTITY} ${app} COMMAND_ERROR_IS_FATAL ANY)
    ]])
  elseif(NOT WIN32)
    # SDL 3 is not in the distributions yet, so the library the build used goes along.
    if(TARGET SDL3::SDL3-shared)
      install(IMPORTED_RUNTIME_ARTIFACTS SDL3::SDL3-shared DESTINATION System)
    endif()
    # Fedora installs no speexdsp by default, and without it the audio module does not load.
    if(SPEEXDSP_LINK_LIBRARIES)
      file(REAL_PATH "${SPEEXDSP_LINK_LIBRARIES}" SPEEXDSP_FILE)
      install(FILES ${SPEEXDSP_FILE} DESTINATION System RENAME libspeexdsp.so.1)
    endif()
    install(PROGRAMS Linux/install.sh DESTINATION .)
    install(FILES Android/app/src/main/res/mipmap-mdpi/ic_launcher.png DESTINATION . RENAME ut2004.png)
  endif()
  if(WIN32)
    # The installer, from the same files the archive gets. Needs the WiX .NET tool with its UI and Util extensions.
    find_program(WIX_EXECUTABLE wix)
    set(UT_MSI_DIR ${CMAKE_BINARY_DIR}/msi)
    add_custom_target(msi
      COMMAND ${CMAKE_COMMAND} -E rm -rf ${UT_MSI_DIR}
      COMMAND ${CMAKE_COMMAND} --install ${CMAKE_BINARY_DIR} --config $<CONFIG> --component game --prefix ${UT_MSI_DIR}/stage
      COMMAND ${CMAKE_COMMAND} -DSOURCE=${CMAKE_SOURCE_DIR} -DOUT=${UT_MSI_DIR}/License.rtf -P ${CMAKE_SOURCE_DIR}/Tools/LicenseRtf.cmake
      COMMAND ${WIX_EXECUTABLE} build -acceptEula wix7 -arch $<IF:$<EQUAL:${CMAKE_SIZEOF_VOID_P},8>,x64,x86>
        -ext WixToolset.UI.wixext -ext WixToolset.Util.wixext
        -d Stage=${UT_MSI_DIR}/stage -d Source=${CMAKE_SOURCE_DIR} -d LicenseRtf=${UT_MSI_DIR}/License.rtf -d Version=${UT_MSI_VERSION}
        -o ${CMAKE_BINARY_DIR}/UT2004.msi ${CMAKE_SOURCE_DIR}/Windows/UT2004.wxs
      DEPENDS SDLLaunch UCC Core Engine Editor IpDrv UWeb Fire XGame XInterface Onslaught SDLDrv OpenGLDrv ALAudio $<TARGET_NAME_IF_EXISTS:UTV2004>
      VERBATIM)
  endif()
  set(CPACK_PACKAGE_NAME UT2004)
  set(CPACK_DMG_VOLUME_NAME UT2004)
  set(CPACK_PACKAGE_FILE_NAME UT2004-${CMAKE_SYSTEM_NAME}-${CMAKE_SYSTEM_PROCESSOR})
  set(CPACK_INCLUDE_TOPLEVEL_DIRECTORY OFF)
  set(CPACK_INSTALL_CMAKE_PROJECTS "${CMAKE_BINARY_DIR};UT2004;game;/")
  include(CPack)
endif()
