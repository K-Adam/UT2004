/*=============================================================================
	SDLLaunch.cpp: Game launcher.
	Copyright 2002 Epic Games, Inc. All Rights Reserved.

Revision history:
	* Created by Ryan C. Gordon, based on ut2003's win32 Launch.cpp.
=============================================================================*/

#include <time.h>  // dodging a macro clash with Unix C runtime headers...

#if !__EMSCRIPTEN__
#include "SDLLaunchContent.h"
#include "HttpTransfer.h"
#endif
#if !_WIN32 && !__SWITCH__ && !__EMSCRIPTEN__ && !__ANDROID__
#include <signal.h>
#define UT_SETUP_SIGNALS 1
#endif
#include "SDLLaunchPrivate.h"

#if __STATIC_LINK
#include "SDLDrv.h"
#include "OpenGLDrv.h"
#include "ALAudio.h"
#include "StaticLink.h"
extern "C" BYTE GLoadedSDLDrv, GLoadedOpenGLDrv, GLoadedALAudio;

#endif


/*-----------------------------------------------------------------------------
	Global variables.
-----------------------------------------------------------------------------*/

// General.
#ifdef _WIN32
extern "C" {HINSTANCE hInstance;}
#endif
extern "C" {TCHAR GPackage[64]=TEXT("SDLLaunch");}

// Memory allocator.
#ifdef UT_DEBUG
	#include "FMallocDebug.h"
	FMallocDebug Malloc;
#else
	#include "FMallocAnsi.h"
	FMallocAnsi Malloc;
#endif

// Log file.
#include "FOutputDeviceFile.h"
FOutputDeviceFile Log;

// Error handler.
#include "FOutputDeviceAnsiError.h"
FOutputDeviceAnsiError Error;

// Feedback.
#include "FFeedbackContextAnsi.h"

// File manager.
#include "FFileManagerStd.h"
FFileManagerStd FileManager;

// Config.
#include "FConfigCacheIni.h"

/*-----------------------------------------------------------------------------
	mainline
-----------------------------------------------------------------------------*/

// SDL3.dll uses default packing, the engine builds with /Zp4.
#pragma pack(push,8)
#include <SDL3/SDL.h>
#pragma pack(pop)
#if __EMSCRIPTEN__
#include <emscripten.h>
#endif

// The base class asks on stdin, which the game has none of.
class FFeedbackContextSDL : public FFeedbackContextAnsi
{
public:
	UBOOL YesNof( const TCHAR* Fmt, ... )
	{
		TCHAR TempStr[4096];
		GET_VARARGS( TempStr, ARRAY_COUNT(TempStr), Fmt, Fmt );
		// A server hosted from the launcher has nobody to answer, the base class says yes there too.
		if( !GIsClient )
			return 1;
#if __EMSCRIPTEN__
		return EM_ASM_INT( { return confirm(UTF8ToString($0)) ? 1 : 0; }, appToAnsi(TempStr) );
#else
		enum { No, Yes };
		// Both keys answer No, a player in the middle of a match is pressing keys.
		static const SDL_MessageBoxButtonData Buttons[] = {
			{ SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT | SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT, No, "No" },
			{ 0, Yes, "Yes" },
		};
		const SDL_MessageBoxData Box = { SDL_MESSAGEBOX_WARNING, SDL_GetKeyboardFocus(), "UT2004", appToAnsi(TempStr), SDL_arraysize(Buttons), Buttons, NULL };
		int Choice = No;
		return SDL_ShowMessageBox( &Box, &Choice ) && Choice==Yes;
#endif
	}
};
FFeedbackContextSDL Warn;

#if UT_MOBILE
static void ExitSplash(void) {}
#elif __EMSCRIPTEN__
// The page shows the logo over the canvas, a 2D context would keep SDLDrv from getting WebGL on it.
static void InitSplash(const TCHAR *filename)
{
	TArray<BYTE> Data;
	if (appLoadFileToArray(Data, filename))
		EM_ASM( Module.showSplash(HEAPU8.subarray($0, $0 + $1)), Data.GetData(), Data.Num() );
}
static void ExitSplash(void) { EM_ASM( Module.hideSplash() ); }
#elif UT_UWP
// A packaged app has a single window, which SDLDrv needs for the game.
static void InitSplash(const TCHAR *filename) {}
static void ExitSplash(void) {}
#else
static SDL_Window* SplashWindow = NULL;

static void InitSplash(const TCHAR *filename)
{
    if (filename == NULL)
        return;

#ifdef __APPLE__
    // Metal leaves the GL contexts alone. After the software surface is destroyed, the game window's next swap crashes.
    SDL_SetHint(SDL_HINT_FRAMEBUFFER_ACCELERATION, "metal");
#else
    // A GL backed surface would make its context current and take that away from SDLDrv's.
    SDL_SetHint(SDL_HINT_FRAMEBUFFER_ACCELERATION, "0");
#endif
    if (!SDL_Init(SDL_INIT_VIDEO))
        return;

    SDL_Surface *image = SDL_LoadSurface(appToUtf8(filename).GetTypedData());
    if (image == NULL)
        return;

    SplashWindow = SDL_CreateWindow("", image->w, image->h, SDL_WINDOW_BORDERLESS);
    SDL_Surface *screen = SplashWindow ? SDL_GetWindowSurface(SplashWindow) : NULL;
    if (screen != NULL)
    {
        SDL_BlitSurface(image, NULL, screen, NULL);
        SDL_UpdateWindowSurface(SplashWindow);
    }

    SDL_DestroySurface(image);
}


static void ExitSplash(void)
{
    if (SplashWindow == NULL)
        return;
    SDL_DestroyWindow(SplashWindow);
    SplashWindow = NULL;
    SDL_QuitSubSystem(SDL_INIT_VIDEO);
}
#endif

#if __SWITCH__
static void InitServerTray(void) {}
static void PumpServerTray(void)
{
    if (PumpServerScreen())
        appRequestExit(0);
}
static void ExitServerTray(void)
{
    CloseSetupScreen();
}
#elif UT_SANDBOXED
static void InitServerTray(void) {}
static void PumpServerTray(void) {}
static void ExitServerTray(void) {}
#else
// A dedicated server has no window, the tray icon is where it can be seen and stopped.
static SDL_AtomicInt TrayShowLog, TrayStop;

// The menu entries only raise a flag, the engine is not safe to touch from a tray thread.
static void SDLCALL RaiseTrayFlag(void* Flag, SDL_TrayEntry*)
{
    SDL_SetAtomicInt((SDL_AtomicInt*)Flag, 1);
}

