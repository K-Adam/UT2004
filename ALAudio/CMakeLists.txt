ut_module(ALAudio SHARED
  SOURCES ALAudio.cpp ALAudioCapture.cpp ALAudioStream.cpp ALAudioSubsystem.cpp ALAudioVoice.cpp
  PCH ALAudioPrivate.h ALAudio.cpp
  DEPS Engine speex Opus::opus)
target_include_directories(ALAudio PRIVATE ${OPENAL_INCLUDE_DIR})
if(UT_MOBILE)
  target_link_libraries(ALAudio PRIVATE SDL3::SDL3)
endif()
if(IOS)
  target_sources(ALAudio PRIVATE Src/ALAudioIOS.mm)
  set_source_files_properties(Src/ALAudioIOS.mm PROPERTIES COMPILE_OPTIONS -fobjc-arc SKIP_PRECOMPILE_HEADERS ON)
  target_link_libraries(ALAudio PRIVATE "-framework AVFoundation")
endif()
if(UT_NO_DLOPEN AND TARGET OpenAL::OpenAL)
  target_link_libraries(ALAudio PRIVATE OpenAL::OpenAL)
endif()
if(WIN32)
  # Nothing links OpenAL, so it is not copied next to the executables on its own.
  add_custom_command(TARGET ALAudio POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:OpenAL::OpenAL> ${UT_SYSTEM_DIR})
elseif(APPLE AND NOT IOS)
  # The library file carries the full version, ALAudio looks for the major one.
  add_custom_command(TARGET ALAudio POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:OpenAL::OpenAL> ${UT_SYSTEM_DIR}/libopenal.1.dylib)
endif()
