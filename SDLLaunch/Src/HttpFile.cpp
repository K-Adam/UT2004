// The download of the full game content. It runs before the engine is up on Android, so it touches no engine types.

#include "SDLLaunchContent.h"

#include "HttpTransfer.h"
#include "Digest.h"

#pragma pack(push,8)
#include <deque>
#include <filesystem>
#include <memory>
#include <utility>
#pragma pack(pop)

// The archive servers cap each connection, so a download of known size goes over several ranged requests.
static const int Connections = 8;
static const Sint64 PieceSize = 8 << 20;
// Pieces wait in memory for those before them, so the download in the .part only ever grows at its end.
static const size_t Window = Connections + 2;

// Appends Url from byte Have on to File, kept between attempts and launches so several gigabytes go on where they stopped.
struct FFetch
{
    const char* Url;
    // 0 when unknown.
    Sint64 Size;
    SDL_IOStream* File;
    Sint64 Have;
    // NULL for the speed test, which shows no progress.
    FInstall* I;
    // For the speed test, which stops this long after the first byte, or after twice that without one.
    Uint64 Measure;
    Uint64 Start, FirstByte, Drawn;
    // The part of the speed test's bar this test fills.
    float BarFrom, BarShare;
    Sint64 Received;
    char Why[256];

    void Count(size_t Bytes)
    {
        if (!Received)
            FirstByte = SDL_GetTicks();
        Received += Bytes;
        if (I)
            I->Progress(Bytes);
    }
    Uint64 Deadline() const
    {
        return Received ? FirstByte + Measure : Start + 2 * Measure;
    }
    bool Expired() const
    {
        return Measure && SDL_GetTicks() >= Deadline();
    }
    // Keeps the window answering. The speed test's bar moves with its time, as it shows no bytes.
    void Pump()
    {
        Uint64 Now = SDL_GetTicks();
        if (!Measure || Now - Drawn < 100)
            return PumpSetup();
        Drawn = Now;
        float Done = SDL_min(1.0f, (float)(Now - Start) / (float)SDL_max(Deadline() - Start, (Uint64)1));
        DrawProgress("Finding the fastest download", BarFrom + BarShare * Done, true);
    }
    bool Append(const char* Data, size_t Bytes)
    {
        if (SDL_WriteIO(File, Data, Bytes) != Bytes)
        {
            SDL_snprintf(Why, sizeof(Why), "Couldn't write the download.");
            return false;
        }
        Have += Bytes;
        return true;
    }
};

static FHttpRequest ArchiveRequest(const char* Url, Sint64 From, std::function<bool(const char*, size_t)> Receive)
{
    FHttpRequest Request;
    Request.Url = Url;
    Request.FollowRedirects = true;
    Request.ResumeFrom = From;
    Request.ConnectTimeout = 20;
    Request.StallTime = 30;
    // The archive servers are far away, small reads cap the rate.
    Request.BufferSize = 1 << 19;
    Request.Receive = std::move(Receive);
    return Request;
}

struct FPiece
{
    Sint64 Start, Length;
    std::string Data;
    std::unique_ptr<FHttpTransfer> Transfer;
    // Attempts in a row that brought nothing.
    int Failures;
    Uint64 RetryAt;
};