static SDL_Tray* CreateServerTray(void)
{
    if (!SDL_Init(SDL_INIT_VIDEO))
        return NULL;
    // SDL keeps the display awake for games, a server in the tray has no reason to.
    SDL_EnableScreenSaver();
    SDL_Surface *icon = SDL_LoadBMP("../Help/Unreal.bmp");
    if (icon != NULL)
        SDL_SetSurfaceColorKey(icon, true, SDL_MapSurfaceRGB(icon, 255, 0, 255));
    SDL_Tray *tray = SDL_CreateTray(icon, "UT2004 Server");
    SDL_DestroySurface(icon);
    if (tray == NULL)
        return NULL;
    SDL_TrayMenu *menu = SDL_CreateTrayMenu(tray);
    SDL_SetTrayEntryCallback(SDL_InsertTrayEntryAt(menu, -1, "Show log", SDL_TRAYENTRY_BUTTON), RaiseTrayFlag, &TrayShowLog);
    SDL_SetTrayEntryCallback(SDL_InsertTrayEntryAt(menu, -1, "Stop server", SDL_TRAYENTRY_BUTTON), RaiseTrayFlag, &TrayStop);
    return tray;
}

// SDL runs the tray callbacks while it pumps events, the events themselves are of no use here.
static void PumpTrayEvents(void)
{
    SDL_Event event;
    while (SDL_PollEvent(&event)) {}
}

#ifdef __APPLE__
// Cocoa only runs on the main thread, so the engine's loop pumps the tray.
static SDL_Tray* ServerTray = NULL;

static void InitServerTray(void)
{
    ServerTray = CreateServerTray();
}
#else
// It lives on its own thread, because Windows blocks the thread that pumps the tray for as long as its menu is open.
static SDL_Thread* TrayThread = NULL;
static SDL_AtomicInt TrayQuit;

static int SDLCALL RunServerTray(void*)
{
    SDL_Tray *tray = CreateServerTray();
    if (tray == NULL)
        return 0;
    while (!SDL_GetAtomicInt(&TrayQuit))
    {
        PumpTrayEvents();
        SDL_Delay(50);
    }
    SDL_DestroyTray(tray);
    return 0;
}

static void InitServerTray(void)
{
    TrayThread = SDL_CreateThread(RunServerTray, "ServerTray", NULL);
}
#endif

static void PumpServerTray(void)
{
#ifdef __APPLE__
    PumpTrayEvents();
#endif
    if (SDL_CompareAndSwapAtomicInt(&TrayShowLog, 1, 0))
    {
        // The file writer holds back up to 4 KB, which can be the whole log of a quiet server.
        Log.Flush();
#ifdef _WIN32
        FString Path = Log.Filename;
#else
        FString Path = Log.Filename[0] == '/' ? FString(Log.Filename) : FString(GFileManager->CalcHomeDir()) + FString(Log.Filename);
#endif
        // A plain path, which SDL_OpenURL would not take on macOS.
        appLaunchURL(*Path, TEXT(""));
    }
    if (SDL_GetAtomicInt(&TrayStop))
        appRequestExit(0);
}

static void ExitServerTray(void)
{
#ifdef __APPLE__
    SDL_DestroyTray(ServerTray);
#else
    SDL_SetAtomicInt(&TrayQuit, 1);
    SDL_WaitThread(TrayThread, NULL);
#endif
}
#endif

#if !UT_SANDBOXED || UT_ASSETS_DOWNLOAD
// Beside the settings, so it is the game folder unless that one is read-only. The default paths look there.
static TArray<ANSICHAR> DownloadRoot(void)
{
    FString Folder = GFileManager->CalcHomeDir();
    INT End = Folder.Len() - 1;
    while (End > 0 && Folder[End - 1] != '/' && Folder[End - 1] != '\\')
        End--;
    return appToUtf8(*Folder.Left(Max(End - 1, 0)));
}

// Downloads the full game, or unpacks the zip or ISO at Archive.
static void InstallGame(const FString& Archive)
{
    TArray<ANSICHAR> Root = DownloadRoot();
    TArray<ANSICHAR> Src = appToUtf8(*Archive);
    FInstall I = {};
    I.Root = Root.GetTypedData();
    I.Src = Src.GetTypedData();
    bool Ok;
    if (!Archive.Len())
        Ok = InstallFull(I, appToUtf8(*(FString(appBaseDir()) + TEXT("StockPackages.ini"))).GetTypedData());
    else
    {
        I.Verb = "Unpacking the game content";
        // Part of the content would pass ContentFound, so a cut short unpack takes its files out again.
        std::vector<std::string> Created;
        CreatedFiles = &Created;
        Ok = UnpackFile(I) && I.FoundContent();
        CreatedFiles = NULL;
        if (!Ok)
            for (const std::string& File : Created)
                SDL_RemovePath(File.c_str());
    }
    CloseSetupScreen();
    if (!TakeCancel() && !Ok && !SetupQuit)
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "UT2004", I.Err, NULL);
}

static bool ContentFound(void)
{
#if UT_ASSETS_DOWNLOAD
    // The download is deleted once unpacked, so one that is still there was cut short.
    TArray<ANSICHAR> Root = DownloadRoot();
    if (InstallUnfinished(Root.GetTypedData(), AssetsDownload))
        return false;
#endif
    for (INT i = 0; i < GSys->Paths.Num(); i++)
        if (GSys->Paths(i).Right(4) == TEXT(".ut2") && GFileManager->FindFiles(*GSys->Paths(i), 1, 0).Num())
            return true;
    return false;
}
#endif

#if UT_ASSETS_DOWNLOAD
static void InstallAssets(void)
{
    TArray<ANSICHAR> Root = DownloadRoot();
    FInstall I = {};
    I.Root = Root.GetTypedData();
    bool Ok = InstallDownload(I, AssetsDownload);
    CloseSetupScreen();
    if (!TakeCancel() && !Ok && !SetupQuit)
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "UT2004", I.Err, NULL);
}

enum EContentChoice { CONTENT_Quit, CONTENT_Assets, CONTENT_Full };

#if __SWITCH__
// The Switch has no folder dialog, so a UT2004 install gets copied onto the SD card instead.
static EContentChoice AskContent(void)
{
    static const char* Lines[] = {
        "The game content was not found.",
        "",
        "A  Ten maps (1 GB download)",
        "X  Full game from the Internet Archive (about 5 GB)",
        "B  Quit",
        "",
        "A stopped download resumes on the next start.",
        "Or copy the content folders of UT2004 to switch/ut2004.",
    };
    SDL_GamepadButtonLabel Choice = AskSetup(Lines, SDL_arraysize(Lines));
    return Choice == SDL_GAMEPAD_BUTTON_LABEL_A ? CONTENT_Assets : Choice == SDL_GAMEPAD_BUTTON_LABEL_X ? CONTENT_Full : CONTENT_Quit;
}
#else
// A packaged app can't read a folder outside its own, so there is nothing to browse to.
static EContentChoice AskContent(void)
{
    static const SDL_MessageBoxButtonData Buttons[] = {
        { SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT, CONTENT_Quit, "Quit" },
        { 0, CONTENT_Full, "Full game (~5 GB)" },
        { SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT, CONTENT_Assets, "Ten maps" },
    };
    static const SDL_MessageBoxData Box = { SDL_MESSAGEBOX_INFORMATION, NULL, "UT2004",
        "The game content was not found.\n\n"
        "Download ten maps (1 GB), or the full game from the Internet Archive (about 5 GB, needs up to 12 GB of free space). "
        "A stopped download resumes on the next start."
#if UT_IOS
        " Or copy the content folders of an install, such as Maps and Textures, into UT2004 in the Files app."
#endif
        , SDL_arraysize(Buttons), Buttons, NULL };
    int Choice = CONTENT_Quit;
    return SDL_ShowMessageBox(&Box, &Choice) ? (EContentChoice)Choice : CONTENT_Quit;
}
#endif

