if(WIN32 OR EMSCRIPTEN)
  set(SDLLAUNCH_OUTPUT UT2004)
else()
  set(SDLLAUNCH_OUTPUT ut2004-bin)
endif()
if(NOT EMSCRIPTEN AND NOT UT_UWP)
  set(SDLLAUNCH_CONTENT SDLLaunchContent.cpp HttpFile.cpp)
endif()
ut_module(SDLLaunch WIN32 OUTPUT ${SDLLAUNCH_OUTPUT} SOURCES SDLLaunch.cpp ${SDLLAUNCH_CONTENT} DEPS Engine SDL3::SDL3 ZLIB::ZLIB)
set_property(SOURCE Src/SDLLaunch.cpp APPEND PROPERTY COMPILE_DEFINITIONS UT_PORT_VERSION="${UT_PORT_VERSION}")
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
if(ANDROID)
  target_sources(SDLLaunch PRIVATE Src/SDLLaunchAndroid.cpp)
  # System and script files ship xz compressed inside the APK, the content comes as a .tar.xz on first run.
  target_link_libraries(SDLLaunch PRIVATE LibLZMA::LibLZMA)
endif()
if(NOT EMSCRIPTEN)
  # Engine free, so they are safe in the executable before the allocator is set.
  find_package(OpenSSL REQUIRED)
  target_link_libraries(SDLLaunch PRIVATE OpenSSL::Crypto Http)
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
  ut_content_source(ASSETS SHA256)
  ut_content_source(FULL SHA256 SIZE UNPACKED)
  foreach(key SIZE UNPACKED)
    if(NOT UT_FULL_${key})
      set(UT_FULL_${key} 0)
    endif()
  endforeach()
  target_compile_definitions(SDLLaunch PRIVATE UT_ASSETS_URL="${UT_ASSETS_URL}" UT_ASSETS_SHA256="${UT_ASSETS_SHA256}"
    UT_FULL_URL="${UT_FULL_URL}" UT_FULL_SHA256="${UT_FULL_SHA256}" UT_FULL_SIZE=${UT_FULL_SIZE}LL UT_FULL_UNPACKED=${UT_FULL_UNPACKED}LL)
endif()
if(EMSCRIPTEN)
  # appGetDllHandle can't dlsym in a browser, so it looks the linked packages up in this table.
  get_property(pkgs GLOBAL PROPERTY UT_LINKED_PACKAGES)
  set(decls "")
  set(checks "")
  foreach(pkg ${pkgs})
    string(APPEND decls "extern unsigned char GLoaded${pkg};\n")
    string(APPEND checks "\tif (!strcmp(Symbol, \"GLoaded${pkg}\")) return &GLoaded${pkg};\n")
  endforeach()
  file(CONFIGURE OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/LinkedPackages.cpp CONTENT
    "#include <string.h>\n${decls}extern \"C\" void* appLinkedPackage(const char* Symbol)\n{\n${checks}\treturn 0;\n}\n")
  target_sources(SDLLaunch PRIVATE Src/SDLLaunchWeb.cpp ${CMAKE_CURRENT_BINARY_DIR}/LinkedPackages.cpp)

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
    -lopenal -lidbfs.js -sFETCH -sFORCE_FILESYSTEM -sEXIT_RUNTIME=0 -sENVIRONMENT=web
    -sEXPORTED_RUNTIME_METHODS=FS,IDBFS,addRunDependency,removeRunDependency
    # Lets the engine wait for content from IndexedDB and for the next animation frame.
    -sJSPI
    "SHELL:--js-library ${content}")
endif()
