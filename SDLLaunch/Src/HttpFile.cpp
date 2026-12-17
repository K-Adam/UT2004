// The download of the full game content. It runs before the engine is up on Android, so it touches no engine types.

#include "SDLLaunchContent.h"

#include "HttpTransfer.h"
#include "Digest.h"

#pragma pack(push,8)
#include <filesystem>
#include <utility>
#pragma pack(pop)

// The download as a file, kept between attempts and launches so several gigabytes go on where they stopped.
struct FPartFile
{
    SDL_IOStream* File;
    FInstall* I;
};

// Appends the file of Size bytes, 0 when unknown, from byte ResumeFrom on, for at most Seconds when that isn't 0.
// False with the reason in Why when the transfer did not finish.
static bool Download(const char* Url, Sint64 Size, Sint64 ResumeFrom, FPartFile& Part, char* Why, size_t WhySize, bool& NoResume, long Seconds = 0)
{
    FHttpRequest Request;
    Request.Url = Url;
    Request.FollowRedirects = true;
    Request.ResumeFrom = ResumeFrom;
    Request.ConnectTimeout = 20;
    Request.Timeout = Seconds;
    Request.StallTime = 30;
    // The archive servers are far away, small reads cap the rate.
    Request.BufferSize = 1 << 19;
    Request.Receive = [&Part](const char* Data, size_t Count)
    {
        Part.I->Progress(Count);
        return !SetupQuit && SDL_WriteIO(Part.File, Data, Count) == Count;
    };
    FHttpTransfer Transfer(Request);
    // The window answers while no data arrives too, and closing it stops the transfer.
    while (!Transfer.Poll() && !SetupQuit)
    {
        PumpSetup();
        Transfer.Wait(100);
    }
    // The server has nothing past the end of a file that is already complete.
    bool Ok = Transfer.Ok() || (ResumeFrom > 0 && (!Size || ResumeFrom >= Size) && Transfer.Status == 416);
    NoResume = !Ok && Transfer.RangeRefused;
    if (!Ok)
        SDL_snprintf(Why, WhySize, "%s", SetupQuit ? "Stopped" : Transfer.Error.c_str());
    return Ok;
}

// Reads File to its end into Hex, the lowercase digest.
static bool HashFile(FInstall& I, SDL_IOStream* File, FDigest::EType Type, char Hex[65])
{
    static unsigned char Buf[1 << 16];
    FDigest Digest(Type);
    bool Ok = File != NULL;
    for (size_t Got; Ok && !SetupQuit && (Got = SDL_ReadIO(File, Buf, sizeof(Buf))) > 0; )
    {
        I.Progress(Got);
        Ok = Digest.Update(Buf, Got);
    }
    // SDL_ReadIO gives 0 for a read error as for the end.
    return Ok && !SetupQuit && SDL_GetIOStatus(File) != SDL_IO_STATUS_ERROR && Digest.Final(Hex);
}

static bool FileMatches(FInstall& I, const std::string& Path, const std::vector<FExpected>& Builds)
{
    SDL_IOStream* File = SDL_IOFromFile(Path.c_str(), "rb");
    Sint64 Size = File ? SDL_GetIOSize(File) : -1;
    char Hex[65];
    bool Ok = HashFile(I, File, FDigest::Md5, Hex);
    if (File)
        SDL_CloseIO(File);
    for (const FExpected& Want : Builds)
        if (Ok && Size == Want.Size && SDL_strcasecmp(Hex, Want.Md5.c_str()) == 0)
            return true;
    return false;
}