static bool FindContent(void)
{
    bool Found = ContentFound();
    while (!Found && !SetupQuit)
    {
        EContentChoice Choice = AskContent();
        if (Choice == CONTENT_Quit)
            break;
        if (Choice == CONTENT_Full)
            InstallGame(FString());
        else
            InstallAssets();
        Found = ContentFound();
    }
    CloseSetupScreen();
#if UT_IOS
    ExcludeContentFromBackup();
#endif
    return Found;
}
#elif UT_SANDBOXED
// Android asks for the content before the engine starts, and the page brings its own.
static bool FindContent(void) { return true; }
#else
// SDL may answer on another thread, so the result crosses over without the engine's allocator.
struct FPick
{
    char Path[1024];
    bool Failed;
    SDL_AtomicInt Done;
};

static void SDLCALL Picked(void* UserData, const char* const* List, int)
{
    FPick* Pick = (FPick*)UserData;
    // SDL keeps its error text per thread, so it is taken here.
    Pick->Failed = List == NULL;
    SDL_strlcpy(Pick->Path, Pick->Failed ? SDL_GetError() : List[0] ? List[0] : "", sizeof(Pick->Path));
    SDL_SetAtomicInt(&Pick->Done, 1);
}

// Returns the picked folder or archive, empty when the player backs out or the system has no such dialog.
static FString BrowseContent(bool Archive)
{
    static const SDL_DialogFileFilter Filter = { "Zip or ISO of UT2004", "zip;iso" };
    FPick Pick = {};
    if (Archive)
        SDL_ShowOpenFileDialog(Picked, &Pick, NULL, &Filter, 1, NULL, false);
    else
        SDL_ShowOpenFolderDialog(Picked, &Pick, NULL, NULL, false);
    while (!SDL_GetAtomicInt(&Pick.Done))
    {
        SDL_PumpEvents();
        SDL_Delay(10);
    }
    if (Pick.Failed)
    {
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "UT2004 could not ask for the content", Pick.Path, NULL);
        return TEXT("");
    }
    return appFromUtf8(Pick.Path);
}

// The engine joins the base directory and each path in 256 character buffers.
static bool ContentFolderFits(const FString& Folder)
{
    if (appStrlen(appBaseDir()) + Folder.Len() + 24 <= 255)
        return true;
    FString Message = FString::Printf(TEXT("The path of this folder is too long for the game:\n%s"), *Folder);
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_WARNING, "UT2004", appToUtf8(*Message).GetTypedData(), NULL);
    return false;
}

// The build ships without the game content, so the player downloads it or points at a retail install, which is used in place.
// Returns false when the player gives up.
static bool FindContent(void)
{
    if (ContentFound())
        return true;

    static const TCHAR* Wildcards[] = { TEXT("Maps/*.ut2"), TEXT("Textures/*.utx"), TEXT("Sounds/*.uax"), TEXT("Music/*.umx"), TEXT("StaticMeshes/*.usx"), TEXT("Animations/*.ukx") };
    // Without video there is no dialog to ask with, and the engine reports that failure itself.
    if (!SDL_Init(SDL_INIT_VIDEO))
        return true;
    enum { Quit, Download, Browse, Archive };
    static const SDL_MessageBoxButtonData Buttons[] = {
        { SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT, Quit, "Quit" },
        { 0, Browse, "Folder..." },
        { 0, Archive, "Archive..." },
        { SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT, Download, "Full game (~5 GB)" },
    };
    static const SDL_MessageBoxData Box = { SDL_MESSAGEBOX_INFORMATION, NULL, "UT2004",
        "The game content was not found.\n\n"
        "Download the full game from the Internet Archive (about 5 GB, needs up to 12 GB of free space), "
        "pick the folder of a UT2004 install, the one that holds Maps and Textures, "
        "or pick a zip of such a folder or an ISO of the game disc.",
        SDL_arraysize(Buttons), Buttons, NULL };
    bool Found = false;
    while (!Found && !SetupQuit)
    {
        int Choice = Quit;
        if (!SDL_ShowMessageBox(&Box, &Choice) || Choice == Quit)
            break;
        if (Choice == Download)
            InstallGame(FString());
        else if (Choice == Archive)
        {
            FString Path = BrowseContent(true);
            if (Path.Len())
                InstallGame(Path);
        }
        if (Choice != Browse)
        {
            Found = ContentFound();
            continue;
        }
        FString Folder = BrowseContent(false);
        if (!Folder.Len() || !ContentFolderFits(Folder) || !GFileManager->FindFiles(*(Folder * Wildcards[0]), 1, 0).Num())
            continue;
        for (const TCHAR* Wildcard : Wildcards)
            new(GSys->Paths) FString(Folder * Wildcard);
        new(GSys->MusicPath) FString(Folder * TEXT("Music"));
        GSys->SaveConfig();
        Found = true;
    }
    SDL_QuitSubSystem(SDL_INIT_VIDEO);
    return Found;
}
#endif


#if __EMSCRIPTEN__
#include <unistd.h>
// Emscripten/content.js
extern "C" int ut_next_frame( int Network );
extern "C" void ut_exit(const char* ServerCmd);
extern "C" void ut_error(const char* Message, const char* ReportUrl, const char* ReportLog);
extern "C" void ut_place(const char* Map, const char* Host, int Port, const char* WebRtc, int Hosting);