// Fetches the rest of a file of known size in pieces. True when the stream in DownloadRest goes on from F.Have,
// false with the reason in F.Why when the download stops.
static bool DownloadPieces(FFetch& F)
{
    std::deque<FPiece> Pieces;
    // The archive's redirect takes seconds, so pieces go straight to the server it led to.
    std::string Direct = F.Url;
    Sint64 Next = F.Have;
    bool Go = true, Ranged = true;
    while (Go && Ranged && !SetupQuit && !F.Expired() && (Next < F.Size || !Pieces.empty()))
    {
        while (Pieces.size() < Window && Next < F.Size)
        {
            FPiece& P = Pieces.emplace_back();
            P.Start = Next;
            P.Length = SDL_min(PieceSize, F.Size - Next);
            P.Data.reserve((size_t)P.Length);
            Next += P.Length;
        }
        Uint64 Now = SDL_GetTicks();
        int Active = 0;
        for (const FPiece& P : Pieces)
            Active += P.Transfer != nullptr;
        for (FPiece& P : Pieces)
        {
            Sint64 Got = (Sint64)P.Data.size();
            if (!P.Transfer && Got < P.Length && Active < Connections && Now >= P.RetryAt)
            {
                FHttpRequest Request = ArchiveRequest(Direct.c_str(), P.Start + Got, [&F, &P](const char* Data, size_t Count)
                {
                    P.Data.append(Data, Count);
                    P.Failures = 0;
                    F.Count(Count);
                    return !SetupQuit;
                });
                Request.RangeEnd = P.Start + P.Length - 1;
                Request.MaxSize = (size_t)(P.Length - Got);
                P.Transfer = std::make_unique<FHttpTransfer>(Request);
                Active++;
            }
            if (!P.Transfer || !P.Transfer->Poll())
                continue;
            std::unique_ptr<FHttpTransfer> Done = std::move(P.Transfer);
            Active--;
            if ((Sint64)P.Data.size() == P.Length)
            {
                if (!Done->EffectiveUrl.empty())
                    Direct = Done->EffectiveUrl;
                continue;
            }
            // The server ignores ranges, or the file got shorter than its size here.
            if (Done->Status == 200 || Done->Status == 416)
            {
                Ranged = false;
                break;
            }
            // The server it led to may be the one that fails, the archive may name another.
            Direct = F.Url;
            if (++P.Failures == 3)
            {
                SDL_snprintf(F.Why, sizeof(F.Why), "%s", Done->Error.c_str());
                Go = false;
                break;
            }
            P.RetryAt = Now + 2000;
        }
        while (!Pieces.empty() && !Pieces.front().Transfer && (Sint64)Pieces.front().Data.size() == Pieces.front().Length)
        {
            if (!F.Append(Pieces.front().Data.data(), Pieces.front().Data.size()))
                return false;
            Pieces.pop_front();
        }
        F.Pump();
        SDL_Delay(10);
    }
    // What arrived of the next piece is kept too.
    if (!Pieces.empty() && !F.Append(Pieces.front().Data.data(), Pieces.front().Data.size()))
        return false;
    if (SetupQuit)
        SDL_snprintf(F.Why, sizeof(F.Why), "Stopped");
    return Go && !SetupQuit && !F.Expired();
}

// One stream from F.Have to the end of the file. NoResume is set when the server can't send it from there.
static bool DownloadRest(FFetch& F, bool& NoResume)
{
    Sint64 From = F.Have;
    FHttpTransfer Transfer(ArchiveRequest(F.Url, From, [&F](const char* Data, size_t Count)
    {
        F.Count(Count);
        return F.Append(Data, Count) && !SetupQuit;
    }));
    // The window answers while no data arrives too, and closing it stops the transfer.
    while (!Transfer.Poll() && !SetupQuit && !F.Expired())
    {
        F.Pump();
        Transfer.Wait(100);
    }
    // The server has nothing past the end of a file that is already complete.
    bool Ok = Transfer.Ok() || (From > 0 && (!F.Size || From >= F.Size) && Transfer.Status == 416);
    NoResume = !Ok && Transfer.RangeRefused;
    if (!Ok && (SetupQuit || !F.Why[0]))
        SDL_snprintf(F.Why, sizeof(F.Why), "%s", SetupQuit ? "Stopped" : Transfer.Error.c_str());
    return Ok;
}