// Archives on the Internet Archive change now and then, so each file is checked instead of the archive.
// A file that differs from the retail one goes, servers and the asset host still offer the retail version.
static void RemoveMismatched(FInstall& I, std::vector<std::string>& Files)
{
    size_t RootLen = SDL_strlen(I.Root) + 1;
    for (size_t i = 0; !SetupQuit && i < Files.size(); )
    {
        const std::string& Path = Files[i];
        std::string Key = ContentKey(Path.c_str() + RootLen);
        if (FileMatches(I, Path, I.Expected->at(Key)) || SetupQuit)
        {
            i++;
            continue;
        }
        SDL_Log("%s differs from the retail file and was left out.", Key.c_str());
        SDL_RemovePath(Path.c_str());
        Files.erase(Files.begin() + i);
    }
}

// Negative when the system can't tell.
static Sint64 FreeSpace(const char* Dir)
{
    std::error_code Ec;
    std::filesystem::space_info Space = std::filesystem::space(std::filesystem::u8path(Dir), Ec);
    return Ec ? -1 : (Sint64)Space.available;
}

static Sint64 FileSize(const std::string& Path)
{
    SDL_PathInfo Info;
    return SDL_GetPathInfo(Path.c_str(), &Info) ? (Sint64)Info.size : 0;
}

static std::string PartPath(const char* Root, const char* Url)
{
    return std::string(Root) + SDL_strrchr(Url, '/') + ".part";
}

static SDL_IOStream* AppendPart(const std::string& Path)
{
    SDL_IOStream* File = SDL_IOFromFile(Path.c_str(), "ab");
#if UT_IOS
    if (File)
        ExcludeFromBackup(Path.c_str());
#endif
    return File;
}

// Bad is set when this archive can't be used, because it isn't the retail game or doesn't fit, which a retry of
// the same one won't change.
static bool InstallFrom(FInstall& I, const char* Url, Sint64 Size, bool& Bad)
{
    I.Src = Url;
    I.Full = false;
    Bad = false;
    std::string Path = PartPath(I.Root, Url);
    Sint64 Have = FileSize(Path);
    // Left from an earlier version of the archive.
    if (Size && Have > Size)
    {
        SDL_RemovePath(Path.c_str());
        Have = 0;
    }
    Sint64 Need = SDL_max(Size - Have, (Sint64)0) + UT_FULL_UNPACKED, Free = FreeSpace(I.Root);
    if (Free >= 0 && Free < Need)
    {
        Bad = true;
        SDL_snprintf(I.Err, sizeof(I.Err), "The game content needs %d GB of free space in %s, there are %d GB.",
            (int)((Need >> 30) + 1), I.Root, (int)(Free >> 30));
        return false;
    }

    I.Verb = "Downloading the game content";
    I.Size = Size;
    I.Done = I.Drawn = Have;
    I.Draw();
    for (int Stalled = 0; ; )
    {
        FPartFile Part = { AppendPart(Path), &I };
        if (!Part.File)
            return I.Fail("Couldn't write the download of %s. Is the device out of storage?");
        char Why[256] = "";
        bool NoResume = false;
        bool Ok = Download(Url, Size, Have, Part, Why, sizeof(Why), NoResume);
        if (!SDL_CloseIO(Part.File))
            Ok = false;
        if (SetupQuit)
            return false;
        // A server or proxy that ignores the range can only send the file from its start.
        if (NoResume)
            SDL_RemovePath(Path.c_str());
        Sint64 Now = FileSize(Path);
        // Connections to the archive drop now and then, so it gives up only when retries bring nothing more.
        Stalled = Now > Have ? 0 : Stalled + 1;
        Have = Now;
        I.Done = I.Drawn = Have;
        if (Ok)
            break;
        if (Stalled == 3)
        {
            SDL_snprintf(I.Err, sizeof(I.Err), "Couldn't download %s:\n%s\n\nDownloading again goes on where it stopped.", Url, Why);
            return false;
        }
        SDL_Delay(2000);
    }

    SDL_IOStream* Archive = SDL_IOFromFile(Path.c_str(), "rb");
    if (!Archive)
        return I.Fail("Couldn't read the download of %s.");
    I.Verb = "Unpacking the game content";
    I.Size = Have;
    I.Done = I.Drawn = 0;
    std::vector<std::string> Created;
    CreatedFiles = &Created;
    bool Ok = UnpackArchive(Archive, I);
    CreatedFiles = NULL;
    SDL_CloseIO(Archive);
    if (Ok)
    {
        I.Verb = "Checking the game content";
        I.Size = 0;
        for (const std::string& File : Created)
            I.Size += FileSize(File);
        I.Done = I.Drawn = 0;
        RemoveMismatched(I, Created);
        std::string Entry = std::string(I.Root) + "/Maps/Entry.ut2";
        Ok = !SetupQuit;
        if (Ok && !SDL_GetPathInfo(Entry.c_str(), NULL))
            Ok = I.Fail("%s doesn't hold the base game content, Maps/Entry.ut2 is missing.");
    }
    Bad = !Ok && !(SetupQuit || I.Full);
    if (!Ok)
        for (const std::string& File : Created)
            SDL_RemovePath(File.c_str());
    // A closed window or a full disk says nothing about the download. A damaged or changed one is fetched anew next time.
    if (Ok || Bad)
        SDL_RemovePath(Path.c_str());
    return Ok;
}