// Tells the page when the player gets to a local map, a server or back to the menu, so its address can link there
// and closing the tab during a match asks first.
// The engine has no notification that comes after a level change, so this looks once a frame.
static void ReportPlace( UEngine* Engine )
{
	UGameEngine* Game = Cast<UGameEngine>( Engine );
	// The link of a server that is being joined stays in the address.
	if( !Game || Game->GPendingLevel )
		return;

	// LastURL would not do, it keeps the last game after a return to the menu.
	const TCHAR *Map = TEXT(""), *Host = TEXT(""), *WebRtc = TEXT("");
	INT Port = 0;
	UBOOL Hosting = 0;
	ULevel* Level = Game->GLevel;
	if( Level && Level!=Game->GEntry )
	{
		BYTE NetMode = Level->GetLevelInfo()->NetMode;
		Hosting = NetMode==NM_ListenServer;
		if( NetMode==NM_Standalone )
			Map = *Level->URL.Map;
		else if( NetMode==NM_Client && Level->NetDriver )
		{
			// A demo plays as a client too, without a connection.
			Host = *Level->URL.Host;
			Port = Level->URL.Port;
			WebRtc = Level->URL.GetOption( TEXT("WebRTC="), TEXT("") );
		}
	}

	// The first report also goes out for the menu, which is where a join from the page's address ends when it fails.
	// Hosts the web master lists at one address differ in their WebRTC details alone.
	static FString LastMap, LastHost, LastWebRtc;
	static INT LastPort = -1;
	static UBOOL LastHosting = 0;
	if( LastMap==Map && LastHost==Host && LastPort==Port && LastWebRtc==WebRtc && LastHosting==Hosting )
		return;
	LastMap = Map;
	LastHost = Host;
	LastPort = Port;
	LastWebRtc = WebRtc;
	LastHosting = Hosting;
	ut_place( appToUtf8(Map).GetTypedData(), appToUtf8(Host).GetTypedData(), Port, appToUtf8(WebRtc).GetTypedData(), Hosting );
}
#else
// Blocks until the web master took the crash report or ten seconds passed.
static bool PostReport(const char* Url, const char* Text)
{
	FHttpRequest Request;
	Request.Url = Url;
	Request.Body = Text;
	Request.ContentType = "text/plain";
	// The player waits on this with the game already gone.
	Request.ConnectTimeout = 5;
	Request.Timeout = 10;
	Request.Receive = [](const char*, size_t) { return true; };
	// A redirect or an error page is not a stored report.
	return FHttpTransfer(Request).Run();
}
#endif

#include "CrashReport.h"

#if UT_UWP
// SDLLaunchUwp.cpp holds the WinRT entry point.
extern "C" int SDL_main(int argc, char **argv);
#define main SDL_main
#endif

#if UT_MOBILE
#pragma pack(push,8)
#include <SDL3/SDL_main.h>
#pragma pack(pop)
#include <unistd.h>
#endif


//
// Unreal's main message loop.  All windows in Unreal receive messages
// somewhere below this function on the stack.
//

class CMainLoop
{
public:
	inline CMainLoop( UEngine* InEngine, UBOOL InIncludeMessaging = true );
	inline ~CMainLoop(void) noexcept(false);

	inline void	RunLoop(void);
	inline bool	Finished(void) const	{return !GIsRunning || GIsRequestingExit;}

private:
	UEngine *		Engine;
	UBOOL			IncludeMessaging;

	DOUBLE			OldTime;
	DOUBLE			SecondStartTime;
	INT				TickCount;
	DWORD			LastFrameCycles;

	// Benchmarking.
	INT				BMFrames;
	INT				BMDiscardedFrames;
	INT				BMMaxFrames;
	FLOAT			BMSeconds;
	TArray<FString> BMStrings;
	TArray<FLOAT>	BMFrameTimes;

	// Movie recording.
	UBOOL			RecordingMovie;

};

inline CMainLoop::CMainLoop( UEngine* InEngine, UBOOL InIncludeMessaging )
:	Engine(InEngine), IncludeMessaging(InIncludeMessaging)
{
	guard(MainLoopCtor);
	check(Engine);

	// Loop while running.
	GIsRunning			= 1;
	OldTime				= appSeconds();
	SecondStartTime		= OldTime;
	TickCount			= 0;

	// Benchmarking.
	BMFrames			= 0;
	BMDiscardedFrames	= 10;
	BMSeconds			= 0.0f;
	
	BMMaxFrames			= 0; // gam
	Parse(appCmdLine(),TEXT("SECONDS="),BMMaxFrames);
	// The description row and the first measured frame need room even without -seconds.
	BMMaxFrames			= Max( BMMaxFrames*30, BMDiscardedFrames+2 );

	for( INT i=0; i<(BMMaxFrames-BMDiscardedFrames+1); i++ )
		new(BMStrings) FString(TEXT(""));
	BMFrameTimes.Add(BMMaxFrames-BMDiscardedFrames+1);

	LastFrameCycles		= appCycles();

	// Seed random number generator with constant seed for benchmarking.
	if( GIsBenchmarking )
		appRandInit( 0 );

	// Movie recording.
	RecordingMovie	= ParseParam(appCmdLine(),TEXT("RECORDMOVIE"));
		
	unguard;
}

inline void	CMainLoop::RunLoop(void)
{
	// Ever really needed ? - Erik
	if( Finished() ) 
		return;

	// Clear stats (will also update old stats).
	GStats.Clear();

    if( GIsBenchmarking )
	{
		if( BMFrames == BMDiscardedFrames )
			BMSeconds = 0.0f;
		else if( BMFrames > BMMaxFrames )
			appRequestExit(0);
	}

	// Update the world.
	DOUBLE NewTime   = appSeconds();
	FLOAT  DeltaTime = NewTime - OldTime;

	guard(UpdateWorld);
	if( GUseFixedTimeStep )
	{
		GDeltaTime = GFixedTimeStep;
		GCurrentTime += GFixedTimeStep;
		if( BMFrames < BMMaxFrames )
			BMSeconds += DeltaTime;
		BMFrames++;
	}
	else
	{
		GCurrentTime = NewTime;
		GDeltaTime = DeltaTime;
		// A host this slow stalls its players too, so their logs can be matched with this.
		UGameEngine* GameEngine = Cast<UGameEngine>( Engine );
		if( DeltaTime > 0.5f && GameEngine && GameEngine->GLevel && GameEngine->GLevel->NetDriver )
			debugf( TEXT("Long frame: %.1f seconds"), DeltaTime );
	}

	//Update.
	if( GDeltaTime < 0.f )
		GDeltaTime = 1 / 20.f;
	Engine->Tick( GDeltaTime );
	// sjs --- engine::tick may load a new map and cause the timing to be reset (this is a good thing)
	if( appSeconds() < NewTime )
           SecondStartTime = NewTime = GCurrentTime = appSeconds();
	// --- sjs

	TickCount++;
	OldTime = NewTime;

	if( OldTime > SecondStartTime + 1 )
	{
		if( GUseFixedTimeStep )
			Engine->CurrentTickRate = 1 / GFixedTimeStep;
		else
			Engine->CurrentTickRate = (FLOAT)TickCount / (OldTime - SecondStartTime);
		SecondStartTime = OldTime;
		TickCount = 0;
	}
	unguard;

	// Enforce optional maximum tick rate.
	guard(EnforceTickRate);
#if __EMSCRIPTEN__
	ReportPlace( Engine );
	// The browser shows the frame and runs its events only while the game waits for the next one.
	// It also tells when the page's Stop server button was pressed.
	UGameEngine* GameEngine = Cast<UGameEngine>( Engine );
	if( ut_next_frame( GameEngine && (GameEngine->GPendingLevel || (GameEngine->GLevel && GameEngine->GLevel->NetDriver)) ) )
		appRequestExit( 0 );
#else
	if( !GUseFixedTimeStep && IncludeMessaging )
	{		
		FLOAT MaxTickRate = Engine->GetMaxTickRate();
		// Nobody sees a minimized or covered window, so it does not need more frames than the game needs ticks.
		SDL_Window* Window = SDL_GL_GetCurrentWindow();
		if( Window && (SDL_GetWindowFlags( Window ) & (SDL_WINDOW_MINIMIZED | SDL_WINDOW_OCCLUDED)) )
			MaxTickRate = MaxTickRate > 0.f ? Min( MaxTickRate, 30.f ) : 30.f;
		if( MaxTickRate>0.0 )
		{
			// Sleep alone wakes up to a millisecond late.
			DOUBLE Delta = 1.0 / MaxTickRate - (appSeconds() - OldTime);
			if( Delta > 0.0 )
				SDL_DelayPrecise( (Uint64)(Delta * 1000000000.0) );
		}
	}
#endif
	unguard;

	if( IncludeMessaging && Engine->Client )
	{
		// Handle all incoming messages.
		guard(MessagePump);
		Engine->Client->Viewports(0)->UpdateInput(0, 0);
		unguard;
	}
	else if( !Engine->Client )
		PumpServerTray();

	if( RecordingMovie && Engine->Client )
		Engine->Client->Viewports(0)->Exec(TEXT("shot"));

	GStats.DWORDStats( GEngineStats.STATS_Frame_TotalCycles ) = appCycles() - LastFrameCycles;
	GStats.DWORDStats( GEngineStats.STATS_Game_ScriptCycles ) = GScriptCycles;
	GScriptCycles	= 0;
	LastFrameCycles = appCycles();

	if( GIsBenchmarking )
	{
		if( BMFrames == 1 )
		{
			// Get descriptions.
			GStats.UpdateString( BMStrings(0), 1 );
			BMFrameTimes(0) = 0.f;
		}
		else
		{
			// Get frame stats. (Index already implies the +1 for descriptions)
			INT BMStringsIndex = Clamp( BMFrames - BMDiscardedFrames, 2, BMMaxFrames - BMDiscardedFrames );
			GStats.UpdateString( BMStrings(BMStringsIndex - 1), 0 );
			BMFrameTimes( BMStringsIndex - 1 ) = GStats.DWORDStats( GEngineStats.STATS_Frame_TotalCycles ) * GSecondsPerCycle * 1000.f;
		}
	}
}

