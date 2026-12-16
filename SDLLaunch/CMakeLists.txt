if(WIN32 OR EMSCRIPTEN OR IOS)
  set(SDLLAUNCH_OUTPUT UT2004)
else()
  set(SDLLAUNCH_OUTPUT ut2004-bin)
endif()
if(UT_CONTENT_DOWNLOAD)
  set(SDLLAUNCH_CONTENT SDLLaunchContent.cpp HttpFile.cpp)
endif()
ut_module(SDLLaunch WIN32 OUTPUT ${SDLLAUNCH_OUTPUT} SOURCES SDLLaunch.cpp ${SDLLAUNCH_CONTENT} DEPS Engine SDL3::SDL3 ZLIB::ZLIB)
set_property(SOURCE Src/SDLLaunch.cpp APPEND PROPERTY COMPILE_DEFINITIONS UT_PORT_VERSION="${UT_PORT_VERSION}")
if(NOT EMSCRIPTEN)
  # The crash report, the page sends its own.
  target_link_libraries(SDLLaunch PRIVATE Http)
endif()
if(UT_STATIC_LINK)
  target_link_libraries(SDLLaunch PRIVATE SDLDrv OpenGLDrv ALAudio Fire IpDrv UWeb XGame XInterface Onslaught Editor ${GLES_TARGET})
  # UnNullRenderDevice.h includes EnginePrivate.h.
  target_include_directories(SDLLaunch PRIVATE ${CMAKE_SOURCE_DIR}/Engine/Src ${CMAKE_SOURCE_DIR}/OpenGLDrv/Src)
endif()
if(UT_UWP)
  # An object file, so the entry point pulls the C++/CX runtime in before the C runtime's startup code asks for the same symbols.
  add_library(SDLLaunchUwp OBJECT Src/SDLLaunchUwp.cpp)
  target_compile_options(SDLLaunchUwp PRIVATE /ZW)
  target_link_libraries(SDLLaunchUwp PRIVATE SDL3::SDL3)
  target_sources(SDLLaunch PRIVATE $<TARGET_OBJECTS:SDLLaunchUwp>)
  # The engine's objects name the C runtime first, the C++/CX runtime has to be searched before it.
  target_link_options(SDLLaunch PRIVATE /NODEFAULTLIB:vccorlib /NODEFAULTLIB:msvcrt vccorlib.lib msvcrt.lib)
  # The layout in Uwp/ is the package, not what the Visual Studio project would make of the executable.
  set_target_properties(SDLLaunch PROPERTIES VS_GLOBAL_AppxPackage false)
elseif(WIN32)
  target_sources(SDLLaunch PRIVATE Src/SDLLaunch.rc)
  # A GUI subsystem exe that still enters through main.
  target_link_options(SDLLaunch PRIVATE /ENTRY:mainCRTStartup)
endif()
if(UT_MOBILE)
  target_sources(SDLLaunch PRIVATE Src/SDLLaunchMobile.cpp)
endif()
if(ANDROID OR UT_ASSETS_DOWNLOAD)
  # Android ships its system and script files xz compressed inside the APK, and the hosted content is a .tar.xz.
  find_package(LibLZMA REQUIRED)
  target_sources(SDLLaunch PRIVATE Src/TarXz.cpp)
  target_link_libraries(SDLLaunch PRIVATE LibLZMA::LibLZMA)
endif()
if(ANDROID)
  target_sources(SDLLaunch PRIVATE Src/SDLLaunchAndroid.cpp)
endif()
if(NINTENDO_SWITCH)
  target_sources(SDLLaunch PRIVATE Src/SDLLaunchSwitch.cpp)
  # libgcc's unwinder has guarded control stack code (mrs x1, gcspr_el0 and gcspopm) that only runs where CHKFEAT
  # reports the feature, never on the Switch's CPU. Ryujinx translates whole functions and cannot decode those, so
  # every exception the engine throws and catches would stop it. They become mov x1, xzr and nop. Any other count of
  # matches means the bytes turned up elsewhere, so the build stops rather than patch them.
  add_custom_command(TARGET SDLLaunch POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E env PERLIO=:raw perl -0777 -pi -e "$n = s/\\x21\\x25\\x3b\\xd5/\\xe1\\x03\\x1f\\xaa/g + s/\\x3f\\x77\\x2b\\xd5/\\x1f\\x20\\x03\\xd5/g; die \"patched $n instructions, not 5\\n\" unless $n == 5" $<TARGET_FILE:SDLLaunch>
    VERBATIM)