// The Internet Archive serves each file from one of its servers, and their speed differs a lot from day to day.
// A few seconds of download, kept in the .part, tell how long the rest would take.
static Sint64 SecondsLeft(FInstall& I, const char* Url, Sint64 Size)
{
    std::string Path = PartPath(I.Root, Url);
    Sint64 Have = FileSize(Path);
    if (Size && Have > Size)
    {
        SDL_RemovePath(Path.c_str());
        Have = 0;
    }
    if (!Size || Have == Size)
        return 0;
    I.Src = Url;
    FPartFile Part = { AppendPart(Path), &I };
    if (!Part.File)
        return SDL_MAX_SINT64;
    char Why[256];
    bool NoResume = false;
    Uint64 Start = SDL_GetTicks();
    Download(Url, Size, Have, Part, Why, sizeof(Why), NoResume, 8);
    SDL_CloseIO(Part.File);
    Sint64 Got = NoResume ? 0 : FileSize(Path) - Have;
    if (NoResume)
        SDL_RemovePath(Path.c_str());
    return Got > 0 ? SDL_max(Size - Have - Got, (Sint64)0) * (Sint64)(SDL_GetTicks() - Start) / 1000 / Got : SDL_MAX_SINT64;
}

bool InstallFull(FInstall& I, const char* StockList)
{
    FExpectedFiles Expected;
    if (!LoadExpected(StockList, Expected))
    {
        SDL_snprintf(I.Err, sizeof(I.Err), "Couldn't read the list of retail files, %s.", StockList);
        return false;
    }
    I.Expected = &Expected;
    SDL_CreateDirectory(I.Root);
    struct FSource { const char* Url; Sint64 Size; } Sources[] = { { UT_FULL_URL, UT_FULL_SIZE }, { UT_ISO_URL, UT_ISO_SIZE } };
    int Count = UT_ISO_URL[0] ? 2 : 1;
    if (Count == 2)
    {
        I.Verb = "Finding the fastest download";
        I.Size = I.Done = I.Drawn = 0;
        I.Draw();
        Sint64 Zip = SecondsLeft(I, Sources[0].Url, Sources[0].Size);
        if (Zip && !SetupQuit && SecondsLeft(I, Sources[1].Url, Sources[1].Size) < Zip)
            std::swap(Sources[0], Sources[1]);
    }
    // The other one is the fallback for an archive that isn't the retail game.
    bool Ok = false, Bad = true;
    for (int i = 0; i < Count && Bad && !SetupQuit; i++)
        Ok = InstallFrom(I, Sources[i].Url, Sources[i].Size, Bad);
    // What the other source left, by the speed test or an earlier launch.
    for (int i = 0; Ok && i < Count; i++)
        SDL_RemovePath(PartPath(I.Root, Sources[i].Url).c_str());
    I.Expected = NULL;
    return Ok;
}

