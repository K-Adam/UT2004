# Lays the app out in build/uwp/layout, which Windows can register as it is and makeappx packs for the console.
set(UT_UWP_LAYOUT ${CMAKE_BINARY_DIR}/layout)
set(UT_UWP_GAME ${UT_UWP_LAYOUT}/Game)
set(UT_UWP_KIT "[HKEY_LOCAL_MACHINE\\SOFTWARE\\Microsoft\\Windows Kits\\Installed Roots;KitsRoot10]/bin/${CMAKE_VS_WINDOWS_TARGET_PLATFORM_VERSION}/x64")
find_program(MAKEPRI_EXECUTABLE makepri HINTS ${UT_UWP_KIT} REQUIRED)
# The taskbar draws the logo on a plate of the tile color unless an unplated one is found, which only works through
# resources.pri. It indexes a folder of the logos alone, the game files would make it huge.
set(UT_UWP_PRI ${CMAKE_BINARY_DIR}/pri)
set(UT_UWP_LOGO ${CMAKE_SOURCE_DIR}/Android/app/src/main/res/mipmap-mdpi/ic_launcher.png)
# The certificates SystemCaBundle reads. Each configure takes Mozilla's current set, a failed download keeps the last one.
set(UT_UWP_CACERT ${CMAKE_BINARY_DIR}/cacert.pem)
file(DOWNLOAD https://curl.se/ca/cacert.pem ${UT_UWP_CACERT}.part TLS_VERIFY ON STATUS status)
list(GET status 0 status)
if(status EQUAL 0)
  file(RENAME ${UT_UWP_CACERT}.part ${UT_UWP_CACERT})
elseif(NOT EXISTS ${UT_UWP_CACERT})
  message(FATAL_ERROR "Could not download https://curl.se/ca/cacert.pem")
endif()
# Only a higher version installs as an update, which keeps the downloaded content. The commit count grows with every
# change, as the Android versionCode does.
execute_process(COMMAND git rev-list --count HEAD WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
  OUTPUT_VARIABLE UT_UWP_BUILD OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
if(NOT UT_UWP_BUILD)
  set(UT_UWP_BUILD 0)
endif()
string(REGEX MATCH "^[0-9]+\\.[0-9]+" UT_UWP_VERSION ${UT_MSI_VERSION})
# A release can sit on the commit of its last release candidate and still has to install over it.
set(UT_UWP_REVISION 0)
if(UT_VERSION MATCHES "^[0-9]+\\.[0-9]+\\.[0-9]+$")
  set(UT_UWP_REVISION 1)
endif()
set(UT_UWP_VERSION ${UT_UWP_VERSION}.${UT_UWP_BUILD}.${UT_UWP_REVISION})
configure_file(AppxManifest.xml ${UT_UWP_LAYOUT}/AppxManifest.xml @ONLY)
set(dirs "")
foreach(dir ${UT_DATA_DIRS})
  list(APPEND dirs COMMAND ${CMAKE_COMMAND} -E copy_directory_if_different ${CMAKE_SOURCE_DIR}/${dir} ${UT_UWP_GAME}/${dir})
endforeach()
add_custom_target(ut_uwp ALL
  COMMAND ${CMAKE_COMMAND} -E copy_directory_if_different ${CMAKE_SOURCE_DIR}/System ${UT_UWP_GAME}/System
  COMMAND ${CMAKE_COMMAND} -E copy_directory_if_different ${CMAKE_SOURCE_DIR}/Scripts ${UT_UWP_GAME}/System
  COMMAND ${CMAKE_COMMAND} -DINI=${UT_UWP_GAME}/System/Default.ini -P ${CMAKE_SOURCE_DIR}/Tools/ReleaseIni.cmake
  COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:SDLLaunch> $<TARGET_FILE:SDL3::SDL3> $<TARGET_FILE:OpenAL::OpenAL>
          $<TARGET_FILE:unofficial::angle::libGLESv2> $<TARGET_FILE:unofficial::angle::libEGL> ${UT_UWP_CACERT} ${UT_UWP_GAME}/System
  ${dirs}
  # The 48 pixel Android icon serves every tile, the taskbar and the splash.
  COMMAND ${CMAKE_COMMAND} -E copy_if_different ${UT_UWP_LOGO} ${UT_UWP_PRI}/root/Logo.png
  COMMAND ${CMAKE_COMMAND} -E copy_if_different ${UT_UWP_LOGO} ${UT_UWP_PRI}/root/Logo.targetsize-48_altform-unplated.png
  COMMAND ${MAKEPRI_EXECUTABLE} createconfig /cf ${UT_UWP_PRI}/priconfig.xml /dq en-US /o
  COMMAND ${MAKEPRI_EXECUTABLE} new /pr ${UT_UWP_PRI}/root /cf ${UT_UWP_PRI}/priconfig.xml /mn ${UT_UWP_LAYOUT}/AppxManifest.xml /of ${UT_UWP_LAYOUT}/resources.pri /o
  COMMAND ${CMAKE_COMMAND} -E copy_directory_if_different ${UT_UWP_PRI}/root ${UT_UWP_LAYOUT}
  DEPENDS SDLLaunch
  USES_TERMINAL VERBATIM)

# The console only installs signed packages. UT_UWP_PFX is a certificate whose subject is the manifest's Publisher.
set(UT_UWP_PFX "$ENV{UT_UWP_PFX}" CACHE FILEPATH "Certificate that signs build/uwp/UT2004.appx")
if(UT_UWP_PFX)
  find_program(MAKEAPPX_EXECUTABLE makeappx HINTS ${UT_UWP_KIT} REQUIRED)
  find_program(SIGNTOOL_EXECUTABLE signtool HINTS ${UT_UWP_KIT} REQUIRED)
  # The C++ runtime package the app depends on. The console installs it from the file, next to the app.
  set(pf86 "ProgramFiles(x86)")
  find_file(UT_UWP_VCLIBS Microsoft.VCLibs.x64.14.00.appx
    PATHS "$ENV{${pf86}}/Microsoft SDKs/Windows Kits/10/ExtensionSDKs/Microsoft.VCLibs/14.0/Appx/Retail/x64" NO_DEFAULT_PATH REQUIRED)
  add_custom_target(ut_uwp_package
    COMMAND ${MAKEAPPX_EXECUTABLE} pack /o /d ${UT_UWP_LAYOUT} /p ${CMAKE_BINARY_DIR}/UT2004.appx
    COMMAND ${SIGNTOOL_EXECUTABLE} sign /fd SHA256 /f ${UT_UWP_PFX} ${CMAKE_BINARY_DIR}/UT2004.appx
    COMMAND ${CMAKE_COMMAND} -E copy_if_different ${UT_UWP_VCLIBS} ${CMAKE_BINARY_DIR}
    DEPENDS ut_uwp
    USES_TERMINAL VERBATIM)
endif()
