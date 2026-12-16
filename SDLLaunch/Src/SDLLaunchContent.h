// First run setup shared by the desktop, Android, iOS and Switch launchers: the progress screen and the zip reader.
// SDLLaunchContent.cpp uses SDL and zlib only, so it also builds on its own for the test.

#pragma once

// SDL3.dll uses default packing, the engine builds with /Zp4.
#pragma pack(push,8)
#include <SDL3/SDL.h>
#include <map>
#include <string>
#include <vector>
#pragma pack(pop)

#if UT_IOS
// UIKit gives a window without it a framebuffer at point resolution, a half or a third of the screen's pixels.
static const SDL_WindowFlags MobileWindowFlags = SDL_WINDOW_HIGH_PIXEL_DENSITY;
#else
static const SDL_WindowFlags MobileWindowFlags = 0;
#endif

// The app was closed or the player canceled during setup, every step stops at its next read.
extern bool SetupQuit;

// Keeps the setup window answering and notes when it gets closed or canceled.
void PumpSetup();
void DrawProgress(const char* Label, float Fraction, bool Cancelable);
void CloseSetupScreen();
// Whether the step that just ended was canceled, which goes back to the content choice instead of quitting.
bool TakeCancel();

// The size and MD5 of a retail file.
struct FExpected
{
    Sint64 Size;
    std::string Md5;
};
// Some paths have an older retail build too.
typedef std::map<std::string, std::vector<FExpected>> FExpectedFiles;

// Reads the [Stock] and [Files] sections of StockPackages.ini, keyed by ContentKey.
bool LoadExpected(const char* IniPath, FExpectedFiles& Files);
// The lowercase path under the game folder, such as maps/dm-rankin.ut2.
std::string ContentKey(const char* Rel);

// One attempt at installing the content folders from a URL, an archive or a folder.
struct FInstall
{
    // The folder that gets Maps, Textures and the other content folders.
    const char* Root;
    const char* Src;
    // Set for a download, which then writes only the retail files listed here.
    const FExpectedFiles* Expected;
    const char* Verb;
    Sint64 Size, Done, Drawn;
    int Files;
    // The storage ran out, which says nothing about the archive.
    bool Full;
    char Err[1024];

    void Draw();
    void Progress(Sint64 Bytes);
    bool Fail(const char* Fmt);
    bool WriteFailed();
    // False with the message when nothing was installed.
    bool FoundContent();
};

bool ContentPath(const FInstall& I, const char* Rel, char* Dest, size_t DestSize);

// Set while a download with a known digest unpacks, so a wrong one can be taken out again.
extern std::vector<std::string>* CreatedFiles;
// Writes to Dest.part, so an import or install cut short never leaves a broken file at Dest.
SDL_IOStream* CreateContentFile(const char* Dest);
// Closes File and moves it to Dest when Ok, else removes it.
bool FinishContentFile(SDL_IOStream* File, const char* Dest, bool Ok);

// Unpacks a zip or an ISO image, both keep their index away from the start, so the stream has to seek.
bool UnpackArchive(SDL_IOStream* Archive, FInstall& I);
// Unpacks the zip or ISO at I.Src.
bool UnpackFile(FInstall& I);

// HttpFile.cpp. Downloads and unpacks the full game, checking each file against StockList, with the ISO as a fallback.
bool InstallFull(FInstall& I, const char* StockList);

#if UT_IOS
// The content sits in Documents, where gigabytes would go into the player's iCloud backup.
void ExcludeFromBackup(const char* Path);
void ExcludeContentFromBackup();
#endif

// A hosted archive of the content, kept beside the content folders between attempts. The digest and sizes are empty
// and zero for a test URL, which then goes unchecked.
struct FDownload
{
    const char* Url;
    const char* Sha256;
    Sint64 Size;
    Sint64 Unpacked;
    bool (*Unpack)(SDL_IOStream* File, FInstall& I);
};

// HttpFile.cpp. Downloads D, resuming an earlier attempt, checks it and unpacks it.
bool InstallDownload(FInstall& I, const FDownload& D);
bool InstallUnfinished(const char* Root, const FDownload& D);

#if UT_ASSETS_DOWNLOAD
// TarXz.cpp
extern const FDownload AssetsDownload;
#endif

#if __SWITCH__
// SDLLaunchContent.cpp. The pad's A, B or X, the buttons the lines name, or unknown when the app closes.
SDL_GamepadButtonLabel AskSetup(const char* const* Lines, int Count);
// The dedicated server's screen. SDL reads the Switch pads' state when polled, so polling only with each redraw
// misses short presses. True when the pad asks it to stop.
bool PollServerScreen();
// The newest lines of the log, like a terminal.
void DrawServerScreen(const char* const* Lines, int Count);
#endif
