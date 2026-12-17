/*=============================================================================
	SDLLaunchPrivate.h: Unreal launcher for Linux.
	Copyright 1999-2002 Epic Games, Inc. All Rights Reserved.

Revision history:
	* Created by Daniel Vogel (based on XLaunch).
=============================================================================*/

#ifdef _WIN32
#pragma pack(push,8)
#include <windows.h>
#pragma pack(pop)
#endif
#include <stdio.h>
#include <stdlib.h>
#include <errno.h>
#include <sys/stat.h>

#include <fcntl.h>
#include "Engine.h"
#include "UnRender.h"

int RunEngine( const TCHAR* CmdLine );

#if UT_MOBILE
// SDLLaunchMobile.cpp
void InitSplash(const TCHAR *filename);
#endif
#ifdef __ANDROID__
// SDLLaunchAndroid.cpp
bool AndroidFail(const char* Fmt, const char* Arg);
bool ExtractAssets(const char* Root);
bool InstallContent(const char* Root);
void StartServerService(const TCHAR* Cmd);
#elif __EMSCRIPTEN__
// SDLLaunchWeb.cpp
extern FOutputDevice* GWebLogHook;
#elif __SWITCH__
// SDLLaunchSwitch.cpp
extern FOutputDevice* GSwitchLogHook;
// Nothing passes arguments to a homebrew app, so they can sit in System/CommandLine.txt.
void LoadCommandLineFile( TCHAR* CmdLine, INT MaxLen );
bool StartedAsApplication();
int RunEngineWithLargeStack( const TCHAR* CmdLine );
// A dedicated server has the screen to itself. True when the player stops it.
bool PumpServerScreen();
void RememberProgram( const char* Argv0 );
void RelaunchAsServer( const TCHAR* Cmd );
#endif

/*-----------------------------------------------------------------------------
	The End.
-----------------------------------------------------------------------------*/
