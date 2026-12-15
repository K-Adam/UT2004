# cmake -DINI=<Default.ini> -P SwitchIni.cmake
# The Switch renders the world at half resolution, without its two costliest screen effects.
file(READ "${INI}" text)
string(REPLACE "ResolutionScale=100" "ResolutionScale=50" text "${text}")
string(REPLACE "ContactShadows=True" "ContactShadows=False" text "${text}")
string(REPLACE "VolumetricFog=True" "VolumetricFog=False" text "${text}")
file(WRITE "${INI}" "${text}")