// The download is deleted once unpacked, so a complete one means an unpack was cut short.
bool InstallUnfinished(const char* Root, const FDownload& D)
{
    return D.Size && FileSize(PartPath(Root, D.Url)) == D.Size;
}

bool InstallDownload(FInstall& I, const FDownload& D)
{
    I.Src = D.Url;
    SDL_CreateDirectory(I.Root);
    std::string Path = PartPath(I.Root, D.Url);
    Sint64 Have = FileSize(Path);
    if (D.Size && Have > D.Size)
    {
        SDL_RemovePath(Path.c_str());
        Have = 0;
    }
    // The download stays until its unpack ends.
    Sint64 Need = D.Size - Have + D.Unpacked, Free = FreeSpace(I.Root);
    if (Free >= 0 && Free < Need)
    {
        SDL_snprintf(I.Err, sizeof(I.Err), "The game content needs %d GB of free space in %s, there are %d GB.",
            (int)((Need >> 30) + 1), I.Root, (int)(Free >> 30));
        return false;
    }

    I.Verb = "Downloading the game content";
    I.Size = D.Size;
    I.Done = I.Drawn = Have;
    I.Draw();
    for (int Stalled = 0; !D.Size || Have < D.Size; )
    {
        FPartFile Part = { AppendPart(Path), &I };
        if (!Part.File)
            return I.Fail("Couldn't write the download of %s. Is the device out of storage?");
        char Why[256] = "";
        bool NoResume = false;
        bool Ok = Download(I.Src, D.Size, Have, Part, Why, sizeof(Why), NoResume);
        if (!SDL_CloseIO(Part.File))
            Ok = false;
        if (SetupQuit)
            return false;
        // A server or proxy that ignores the range can only send the file from its start.
        if (NoResume)
            SDL_RemovePath(Path.c_str());
        Sint64 Now = FileSize(Path);
        // Connections to the archive drop now and then, so it gives up only when retries bring nothing more.
        Stalled = Now > Have ? 0 : Stalled + 1;
        Have = Now;
        I.Done = I.Drawn = Have;
        if (Ok)
            break;
        if (Stalled == 3)
        {
            SDL_snprintf(I.Err, sizeof(I.Err), "Couldn't download %s:\n%s\n\nDownloading again goes on where it stopped.", I.Src, Why);
            return false;
        }
        SDL_Delay(2000);
    }

    FPartFile Part = { SDL_IOFromFile(Path.c_str(), "rb"), &I };
    if (!Part.File)
        return I.Fail("Couldn't read the download of %s.");
    I.Size = Have;
    I.Done = I.Drawn = 0;
    bool Ok = !D.Size || Have == D.Size;
    if (Ok && D.Sha256[0])
    {
        I.Verb = "Checking the download";
        char Hex[65];
        bool Read = HashFile(I, Part.File, FDigest::Sha256, Hex);
        if (!Read && !SetupQuit)
        {
            SDL_CloseIO(Part.File);
            return I.Fail("Couldn't read the download of %s.");
        }
        Ok = Read && SDL_strcasecmp(Hex, D.Sha256) == 0;
        I.Done = I.Drawn = 0;
    }
    if (Ok)
    {
        I.Verb = "Unpacking the game content";
        Ok = SDL_SeekIO(Part.File, 0, SDL_IO_SEEK_SET) == 0 && D.Unpack(Part.File, I);
        SDL_CloseIO(Part.File);
        // A failed unpack keeps a checked download, as it is the disk that ran out.
        if (Ok || !D.Sha256[0])
            SDL_RemovePath(Path.c_str());
        return Ok;
    }
    SDL_CloseIO(Part.File);
    // A closed window stopped the check, which says nothing about the file.
    if (SetupQuit)
        return false;
    SDL_RemovePath(Path.c_str());
    return I.Fail("%s is not the published game content, its size or SHA-256 does not match.");
}