inline CMainLoop::~CMainLoop(void) noexcept(false)
{
	guard(CMainLoopDtor);

	GIsRunning = 0;
	if( GIsBenchmarking )
	{
		INT Frames		= BMMaxFrames - BMDiscardedFrames; 
		UBOOL LogLowFPS = ParseParam(appCmdLine(),TEXT("ONLYLOGLOWFPS"));
		FLOAT LowFPS	= 100.f; // in ms

		// Level.
		FString LevelName = Engine->Client->Viewports(0)->Actor->GetViewTarget()->XLevel->GetPathName();
		LevelName = LevelName.LeftChop( 8 );

		// Get time & date.
		INT Year, Month, DayOfWeek, Day, Hour, Minutes, Sec, MSec;
		appSystemTime( Year, Month, DayOfWeek, Day, Hour, Minutes, Sec, MSec );
		FString DateTime = FString::Printf(TEXT("%i-%02i-%02i-%02i-%02i-%02i"),Year,Month,Day,Hour,Minutes,Sec);

		// Machine Details.
		FString MachineString = FString::Printf(TEXT("%s\r\n%s\r\n%s\r\n%s\r\n\r\n%s\r\n\r\n"),GBuildLabel,GMachineOS,GMachineCPU,GMachineVideo,appCmdLine());
		FString OutputString = MachineString;
		FString LowFPSString = TEXT("");

		// Count how many frames take more than LowFPS ms.
		if( LogLowFPS )
		{
			INT Count = 0;
			for( INT i=1; i<Frames; i++ )	
				if( BMFrameTimes(i) > LowFPS )
					Count++;
			
			LowFPSString = FString::Printf(TEXT("High frametimes: %i / %i == %f percent \r\n\r\n"), Count, Frames, 100.f * FLOAT(Count) / Frames ); 
			OutputString += LowFPSString;
		}

		// Determine min/ max framerate and score.
		FLOAT	MinFPS = 1000.f,
				MaxFPS = 0.f,
				AvgFPS = Frames / BMSeconds,
				Score  = 0.f;

		// Check for FRAMETIMECAP command line option.
		FLOAT FPSCap = 0;
		Parse(appCmdLine(),TEXT("MAXFPS="),FPSCap);
		if( FPSCap <= 0 )
			FPSCap = 80;
		FLOAT FrameTimeCap = 1000.f / FPSCap;

		for( INT i=1; i<Frames; i++ )
		{
			// Calculate min/max.
			FLOAT FPS = 1000.f / BMFrameTimes(i);
			MinFPS = Min( MinFPS, FPS );
			MaxFPS = Max( MaxFPS, FPS );

			// Calculate score.
			Score += Max( BMFrameTimes(i), FrameTimeCap ) ;
		}

		Score = Frames / Score * 1000.f;

		// Output detailed results to a file.
		INT LastRand = appRand();
		for( INT i=0; i<Frames; i++ )
		{
			if( LogLowFPS && i!=0 )
			{
				if( BMFrameTimes(i) > LowFPS )
					OutputString += BMStrings(i);
			}
			else
				OutputString += BMStrings(i);
		}
		TCHAR File[1024];
		appSprintf( File, TEXT("..\\Benchmark\\CSVs\\stats-%s.csv"), *DateTime );
		appSaveStringToFile( OutputString, File );

		// Output average framerate.
		OutputString = TEXT("");
		appLoadFileToString( OutputString, TEXT("..\\Benchmark\\benchmark.log") );
		OutputString += FString::Printf(TEXT("%f / %f / %f fps -- Score = %f        rand[%i]\r\n"), MinFPS, AvgFPS, MaxFPS, Score, LastRand );
		appSaveStringToFile( OutputString, TEXT("..\\Benchmark\\benchmark.log") );
		OutputString = MachineString;
		if( LogLowFPS )
			OutputString += LowFPSString;
		OutputString += FString::Printf(TEXT("%f / %f / %f fps         rand[%i]\r\nScore = %f\r\n"), MinFPS, AvgFPS, MaxFPS, LastRand, Score );
		appSaveStringToFile( OutputString, *FString::Printf(TEXT("..\\Benchmark\\Results\\avgfps-%s.log"), *DateTime ) );
	
		// Output low framerate stats.
		OutputString = TEXT("");
		appLoadFileToString( OutputString, TEXT("..\\Benchmark\\lowframerate.log") );
		OutputString += FString::Printf(TEXT("%s\r\n%f / %f / %f fps\r\nScore = %f\r\n%s\r\n"), *LevelName, MinFPS, AvgFPS, MaxFPS, Score, *LowFPSString );
		appSaveStringToFile( OutputString, TEXT("..\\Benchmark\\lowframerate.log") );

		GLog->Flush();
		GFileManager->Copy( *FString::Printf(TEXT("..\\Benchmark\\Logs\\ut2004-%s.log"),*DateTime), TEXT("ut2004.log") );
	}

	unguard;
}