// The stream after the pieces is for a file of unknown size and servers without ranges.
static bool Download(FFetch& F, bool& NoResume)
{
    NoResume = false;
    return DownloadPieces(F) && ((F.Size && F.Have == F.Size) || DownloadRest(F, NoResume));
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

// Downloads Url into the .part at Path, Have bytes of which are already there.
static bool Fetch(FInstall& I, const char* Url, Sint64 Size, const std::string& Path, Sint64& Have)
{
    I.Size = Size;
    I.Done = I.Drawn = Have;
    I.Draw();
    if (Size && Have == Size)
        return true;
    for (int Stalled = 0; ; )
    {
        FFetch F = { Url, Size, AppendPart(Path), Have, &I };
        if (!F.File)
            return I.Fail("Couldn't write the download of %s. Is the device out of storage?");
        bool NoResume;
        bool Ok = Download(F, NoResume);
        if (!SDL_CloseIO(F.File))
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
            return true;
        if (Stalled == 3)
        {
            SDL_snprintf(I.Err, sizeof(I.Err), "Couldn't download %s:\n%s\n\nDownloading again goes on where it stopped.", Url, F.Why);
            return false;
        }
        SDL_Delay(2000);
    }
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

    I.Verb = "Downloading the full game";
    if (!Fetch(I, Url, Size, Path, Have))
        return false;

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
static Sint64 SecondsLeft(FInstall& I, const char* Url, Sint64 Size, float BarFrom)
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
    // The redirect to the archive's server alone can take seconds, which says nothing about the rate after it.
    Uint64 Now = SDL_GetTicks();
    FFetch F = { Url, Size, AppendPart(Path), Have, NULL, 8000, Now, Now, 0, BarFrom, 0.5f };
    if (!F.File)
        return SDL_MAX_SINT64;
    bool NoResume;
    Download(F, NoResume);
    SDL_CloseIO(F.File);
    if (NoResume)
        SDL_RemovePath(Path.c_str());
    // Every connection counts, also what arrived of pieces that didn't make it into the file.
    Sint64 Left = SDL_max(Size - FileSize(Path), (Sint64)0);
    return F.Received > 0 && !NoResume ? Left * (Sint64)(SDL_GetTicks() - F.FirstByte) / 1000 / F.Received : SDL_MAX_SINT64;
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
        Sint64 Zip = SecondsLeft(I, Sources[0].Url, Sources[0].Size, 0.0f);
        if (Zip && !SetupQuit && SecondsLeft(I, Sources[1].Url, Sources[1].Size, 0.5f) < Zip)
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
    if (!Fetch(I, I.Src, D.Size, Path, Have))
        return false;

    SDL_IOStream* File = SDL_IOFromFile(Path.c_str(), "rb");
    if (!File)
        return I.Fail("Couldn't read the download of %s.");
    I.Size = Have;
    I.Done = I.Drawn = 0;
    bool Ok = !D.Size || Have == D.Size;
    if (Ok && D.Sha256[0])
    {
        I.Verb = "Checking the download";
        char Hex[65];
        bool Read = HashFile(I, File, FDigest::Sha256, Hex);
        if (!Read && !SetupQuit)
        {
            SDL_CloseIO(File);
            return I.Fail("Couldn't read the download of %s.");
        }
        Ok = Read && SDL_strcasecmp(Hex, D.Sha256) == 0;
        I.Done = I.Drawn = 0;
    }
    if (Ok)
    {
        I.Verb = "Unpacking the game content";
        Ok = SDL_SeekIO(File, 0, SDL_IO_SEEK_SET) == 0 && D.Unpack(File, I);
        SDL_CloseIO(File);
        // A failed unpack keeps a checked download, as it is the disk that ran out.
        if (Ok || !D.Sha256[0])
            SDL_RemovePath(Path.c_str());
        return Ok;
    }
    SDL_CloseIO(File);
    // A closed window stopped the check, which says nothing about the file.
    if (SetupQuit)
        return false;
    SDL_RemovePath(Path.c_str());
    return I.Fail("%s is not the published game content, its size or SHA-256 does not match.");
}
