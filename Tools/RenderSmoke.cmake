# Renders a bot match from the spectator camera for a while and fails on a crash. The servers' tests draw nothing.
# Elsewhere ANGLE is the EGL, which has no GL under SDL's offscreen driver.
if(CMAKE_HOST_LINUX)
  set(ENV{SDL_VIDEODRIVER} offscreen)
endif()
set(ENV{SDL_AUDIODRIVER} dummy)
set(ENV{ALSOFT_DRIVERS} null)
file(REMOVE RenderSmoke.log)
# Runners without a GPU draw a few frames a second, and a benchmark runs 30 fixed steps each.
set(Command "${CLIENT}" DM-Rankin?game=XGame.xDeathMatch?SpectatorOnly=1?NumBots=8?QuickStart=true?AttractCam=true
  -INI=Smoke.ini -USERINI=SmokeUser.ini -nohomedir -multihome=127.0.0.1 -PORT=7810 -LOG=RenderSmoke.log -benchmark -seconds=3 -hidden)
# A hung client aborts instead of being killed, so its log keeps the stack it hung in.
if(NOT CMAKE_HOST_WIN32)
  find_program(Timeout NAMES timeout gtimeout)
endif()
if(Timeout)
  list(PREPEND Command "${Timeout}" -k 30 -s ABRT 240)
endif()
execute_process(COMMAND ${Command} TIMEOUT 300 RESULT_VARIABLE Result OUTPUT_VARIABLE Out ERROR_VARIABLE Out)
set(Log "")
if(EXISTS RenderSmoke.log)
  file(READ RenderSmoke.log Log)
endif()
if(NOT Result EQUAL 0 OR Log MATCHES "Critical:")
  message(FATAL_ERROR "The client exited with ${Result}:\n${Log}\n${Out}")
endif()
if(NOT Log MATCHES "Bringing Level DM-Rankin")
  message(FATAL_ERROR "The client did not start the level:\n${Log}")
endif()