static void MainLoop( UEngine* Engine )
{
	guard(MainLoop);
	check(Engine);

	CMainLoop* theLoop = new CMainLoop(Engine);
	while (!theLoop->Finished()) 
	{
		theLoop->RunLoop();
	}
	
	delete theLoop;

	unguard;
}



static UEngine* InitEngine()
{
	guard(InitEngine);
	DOUBLE LoadTime = appSeconds();

	// Set exec hook.
	GExec = NULL;

	// First-run menu.
	INT FirstRun=0;
	GConfig->GetInt( TEXT("FirstRun"), TEXT("FirstRun"), FirstRun );

	// Older inis and the retail menu still name drivers that no longer exist.
	FString Viewport = GConfig->GetStr(TEXT("Engine.Engine"),TEXT("ViewportManager"),TEXT("System"));
	if( Viewport!=TEXT("SDLDrv.SDLClient") )
	{
		debugf(TEXT("Forcing use of SDLDrv instead of %s."),*Viewport);
		GConfig->SetString(TEXT("Engine.Engine"), TEXT("ViewportManager"), TEXT("SDLDrv.SDLClient"));
	}
	FString Renderer = GConfig->GetStr(TEXT("Engine.Engine"),TEXT("RenderDevice"),TEXT("System"));
	if( Renderer!=TEXT("OpenGLDrv.OpenGLRenderDevice") && Renderer!=TEXT("Engine.NullRenderDevice") )
	{
		debugf(TEXT("Forcing use of OpenGLDrv instead of %s."),*Renderer);
		GConfig->SetString(TEXT("Engine.Engine"), TEXT("RenderDevice"), TEXT("OpenGLDrv.OpenGLRenderDevice"));
	}
	// Older inis name a controller class that no longer exists. The page that replaced it comes from DefUser.ini.
	if( GConfig->GetStr(TEXT("Engine.Engine"),TEXT("GUIController"),TEXT("System"))==TEXT("GUI2K4Fix.FixGUIController") )
	{
		debugf(TEXT("Replacing the removed GUI2K4Fix.FixGUIController."));
		GConfig->SetString(TEXT("Engine.Engine"), TEXT("GUIController"), TEXT("GUI2K4.UT2K4GUIController"));
	}

	// EXEC from command-line
	FString Command;
	if( Parse(appCmdLine(),TEXT("consolecommand="), Command) )
	{
        if (GExec == NULL)
        {
            debugf(TEXT("Can't use consolecommand"));
        }
        else
        {
		    debugf(TEXT("Executing console command %s"),*Command);
    		GExec->Exec( *Command, *GLog );
        }
		return NULL;
	}

	// Update first-run.
	if( FirstRun<ENGINE_VERSION )
		FirstRun = ENGINE_VERSION;
	GConfig->SetInt( TEXT("FirstRun"), TEXT("FirstRun"), FirstRun );


	// Create the global engine object.
	UClass* EngineClass;
	if( !GIsEditor )
	{
		// Create game engine.
		EngineClass = UObject::StaticLoadClass( UGameEngine::StaticClass(), NULL, TEXT("ini:Engine.Engine.GameEngine"), NULL, LOAD_NoFail, NULL );
	}
	else
	{
		// Editor.
		EngineClass = UObject::StaticLoadClass( UEngine::StaticClass(), NULL, TEXT("ini:Engine.Engine.EditorEngine"), NULL, LOAD_NoFail, NULL );
	}
	UEngine* Engine = ConstructObject<UEngine>( EngineClass );
	Engine->Init();
	debugf( TEXT("Startup time: %f seconds"), appSeconds()-LoadTime );

	return Engine;
	unguard;
}



//
// Main entry point.
// This is an example of how to initialize and launch the engine.
//
int main(int argc, char **argv)
{
#if UT_MOBILE
	// Mouse clicks would arrive as fingers too and bring the on-screen controls back.
	SDL_SetHint( SDL_HINT_MOUSE_TOUCH_EVENTS, "0" );
#endif
#ifdef __ANDROID__
	SDL_SetHint( SDL_HINT_ORIENTATIONS, "LandscapeLeft LandscapeRight" );
	// Back opens and closes menus like Escape instead of closing the app.
	SDL_SetHint( SDL_HINT_ANDROID_TRAP_BACK_BUTTON, "1" );
	// A game on the network has to keep ticking in the background, SDLViewport sleeps for any other.
	SDL_SetHint( SDL_HINT_ANDROID_BLOCK_ON_PAUSE, "0" );
	// App specific storage needs no permission, and players can still reach the inis over USB.
	const char* Root = SDL_GetAndroidExternalStoragePath();
	if( !Root )
		Root = SDL_GetAndroidInternalStoragePath();
	bool Installed = ExtractAssets(Root) && InstallContent(Root);
	CloseSetupScreen();
	if( !Installed )
		return 1;
	// Apps have no usable HOME, which is where the download cache would go otherwise.
	if( const char* Cache = SDL_GetAndroidCachePath() )
		setenv( "XDG_CACHE_HOME", Cache, 1 );
	// The engine runs from System/ like on the desktop.
	char SystemDir[1024];
	SDL_snprintf( SystemDir, sizeof(SystemDir), "%s/UT2004/System", Root );
	if( chdir(SystemDir) != 0 )
		return AndroidFail( "Couldn't open %s.", SystemDir ), 1;
#elif __EMSCRIPTEN__
	// The system package and Emscripten/index.html lay the files out like a build folder.
	chdir( "/System" );
	// Keys reach the game only while the canvas has focus, so typing elsewhere on the page still works.
	SDL_SetHint( SDL_HINT_EMSCRIPTEN_KEYBOARD_ELEMENT, "#canvas" );
	// SDL would yield on every swap under JSPI, the main loop already waits for each animation frame.
	SDL_SetHint( SDL_HINT_EMSCRIPTEN_ASYNCIFY, "0" );
#elif __SWITCH__
	// The homebrew menu starts the NRO in its own folder, an emulator may start it in the root of the SD card.
	if( !StartedAsApplication() || (chdir( "System" ) != 0 && chdir( "sdmc:/switch/ut2004/System" ) != 0) )
		return 1;
#elif UT_UWP
	// Windows closes a packaged app whose window does not come up in time, and it only comes up once SDL handles events.
	SDL_Init( SDL_INIT_VIDEO );
	SDL_PumpEvents();
	// The package folder is read-only, and the app's data folder is the one place every device lets it write.
	// The file manager and the download cache look it up under this name.
	WCHAR DataDir[MAX_PATH];
	if( MultiByteToWideChar( CP_UTF8, 0, SDL_GetWinRTFSPath(SDL_WINRT_PATH_LOCAL_FOLDER), -1, DataDir, ARRAY_COUNT(DataDir) ) )
		SetEnvironmentVariableW( L"LOCALAPPDATA", DataDir );
	// OpenAL Soft takes the executable's folder from the wide argument list, which the C runtime leaves empty behind SDL's narrow WinMain.
	static WCHAR ExePath[MAX_PATH];
	static WCHAR* WideArgs[] = { ExePath, NULL };
	GetModuleFileNameW( NULL, ExePath, ARRAY_COUNT(ExePath) );
	__wargv = WideArgs;
#elif UT_IOS
	// SDL would draw the splash and setup screens with Metal, which takes the OpenGL flag off the window the game adopts.
	SDL_SetHint( SDL_HINT_RENDER_DRIVER, "opengles2" );
	// Out of the folder the Files app shows, and out of backups.
	char Dir[1024];
	SDL_snprintf( Dir, sizeof(Dir), "%s/Library/Caches", SDL_getenv( "HOME" ) );
	setenv( "XDG_CACHE_HOME", Dir, 1 );
	// The bundle is flat, the game folder sits beside the executable.
	SDL_snprintf( Dir, sizeof(Dir), "%sSystem", SDL_GetBasePath() );
	if( chdir(Dir) != 0 )
		return 1;
#endif
	TCHAR CmdLine[4096] = TEXT("");
	// Windows starts packaged apps with a -ServerName: activation argument, which the engine would take for its -server switch.
#if !UT_UWP
	appArgsToCmdLine( argc, argv, 1, CmdLine, ARRAY_COUNT(CmdLine) );
#endif
#if UT_IOS
	// Touch is the main input, as on Android, whose activity passes the same.
	appStrncat( CmdLine, TEXT(" -VIRTUALJOYSTICK"), ARRAY_COUNT(CmdLine) );
#endif
#if __SWITCH__
	RememberProgram( argc > 0 ? argv[0] : NULL );
	if( !CmdLine[0] )
		LoadCommandLineFile( CmdLine, ARRAY_COUNT(CmdLine) );
	return RunEngineWithLargeStack( CmdLine );
#elif UT_IOS
	// SDL's app delegate keeps the app on a black screen after main returns.
	exit( RunEngine( CmdLine ) );
#else
	return RunEngine( CmdLine );
#endif
}

