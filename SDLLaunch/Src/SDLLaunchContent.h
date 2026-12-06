// First run setup shared by the desktop, Android and Switch launchers: the progress screen and the zip reader.
// SDLLaunchContent.cpp uses SDL and zlib only, so it also builds on its own for the test.

#pragma once

// SDL3.dll uses default packing, the engine builds with /Zp4.
#pragma pack(push,8)
#include <SDL3/SDL.h>
#include <string>
#include <vector>
#pragma pack(pop)

// The app was closed during setup, every step stops at its next read.
extern bool SetupQuit;

// Keeps the setup window answering and notes when it gets closed.
void PumpSetup();
void DrawProgress(const char* Label, float Fraction);
void CloseSetupScreen();

// One attempt at installing the content folders from a URL, an archive or a folder.
struct FInstall
{
    // The folder that gets Maps, Textures and the other content folders.
    const char* Root;
    const char* Src;
    const char* Verb;
    Sint64 Size, Done, Drawn;
    int Files;
    char Err[1024];

    void Draw();
    void Progress(Sint64 Bytes);
    bool Fail(const char* Fmt);
};

bool ContentPath(const FInstall& I, const char* Rel, char* Dest, size_t DestSize);

// Set while a download with a known digest unpacks, so a wrong one can be taken out again.
extern std::vector<std::string>* CreatedFiles;
SDL_IOStream* CreateContentFile(const char* Dest);

// Zip keeps its index at the end, so the stream has to seek.
bool Unzip(SDL_IOStream* Zip, FInstall& I);

// A hosted archive of the content. The digest and sizes are empty and zero for a test URL, which then goes unchecked.
struct FDownload
{
    const char* Url;
    const char* Sha256;
    Sint64 Size, Unpacked;
    // The download's file beside the content folders, kept between attempts.
    const char* Part;
    bool (*Unpack)(SDL_IOStream* File, FInstall& I);
};

// HttpFile.cpp. Downloads next to the content folders, resuming an earlier attempt, checks it and unpacks it.
extern const FDownload FullDownload;
bool InstallDownload(FInstall& I, const FDownload& D);
bool InstallUnfinished(const char* Root, const FDownload& D);
void DiscardDownload(const char* Root, const FDownload& D);

#if __SWITCH__
// TarXz.cpp
extern const FDownload AssetsDownload;
// SDLLaunchContent.cpp. The pad's A, B or X, the buttons the lines name, or unknown when the app closes.
SDL_GamepadButtonLabel AskSetup(const char* const* Lines, int Count);
// The dedicated server's screen. SDL reads the Switch pads' state when polled, so polling only with each redraw
// misses short presses. True when the pad asks it to stop.
bool PollServerScreen();
// The newest lines of the log, like a terminal.
void DrawServerScreen(const char* const* Lines, int Count);
#endif
