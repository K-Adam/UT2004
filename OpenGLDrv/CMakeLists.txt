ut_module(OpenGLDrv SHARED
  SOURCES OpenGLCompiler.cpp OpenGLDrv.cpp OpenGLFog.cpp OpenGLMaterial.cpp OpenGLRenderDevice.cpp OpenGLPostProcess.cpp OpenGLRenderInterface.cpp OpenGLResource.cpp
  PCH OpenGLDrv.h OpenGLDrv.cpp
  DEPS Engine)
target_link_libraries(OpenGLDrv PRIVATE SDL3::SDL3 ${GLES_TARGET} ${SQUISH_TARGET})
if(WIN32 OR (APPLE AND NOT IOS))
  # CMake copies no runtime DLLs on its own, and SDL loads libEGL by name.
  add_custom_command(TARGET OpenGLDrv POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:SDL3::SDL3> $<TARGET_FILE:${GLES_TARGET}> $<TARGET_FILE:unofficial::angle::libEGL> ${UT_SYSTEM_DIR})
endif()
if(APPLE AND NOT IOS)
  target_compile_definitions(OpenGLDrv PRIVATE UT_ANGLE_GLES="$<TARGET_FILE_NAME:${GLES_TARGET}>" UT_ANGLE_EGL="$<TARGET_FILE_NAME:unofficial::angle::libEGL>")
endif()