endif()
if(UT_CONTENT_DOWNLOAD)
  # Engine free, so they are safe in the executable before the allocator is set.
  if(USE_MBEDTLS)
    target_sources(SDLLaunch PRIVATE Src/DigestMbedTls.cpp)
    target_link_libraries(SDLLaunch PRIVATE MbedTLS::MbedTLS)
  else()
    find_package(OpenSSL REQUIRED)
    target_sources(SDLLaunch PRIVATE Src/DigestOpenSsl.cpp)
    target_link_libraries(SDLLaunch PRIVATE OpenSSL::Crypto)
  endif()
  # The content downloads. Read on every configure unless set with -D, so test builds can point at localhost.
  set(UT_ASSETS_ENV ${CMAKE_SOURCE_DIR}/Android/assets.env)
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${UT_ASSETS_ENV})
  # The digest and sizes belong to the hosted file, so a URL set with -D only gets what is set with -D too.
  macro(ut_content_source name)
    if(NOT UT_${name}_URL)
      foreach(key URL ${ARGN})
        file(STRINGS ${UT_ASSETS_ENV} UT_${name}_${key} REGEX "^UT_${name}_${key}=")
        string(REGEX REPLACE "^UT_${name}_${key}=" "" UT_${name}_${key} "${UT_${name}_${key}}")
      endforeach()
    endif()
  endmacro()
  ut_content_source(ASSETS SHA256 SIZE UNPACKED)
  ut_content_source(FULL SIZE UNPACKED)
  ut_content_source(ISO SIZE)
  foreach(key ASSETS_SIZE ASSETS_UNPACKED FULL_SIZE FULL_UNPACKED ISO_SIZE)
    if(NOT UT_${key})
      set(UT_${key} 0)
    endif()
  endforeach()
  target_compile_definitions(SDLLaunch PRIVATE UT_ASSETS_URL="${UT_ASSETS_URL}" UT_ASSETS_SHA256="${UT_ASSETS_SHA256}" UT_ASSETS_SIZE=${UT_ASSETS_SIZE}LL UT_ASSETS_UNPACKED=${UT_ASSETS_UNPACKED}LL
    UT_FULL_URL="${UT_FULL_URL}" UT_FULL_SIZE=${UT_FULL_SIZE}LL UT_FULL_UNPACKED=${UT_FULL_UNPACKED}LL
    UT_ISO_URL="${UT_ISO_URL}" UT_ISO_SIZE=${UT_ISO_SIZE}LL)
endif()
if(UT_NO_DLOPEN)
  # appGetDllHandle has no dlsym, so it looks the linked packages up in this table.
  get_property(pkgs GLOBAL PROPERTY UT_LINKED_PACKAGES)
  set(decls "")
  set(checks "")
  foreach(pkg ${pkgs})
    string(APPEND decls "extern unsigned char GLoaded${pkg};\n")
    string(APPEND checks "\tif (!strcmp(Symbol, \"GLoaded${pkg}\")) return &GLoaded${pkg};\n")
  endforeach()
  file(CONFIGURE OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/LinkedPackages.cpp CONTENT
    "#include <string.h>\n${decls}extern \"C\" void* appLinkedPackage(const char* Symbol)\n{\n${checks}\treturn 0;\n}\n")
  target_sources(SDLLaunch PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/LinkedPackages.cpp)
endif()
if(EMSCRIPTEN)
  target_sources(SDLLaunch PRIVATE Src/SDLLaunchWeb.cpp)

  set(content ${CMAKE_SOURCE_DIR}/Emscripten/content.js)
  # Emscripten/index.html loads UT2004.js after the system package loader.
  set_target_properties(SDLLaunch PROPERTIES SUFFIX .js RUNTIME_OUTPUT_DIRECTORY_RELEASE ${CMAKE_BINARY_DIR} LINK_DEPENDS "${content}")
  target_link_options(SDLLaunch PRIVATE
    # Garbage collection and script recursion need far more than the 64 KB default.
    -sSTACK_SIZE=8MB
    # Reports a stack overflow, which otherwise corrupts memory without a sign.
    -sSTACK_OVERFLOW_CHECK=1
    -sALLOW_MEMORY_GROWTH -sINITIAL_MEMORY=512MB -sMAXIMUM_MEMORY=4GB
    # Without FULL_ES3 only what WebGL 2 offers natively links.
    -sMIN_WEBGL_VERSION=2 -sMAX_WEBGL_VERSION=2 -sGL_ENABLE_GET_PROC_ADDRESS
    -lopenal -lidbfs.js -sFETCH -sFETCH_STREAMING=1 -sFORCE_FILESYSTEM -sEXIT_RUNTIME=0 -sENVIRONMENT=web
    -sEXPORTED_RUNTIME_METHODS=FS,IDBFS,addRunDependency,removeRunDependency
    # Lets the engine wait for content from IndexedDB and for the next animation frame.
    -sJSPI
    "SHELL:--js-library ${content}")
endif()
