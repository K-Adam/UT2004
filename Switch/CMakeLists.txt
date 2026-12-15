# newlib has only the POSIX names of the permission bits.
target_compile_definitions(MeGlobals PRIVATE S_IREAD=S_IRUSR S_IWRITE=S_IWUSR)
# usrsctp is written for the BSDs, Linux and Windows. It gets the BSD type names and, from include, the BSD headers and
# declarations newlib lacks.
target_compile_definitions(usrsctp PRIVATE _DEFAULT_SOURCE)
target_include_directories(usrsctp PRIVATE include)
target_sources(SDLDrv PRIVATE ${CMAKE_SOURCE_DIR}/SDLDrv/Src/SDLSwitchKeyboard.cpp)
# SDLLaunchSwitch.cpp has the reasons.
target_link_options(SDLLaunch PRIVATE -Wl,--wrap=getnameinfo -Wl,--wrap=getaddrinfo)

# build/switch/sd is copied to the root of the SD card. The game content goes into sd/switch/ut2004 beside System.
set(UT_SD_DIR ${CMAKE_BINARY_DIR}/sd/switch/ut2004)

nx_generate_nacp(OUTPUT UT2004.nacp NAME UT2004 AUTHOR "github.com/K-Adam/UT2004" VERSION ${UT_VERSION})
nx_create_nro(ut2004_nro TARGET SDLLaunch OUTPUT ${UT_SD_DIR}/UT2004.nro ICON ${CMAKE_CURRENT_SOURCE_DIR}/icon.jpg NACP UT2004.nacp)

set(dirs "")
foreach(dir ${UT_DATA_DIRS})
  list(APPEND dirs COMMAND ${CMAKE_COMMAND} -E copy_directory_if_different ${CMAKE_SOURCE_DIR}/${dir} ${UT_SD_DIR}/${dir})
endforeach()
add_custom_target(ut_switch ALL
  COMMAND ${CMAKE_COMMAND} -E copy_directory_if_different ${CMAKE_SOURCE_DIR}/System ${UT_SD_DIR}/System
  COMMAND ${CMAKE_COMMAND} -E copy_directory_if_different ${CMAKE_SOURCE_DIR}/Scripts ${UT_SD_DIR}/System
  COMMAND ${CMAKE_COMMAND} -DINI=${UT_SD_DIR}/System/Default.ini -P ${CMAKE_SOURCE_DIR}/Tools/ReleaseIni.cmake
  COMMAND ${CMAKE_COMMAND} -DINI=${UT_SD_DIR}/System/Default.ini -P ${CMAKE_CURRENT_SOURCE_DIR}/SwitchIni.cmake
  ${dirs}
  DEPENDS ut2004_nro
  VERBATIM)

# Only what the build put there, content copied in for a test stays out.
list(TRANSFORM UT_DATA_DIRS PREPEND switch/ut2004/ OUTPUT_VARIABLE zip_dirs)
add_custom_target(ut_switch_zip
  COMMAND ${CMAKE_COMMAND} -E tar cf ${CMAKE_BINARY_DIR}/UT2004-${UT_VERSION}-switch.zip --format=zip
    switch/ut2004/UT2004.nro switch/ut2004/System ${zip_dirs}
  WORKING_DIRECTORY ${CMAKE_BINARY_DIR}/sd
  DEPENDS ut_switch
  VERBATIM)
