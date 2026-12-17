# build/<preset>/ipa/Payload/UT2004.app and build/<preset>/UT2004.ipa, which sideloading tools such as AltStore sign with the
# player's Apple ID.
if(CMAKE_OSX_SYSROOT MATCHES "[Ss]imulator")
  set(UT_IOS_PLATFORM iPhoneSimulator)
else()
  set(UT_IOS_PLATFORM iPhoneOS)
endif()
configure_file(Info.plist.in ${CMAKE_BINARY_DIR}/Info.plist.in @ONLY)
set_target_properties(SDLLaunch PROPERTIES MACOSX_BUNDLE ON MACOSX_BUNDLE_INFO_PLIST ${CMAKE_BINARY_DIR}/Info.plist.in)
# The main thread gets 1 MB on iOS, garbage collection and script recursion need the 8 MB the other builds have.
target_link_options(SDLLaunch PRIVATE LINKER:-stack_size,0x800000)

# The launcher icon is the only artwork, scaled up and put on an opaque background, as iOS shows transparency as black.
set(UT_ICON_DIR ${CMAKE_BINARY_DIR}/icons)
foreach(icon "60x60@2x:120" "60x60@3x:180" "76x76@2x~ipad:152" "83.5x83.5@2x~ipad:167")
  string(REPLACE ":" ";" icon ${icon})
  list(GET icon 0 name)
  list(GET icon 1 size)
  set(png ${UT_ICON_DIR}/AppIcon${name}.png)
  if(NOT EXISTS ${png})
    file(MAKE_DIRECTORY ${UT_ICON_DIR})
    execute_process(COMMAND sips -z ${size} ${size} -s format jpeg ${CMAKE_SOURCE_DIR}/Android/app/src/main/res/mipmap-mdpi/ic_launcher.png --out ${CMAKE_BINARY_DIR}/icon.jpg
      OUTPUT_QUIET COMMAND_ERROR_IS_FATAL ANY)
    execute_process(COMMAND sips -s format png ${CMAKE_BINARY_DIR}/icon.jpg --out ${png} OUTPUT_QUIET COMMAND_ERROR_IS_FATAL ANY)
  endif()
endforeach()

find_package(Python3 3.8 REQUIRED COMPONENTS Interpreter)
# The bundle is flat, the game folder sits beside the executable.
set(UT_APP_DIR ${CMAKE_BINARY_DIR}/ipa/Payload/UT2004.app)
set(dirs "")
foreach(dir ${UT_DATA_DIRS})
  list(APPEND dirs COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_SOURCE_DIR}/${dir} ${UT_APP_DIR}/${dir})
endforeach()
add_custom_target(ut_ipa
  COMMAND ${CMAKE_COMMAND} -E rm -rf ${CMAKE_BINARY_DIR}/ipa ${CMAKE_BINARY_DIR}/UT2004.ipa
  COMMAND ${CMAKE_COMMAND} -E copy_directory $<TARGET_BUNDLE_DIR:SDLLaunch> ${UT_APP_DIR}
  COMMAND ${CMAKE_COMMAND} -E copy_directory ${UT_ICON_DIR} ${UT_APP_DIR}
  COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_SOURCE_DIR}/System ${UT_APP_DIR}/System
  COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_SOURCE_DIR}/Scripts ${UT_APP_DIR}/System
  ${dirs}
  COMMAND ${CMAKE_COMMAND} -E copy ${CMAKE_SOURCE_DIR}/README.md ${CMAKE_SOURCE_DIR}/NOTICE.md ${CMAKE_SOURCE_DIR}/LICENSE ${UT_APP_DIR}
  COMMAND ${CMAKE_COMMAND} -DINI=${UT_APP_DIR}/System/Default.ini -P ${CMAKE_SOURCE_DIR}/Tools/ReleaseIni.cmake
  COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/Android/pack_common.py ${UT_APP_DIR}/System/Default.ini
  # Ad-hoc, the sideloading tool signs it again for the player's device. The simulator runs it as it is.
  COMMAND codesign --force --sign - ${UT_APP_DIR}
  COMMAND ditto -c -k --keepParent ${CMAKE_BINARY_DIR}/ipa/Payload ${CMAKE_BINARY_DIR}/UT2004.ipa
  DEPENDS SDLLaunch
  USES_TERMINAL VERBATIM)
