set(CORE_SRC Core.cpp FFileManagerStd.cpp UExporter.cpp UFactory.cpp UnAnsi.cpp UnArc.cpp UnBits.cpp UnCache.cpp
    UnClass.cpp UnCoreNative.cpp UnCoreNet.cpp UnCorSc.cpp UnLinker.cpp UnMath.cpp UnVerify.cpp
    UnMem.cpp UnMisc.cpp UnName.cpp UnObj.cpp UnProp.cpp UnSandbox.cpp)
if(WIN32)
  if(NOT UT_UWP)
    set(CORE_PLATFORM_LIBS winmm shlwapi)
  endif()
  ut_module(Core SHARED
    SOURCES ${CORE_SRC} UnVcWin32.cpp
    PCH CorePrivate.h Core.cpp
    NOPCH FFileManagerStd.cpp UnAnsi.cpp UnVcWin32.cpp
    DEPS Vorbis::vorbisfile ZLIB::ZLIB ${CORE_PLATFORM_LIBS})
else()
  ut_module(Core SHARED SOURCES ${CORE_SRC} UnUnix.cpp DEPS Vorbis::vorbisfile ZLIB::ZLIB)
endif()

set_property(SOURCE Src/UnMisc.cpp APPEND PROPERTY COMPILE_DEFINITIONS UT_PORT_VERSION="${UT_PORT_VERSION}")
