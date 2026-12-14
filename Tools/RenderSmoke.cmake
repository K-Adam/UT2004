# Renders a bot match from the spectator camera for a while and fails on a crash. The servers' tests draw nothing.
if(NOT WIN32)
  set(ENV{SDL_VIDEODRIVER} offscreen)
endif()
set(ENV{SDL_AUDIODRIVER} dummy)
set(ENV{ALSOFT_DRIVERS} null)
file(REMOVE RenderSmoke.log)
execute_process(
  COMMAND "${CLIENT}" DM-Rankin?game=XGame.xDeathMatch?SpectatorOnly=1?NumBots=8?QuickStart=true?AttractCam=true
    -INI=Smoke.ini -USERINI=SmokeUser.ini -nohomedir -multihome=127.0.0.1 -PORT=7810 -LOG=RenderSmoke.log -benchmark -seconds=60 -hidden
  TIMEOUT 300 RESULT_VARIABLE Result OUTPUT_VARIABLE Out ERROR_VARIABLE Out)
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
