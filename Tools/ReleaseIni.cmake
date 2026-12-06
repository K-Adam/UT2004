# cmake -DINI=<Default.ini> -P ReleaseIni.cmake
# A release folder has no shared Scripts folder beside it, the script packages are in System.
file(READ "${INI}" text)
string(REGEX REPLACE "Paths=\\.\\./\\.\\./Scripts/[^\n]*\n" "" text "${text}")
string(REPLACE "../../Scripts/" "../System/" text "${text}")
file(WRITE "${INI}" "${text}")