int RunEngine( const TCHAR* CmdLine )
{
	// Remember instance.
	INT ErrorLevel = 0;
	GIsStarted     = 1;

#ifdef _WIN32
	hInstance = GetModuleHandle( NULL );
#endif
	strcpy( GModule, "UT2004" );
	appStrcpy( GPackage, appPackage() );

	// Begin guarded code.
#ifndef UT_DEBUG
	try
	{
#endif
	appGuarded( [&]
	{

		// Init core.
		GIsClient = GIsGuarded = 1;
#if __EMSCRIPTEN__
		GLogHook = GWebLogHook;
#elif __SWITCH__
		GLogHook = GSwitchLogHook;
#endif
		appInit( GPackage, CmdLine, &Malloc, &Log, &Error, &Warn, &FileManager, FConfigCacheIni::Factory, 1 );

#if __STATIC_LINK
        INT Lookup = 0;
        RegisterEngineNatives(Lookup);
        AUTO_INITIALIZE_REGISTRANTS_SDLDRV;
        AUTO_INITIALIZE_REGISTRANTS_FIRE;
        AUTO_INITIALIZE_REGISTRANTS_ALAUDIO;
        AUTO_INITIALIZE_REGISTRANTS_OPENGLDRV;
        RegisterGameNatives(Lookup);


// The linker drops these as dead code without an explicit reference.
char blah;
snprintf(&blah, 1, "%d%d%d", GLoadedSDLDrv, GLoadedOpenGLDrv, GLoadedALAudio);
#endif

		// Init mode.
		GIsServer     = 1;
		GIsClient     = !ParseParam(appCmdLine(),TEXT("SERVER"));
		GIsEditor     = 0;
		GIsScriptable = 1;
		GLazyLoad     = !GIsClient || ParseParam(appCmdLine(),TEXT("LAZY"));

#if UT_SETUP_SIGNALS
		// The engine's handlers only flag an exit, which the setup screen never looks at. With the defaults in
		// place SDL installs its own, which turn a terminate into the quit that stops a download.
		struct sigaction Default = {}, Term, Int;
		Default.sa_handler = SIG_DFL;
		sigaction( SIGTERM, &Default, &Term );
		sigaction( SIGINT, &Default, &Int );
#endif
		UBOOL HasContent = !GIsClient || FindContent();
#if UT_SETUP_SIGNALS
		sigaction( SIGTERM, &Term, NULL );
		sigaction( SIGINT, &Int, NULL );
#endif

		// Figure out whether to show log or splash screen.
		UBOOL ShowLog = ParseParam(appCmdLine(),TEXT("LOG"));

		TCHAR *LogoFName = appStaticString1024();
		if( !Parse( appCmdLine(), TEXT("-USERLOGO="), LogoFName, 1024 ) )
			appSprintf( LogoFName, TEXT("%sLogo.png"), GPackage );

		FString Filename = FString(TEXT("../Help")) * LogoFName;
		if ( appStrlen(GModPath)>0 )
		{
			// Mods made for retail ship their logo as a bmp.
			Filename = FString(GModPath) * FString(TEXT("Help")) * GModName + TEXT("Logo.png");
			if( GFileManager->FileSize(*Filename)<0 )
				Filename = FString(GModPath) * FString(TEXT("Help")) * GModName + TEXT("Logo.bmp");
		}
		if( GFileManager->FileSize(*Filename)<0 )
			Filename = FString(TEXT("../Help")) * GPackage + TEXT("Logo.png");
		if( HasContent && (!ShowLog) &&
            (!ParseParam(appCmdLine(),TEXT("server"))) &&
            (!ParseParam(appCmdLine(),TEXT("nosplash"))) )
			InitSplash( *Filename );

		// Benchmarking/ movie recording.
		GIsBenchmarking		= ParseParam(appCmdLine(),TEXT("BENCHMARK"));
		GIsRecordingMovie	= ParseParam(appCmdLine(),TEXT("RECORDMOVIE"));
	
		// Fixed timestep.
		FLOAT FixedFPS		= 0.f;
		Parse(appCmdLine(),TEXT("FIXEDFPS="),FixedFPS);
	
		if( GIsRecordingMovie || GIsBenchmarking || FixedFPS > 0.f )
		{
			GUseFixedTimeStep	= 1;
			GFixedTimeStep		= FixedFPS > 0.f ? 1.f / FixedFPS : 1.f / 30.f;
		}

		if( ParseParam(appCmdLine(),TEXT("NULLRENDER")) )
			GConfig->SetString( TEXT("Engine.Engine"		), TEXT("RenderDevice"		), TEXT("Engine.NullRenderDevice"	));

		// Don't update ini files if benchmarking.
		if( GIsBenchmarking || ParseParam(appCmdLine(),TEXT("NOINI")) || ParseParam(appCmdLine(),TEXT("EXITAFTERDEMO")) )
		{
			GConfig->Detach( GIni );
			GConfig->Detach( GUserIni );
		}

		// Init engine.
		UEngine* Engine = HasContent ? InitEngine() : NULL;

		if( Engine )
		{
			// Hide splash screen.
			ExitSplash();

			// Optionally Exec an exec file
			FString Temp;
			if( Parse(appCmdLine(), TEXT("EXEC="), Temp) )
			{
				Temp = FString(TEXT("exec ")) + Temp;
				if( Engine->Client && Engine->Client->Viewports.Num() && Engine->Client->Viewports(0) )
					Engine->Client->Viewports(0)->Exec( *Temp, *GLog );
			}

			if( !GIsClient )
				InitServerTray();

			// Start main engine loop, including the Windows message pump.
			if( !GIsRequestingExit )
				MainLoop( Engine );
			ExitServerTray();
		}

		// Clean shutdown.
		GLog->Log( NAME_Title, LocalizeGeneral(TEXT("Exit"),GPackage) );

		appPreExit();
		GIsGuarded = 0;
	} );
#ifndef UT_DEBUG
	}
	catch( ... )
	{
		// Crashed.
		ErrorLevel = 1;
		Error.HandleError();
		// The GUI build has no console, so the error would otherwise only be in the log.
		if( GIsClient )
		{
			// The history is one line, which the message box would size to its full width.
			FString Message = GErrorHist;
			for( INT i; (i=Message.InStr(TEXT(" <- ")))!=-1; )
				Message = Message.Left(i) + TEXT("\n") + Message.Mid(i+4);
			FString Report = FString(TEXT("Port: ")) + appFromAnsi(UT_PORT_VERSION) + TEXT("\nOS: ") + FString(GMachineOS) + TEXT("\n\n") + Message;
			FString Url, LogText;
			// A second error in here would end the game without showing the first.
			try
			{
				// An error this early has no ini to read the server from.
				if( GConfig )
					GConfig->GetString( TEXT("IpDrv.MasterServerLink"), TEXT("WebMasterServer"), Url );
				while( Url.Right(1) == TEXT("/") )
					Url = Url.LeftChop(1);
				if( Url.Len() )
				{
					Url += TEXT("/report");
					TArray<FString> Names;
					new(Names) FString( appUserName() );
					new(Names) FString( appComputerName() );
#if !UT_MOBILE
					// Unix has no login name without a terminal, the home folder carries it there. On Android and iOS that folder is the app's.
					if( const char* Home = SDL_GetUserFolder( SDL_FOLDER_HOME ) )
					{
						FString Folder = appFromUtf8( Home );
						while( Folder.Right(1) == TEXT("/") || Folder.Right(1) == TEXT("\\") )
							Folder = Folder.LeftChop(1);
						new(Names) FString( Folder.Mid( Max( Folder.InStr( TEXT("/"), 1 ), Folder.InStr( TEXT("\\"), 1 ) ) + 1 ) );
					}
#endif
					FString Player;
					// The default name is in every class name of the log and tells nothing.
					if( GConfig->GetString( TEXT("DefaultPlayer"), TEXT("Name"), Player, GUserIni ) && Player != TEXT("Player") )
						new(Names) FString( Player );
					// An error can name a file or an address as well.
					Report = RedactLog( Report, Names );
					// Windows refuses to read a file that is open for writing. The next log line opens it again and appends.
					delete Log.LogAr;
					Log.LogAr = NULL;
					// The lines before the error say what the game was doing.
					if( appLoadFileToString( LogText, Log.Filename ) )
						LogText = FString(TEXT("\n\nLog:\n")) + RedactLog( LogTail( LogText, 8000 ), Names );
				}
			}
			catch( ... )
			{
				Url.Empty();
				LogText.Empty();
			}
#if __EMSCRIPTEN__
			// An alert would leave a black canvas behind, the page shows it with a way to start again.
			ut_error( appToUtf8(*Report).GetTypedData(), appToUtf8(*Url).GetTypedData(), appToUtf8(*LogText).GetTypedData() );
#else
			FString Shown = Report + TEXT("\n\nThe log file is ") + FString(Log.Filename);
			if( Url.Len() )
				Shown += TEXT("\n\nSend report sends the text above the log file line and the end of the log to the developers of this port. ")
					TEXT("Your user name, player name and network addresses are taken out of it.");
			enum { Close, Send };
			// Both keys close, a player in the middle of a match is pressing keys.
			static const SDL_MessageBoxButtonData Buttons[] = {
				{ SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT | SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT, Close, "Close" },
				{ 0, Send, "Send report" },
			};
			TArray<ANSICHAR> Text = appToUtf8( *Shown );
			const SDL_MessageBoxData Box = { SDL_MESSAGEBOX_ERROR, NULL, "UT2004", Text.GetTypedData(), Url.Len() ? 2 : 1, Buttons, NULL };
			int Choice = Close;
			bool Answered = SDL_ShowMessageBox( &Box, &Choice );
#if __SWITCH__
			// The error applet has one button, so the pad answers on the setup screen.
			if( Answered && Url.Len() )
			{
				static const char* const Lines[] = { "Send the report to the developers of this port?", "", "A  Send report", "B  Close" };
				Choice = AskSetup( Lines, ARRAY_COUNT(Lines) ) == SDL_GAMEPAD_BUTTON_LABEL_A ? Send : Close;
				CloseSetupScreen();
			}
#endif
			if( Answered && Choice==Send )
			{
				bool Sent = PostReport( appToUtf8(*Url).GetTypedData(), appToUtf8(*(Report + LogText)).GetTypedData() );
				SDL_ShowSimpleMessageBox( Sent ? SDL_MESSAGEBOX_INFORMATION : SDL_MESSAGEBOX_WARNING, "UT2004",
					Sent ? "The report was sent. Thank you." : "The report could not be sent.", NULL );
			}
#endif
		}
	}
#endif

#if UT_SANDBOXED && !_WIN32
	// appExit would fork for it. The server starts after appExit, as it reads the inis appExit writes.
	TCHAR ServerCmd[1024] = TEXT("");
	if( GUnixSpawnOnExit && GIsClient )
		appStrncpy( ServerCmd, GUnixSpawnOnExit, ARRAY_COUNT(ServerCmd) );
	GUnixSpawnOnExit = NULL;
#endif
#if __EMSCRIPTEN__
	ANSICHAR PageServerCmd[1024];
	appToUtf8( ServerCmd, PageServerCmd, ARRAY_COUNT(PageServerCmd) );
#endif

	// Final shut down.
	appExit();
	GIsStarted = 0;
#ifdef __ANDROID__
	if( *ServerCmd )
		StartServerService( ServerCmd );
#elif __SWITCH__
	if( *ServerCmd )
		RelaunchAsServer( ServerCmd );
#elif __EMSCRIPTEN__
	// A crash stays on screen with its log instead.
	if( !ErrorLevel )
		ut_exit( PageServerCmd );
#endif
	return((int) ErrorLevel);
}

/*-----------------------------------------------------------------------------
	The End.
-----------------------------------------------------------------------------*/

