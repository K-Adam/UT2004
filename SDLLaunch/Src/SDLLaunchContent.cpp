#include "SDLLaunchContent.h"

#pragma pack(push,8)
#include <zlib.h>
#if UT_IOS
#include <CoreFoundation/CoreFoundation.h>
#endif
#pragma pack(pop)

static SDL_Window* SetupWindow = NULL;
static SDL_Renderer* SetupRenderer = NULL;
bool SetupQuit = false;

// Their windows are the whole screen.
#if UT_MOBILE || defined(__SWITCH__)
static const int SetupWidth = 0, SetupHeight = 0, SetupTextRows = 270;
#ifdef __SWITCH__
// SDL's Switch video sets up EGL only for a window made for OpenGL, which the renderer needs.
static const SDL_WindowFlags SetupFlags = SDL_WINDOW_FULLSCREEN | SDL_WINDOW_OPENGL;
// The pads cancel. AskSetup and PollServerScreen hold their own references.
static const SDL_InitFlags SetupSubsystems = SDL_INIT_VIDEO | SDL_INIT_GAMEPAD;
#else
static const SDL_WindowFlags SetupFlags = SDL_WINDOW_FULLSCREEN | MobileWindowFlags;
static const SDL_InitFlags SetupSubsystems = SDL_INIT_VIDEO;
#endif
#elif UT_UWP
// A packaged app's one window fills the screen whatever size it asks for.
static const int SetupWidth = 800, SetupHeight = 180, SetupTextRows = 270;
static const SDL_WindowFlags SetupFlags = 0;
static const SDL_InitFlags SetupSubsystems = SDL_INIT_VIDEO;
#else
static const int SetupWidth = 800, SetupHeight = 180, SetupTextRows = 90;
static const SDL_WindowFlags SetupFlags = 0;
static const SDL_InitFlags SetupSubsystems = SDL_INIT_VIDEO;
#endif

static bool SetupCanceled = false;
// Empty while the screen shows a step that can't be canceled.
static SDL_FRect CancelRect;

static void Cancel()
{
    if (!SetupQuit && CancelRect.w > 0)
        SetupQuit = SetupCanceled = true;
}

void PumpSetup()
{
    SDL_Event E;
    while (SDL_PollEvent(&E))
    {
        if (SetupRenderer)
            SDL_ConvertEventToRenderCoordinates(SetupRenderer, &E);
        // A close after Cancel still quits.
        if (E.type == SDL_EVENT_QUIT)
        {
            SetupQuit = true;
            SetupCanceled = false;
        }
        else if (E.type == SDL_EVENT_KEY_DOWN && (E.key.key == SDLK_ESCAPE || E.key.key == SDLK_AC_BACK))
            Cancel();
        else if (E.type == SDL_EVENT_MOUSE_BUTTON_UP)
        {
            SDL_FPoint P = { E.button.x, E.button.y };
            if (SDL_PointInRectFloat(&P, &CancelRect))
                Cancel();
        }
#if __SWITCH__
        else if (E.type == SDL_EVENT_GAMEPAD_ADDED)
            SDL_OpenGamepad(E.gdevice.which);
        // B by position, as in AskSetup.
        else if (E.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN && E.gbutton.button == SDL_GAMEPAD_BUTTON_SOUTH)
            Cancel();
#endif
    }
}

bool TakeCancel()
{
    if (!SetupCanceled)
        return false;
    SetupQuit = SetupCanceled = false;
    return true;
}

static bool OpenSetupScreen()
{
    if (!SetupWindow && SDL_Init(SetupSubsystems)
        && !SDL_CreateWindowAndRenderer("UT2004", SetupWidth, SetupHeight, SetupFlags, &SetupWindow, &SetupRenderer))
    {
        SDL_Log("No setup screen: %s", SDL_GetError());
        SDL_QuitSubSystem(SetupSubsystems);
    }
    return SetupRenderer != NULL;
}

// Shared by the unpack and install steps, so the screen doesn't flicker between them.
void DrawProgress(const char* Label, float Fraction, bool Cancelable)
{
    bool Open = OpenSetupScreen();
    PumpSetup();
    CancelRect = {};
    if (!Open)
        return;
    int W, H;
    SDL_GetCurrentRenderOutputSize(SetupRenderer, &W, &H);
    SDL_FRect Back = { W * 0.1f, H * 0.48f, W * 0.8f, H * 0.04f };
    SDL_FRect Bar = Back;
    Bar.w *= SDL_clamp(Fraction, 0.0f, 1.0f);
    SDL_SetRenderDrawColor(SetupRenderer, 0, 0, 0, 255);
    SDL_RenderClear(SetupRenderer);
    SDL_SetRenderDrawColor(SetupRenderer, 60, 60, 60, 255);
    SDL_RenderFillRect(SetupRenderer, &Back);
    SDL_SetRenderDrawColor(SetupRenderer, 40, 120, 230, 255);
    SDL_RenderFillRect(SetupRenderer, &Bar);
    // The debug font is 8 pixels, whole multiples keep it sharp.
    float Scale = SDL_max(1.0f, SDL_floorf((float)H / SetupTextRows));
    float Char = SDL_DEBUG_TEXT_FONT_CHARACTER_SIZE;
    SDL_SetRenderScale(SetupRenderer, Scale, Scale);
    SDL_SetRenderDrawColor(SetupRenderer, 220, 220, 220, 255);
    SDL_RenderDebugText(SetupRenderer, (W / Scale - SDL_strlen(Label) * Char) / 2, Back.y / Scale - 2 * Char, Label);
    if (Cancelable)
    {
#if __SWITCH__
        static const char Text[] = "B  Cancel";
#else
        static const char Text[] = "Cancel";
#endif
        float TextW = (sizeof(Text) - 1) * Char;
        SDL_FRect Box = { (W / Scale - TextW) / 2 - Char, (Back.y + Back.h) / Scale + 2 * Char, TextW + 2 * Char, 3 * Char };
        SDL_RenderRect(SetupRenderer, &Box);
        SDL_RenderDebugText(SetupRenderer, Box.x + Char, Box.y + Char, Text);
        CancelRect = { Box.x * Scale, Box.y * Scale, Box.w * Scale, Box.h * Scale };
    }
    SDL_SetRenderScale(SetupRenderer, 1.0f, 1.0f);
    SDL_RenderPresent(SetupRenderer);
}

void CloseSetupScreen()
{
    if (!SetupWindow)
        return;
    CancelRect = {};
    SDL_DestroyRenderer(SetupRenderer);
    SDL_DestroyWindow(SetupWindow);
    SetupRenderer = NULL;
    SetupWindow = NULL;
    SDL_QuitSubSystem(SetupSubsystems);
}

#if __SWITCH__
// The error applet, the only system dialog, has a single button.
SDL_GamepadButtonLabel AskSetup(const char* const* Lines, int Count)
{
    SDL_GamepadButtonLabel Answer = SDL_GAMEPAD_BUTTON_LABEL_UNKNOWN;
    if (!OpenSetupScreen() || !SDL_InitSubSystem(SDL_INIT_GAMEPAD))
        return Answer;
    size_t Longest = 1;
    for (int i = 0; i < Count; i++)
        Longest = SDL_max(Longest, SDL_strlen(Lines[i]));
    float Char = SDL_DEBUG_TEXT_FONT_CHARACTER_SIZE;
    while (Answer == SDL_GAMEPAD_BUTTON_LABEL_UNKNOWN && !SetupQuit)
    {
        // Docking changes the size.
        int W, H;
        SDL_GetCurrentRenderOutputSize(SetupRenderer, &W, &H);
        float Scale = SDL_max(1.0f, SDL_floorf(SDL_min((float)H / SetupTextRows, W * 0.9f / (Longest * Char))));
        SDL_SetRenderDrawColor(SetupRenderer, 0, 0, 0, 255);
        SDL_RenderClear(SetupRenderer);
        SDL_SetRenderScale(SetupRenderer, Scale, Scale);
        SDL_SetRenderDrawColor(SetupRenderer, 220, 220, 220, 255);
        float X = (W / Scale - Longest * Char) / 2, Y = (H / Scale - Count * 2 * Char) / 2;
        for (int i = 0; i < Count; i++)
            SDL_RenderDebugText(SetupRenderer, X, Y + i * 2 * Char, Lines[i]);
        SDL_SetRenderScale(SetupRenderer, 1.0f, 1.0f);
        SDL_RenderPresent(SetupRenderer);

        SDL_Event E;
        if (!SDL_WaitEventTimeout(&E, 250))
            continue;
        if (E.type == SDL_EVENT_QUIT)
            SetupQuit = true;
        else if (E.type == SDL_EVENT_GAMEPAD_ADDED)
        {
            // A new pad reports the buttons already held as presses, such as the A that closed the dialog before.
            SDL_OpenGamepad(E.gdevice.which);
            SDL_UpdateGamepads();
            SDL_FlushEvent(SDL_EVENT_GAMEPAD_BUTTON_DOWN);
        }
        // SDL does not know the Switch's own pads as Nintendo ones, so their labels would be Xbox ones by position.
        else if (E.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN && E.gbutton.button == SDL_GAMEPAD_BUTTON_EAST)
            Answer = SDL_GAMEPAD_BUTTON_LABEL_A;
        else if (E.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN && E.gbutton.button == SDL_GAMEPAD_BUTTON_SOUTH)
            Answer = SDL_GAMEPAD_BUTTON_LABEL_B;
        else if (E.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN && E.gbutton.button == SDL_GAMEPAD_BUTTON_NORTH)
            Answer = SDL_GAMEPAD_BUTTON_LABEL_X;
    }
    // Closes the pads it opened, the engine opens its own.
    SDL_QuitSubSystem(SDL_INIT_GAMEPAD);
    return Answer;
}

bool PollServerScreen()
{
    static bool Pads = false;
    if (!OpenSetupScreen())
        return false;
    if (!Pads)
        Pads = SDL_InitSubSystem(SDL_INIT_GAMEPAD);
    bool Stop = false;
    SDL_Event E;
    while (SDL_PollEvent(&E))
    {
        if (E.type == SDL_EVENT_QUIT)
            Stop = true;
        else if (E.type == SDL_EVENT_GAMEPAD_ADDED)
            SDL_OpenGamepad(E.gdevice.which);
        // B by position, as in AskSetup, or Plus.
        else if (E.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN && (E.gbutton.button == SDL_GAMEPAD_BUTTON_SOUTH || E.gbutton.button == SDL_GAMEPAD_BUTTON_START))
            Stop = true;
    }
    return Stop;
}

void DrawServerScreen(const char* const* Lines, int Count)
{
    if (!SetupRenderer)
        return;
    int W, H;
    SDL_GetCurrentRenderOutputSize(SetupRenderer, &W, &H);
    float Scale = SDL_max(1.0f, SDL_floorf((float)H / SetupTextRows));
    float Char = SDL_DEBUG_TEXT_FONT_CHARACTER_SIZE;
    int Rows = (int)(H / Scale / (Char + 2)) - 3;
    SDL_SetRenderDrawColor(SetupRenderer, 0, 0, 0, 255);
    SDL_RenderClear(SetupRenderer);
    SDL_SetRenderScale(SetupRenderer, Scale, Scale);
    SDL_SetRenderDrawColor(SetupRenderer, 40, 120, 230, 255);
    SDL_RenderDebugText(SetupRenderer, Char, Char, "UT2004 dedicated server        B  Stop server");
    SDL_SetRenderDrawColor(SetupRenderer, 220, 220, 220, 255);
    int First = SDL_max(0, Count - Rows);
    for (int i = First; i < Count; i++)
        SDL_RenderDebugText(SetupRenderer, Char, Char * 3 + (i - First) * (Char + 2), Lines[i]);
    SDL_SetRenderScale(SetupRenderer, 1.0f, 1.0f);
    SDL_RenderPresent(SetupRenderer);
}
#endif

void FInstall::Draw()
{
    char Label[128];
    if (Size > 0)
        SDL_snprintf(Label, sizeof(Label), "%s  %d / %d MB", Verb, (int)(Done >> 20), (int)(Size >> 20));
    else
        SDL_snprintf(Label, sizeof(Label), "%s  %d MB", Verb, (int)(Done >> 20));
    DrawProgress(Label, Size > 0 ? (float)Done / Size : 0.0f, true);
}

void FInstall::Progress(Sint64 Bytes)
{
    Done += Bytes;
    if (Done - Drawn >= (1 << 20))
    {
        Drawn = Done;
        Draw();
    }
}

bool FInstall::Fail(const char* Fmt)
{
    SDL_snprintf(Err, sizeof(Err), Fmt, Src);
    return false;
}

bool FInstall::WriteFailed()
{
    Full = true;
    return Fail("Couldn't write the content of %s. Is the device out of storage?");
}

bool FInstall::FoundContent()
{
    return Files || Fail("No Animations, Maps, Music, Sounds, StaticMeshes or Textures folders were found in %s.");
}

static const char* ContentDirs[] = { "Animations", "Maps", "Music", "Sounds", "StaticMeshes", "Textures" };

std::string ContentKey(const char* S)
{
    std::string Out(S);
    for (char& C : Out)
        C = (char)SDL_tolower((unsigned char)C);
    return Out;
}

bool LoadExpected(const char* IniPath, FExpectedFiles& Files)
{
    char* Text = (char*)SDL_LoadFile(IniPath, NULL);
    if (!Text)
        return false;
    bool Stock = false, Other = false;
    char* Save = NULL;
    for (char* Line = SDL_strtok_r(Text, "\r\n", &Save); Line; Line = SDL_strtok_r(NULL, "\r\n", &Save))
    {
        if (Line[0] == '[')
        {
            Stock = SDL_strcmp(Line, "[Stock]") == 0;
            Other = SDL_strcmp(Line, "[Files]") == 0;
            continue;
        }
        char* Eq = SDL_strchr(Line, '=');
        if (!Eq)
            continue;
        *Eq = 0;
        long long Size;
        char Md5[64], Path[512];
        // [Stock] is GUID=size md5 path, [Files] is path=size md5.
        if (Stock && SDL_sscanf(Eq + 1, "%lld %63s %511s", &Size, Md5, Path) == 3)
            Files[ContentKey(Path)].push_back({ Size, Md5 });
        else if (Other && SDL_sscanf(Eq + 1, "%lld %63s", &Size, Md5) == 2)
            Files[ContentKey(Line)].push_back({ Size, Md5 });
    }
    SDL_free(Text);
    return !Files.empty();
}

#if UT_IOS
void ExcludeFromBackup(const char* Path)
{
    CFURLRef Url = CFURLCreateFromFileSystemRepresentation(NULL, (const UInt8*)Path, SDL_strlen(Path), true);
    if (Url)
    {
        CFURLSetResourcePropertyForKey(Url, kCFURLIsExcludedFromBackupKey, kCFBooleanTrue, NULL);
        CFRelease(Url);
    }
}

// The flag on a folder covers what is put into it later. It is set again on each start, as a folder replaced in the
// Files app loses it. Folders are not made here, or copying an install's folders in would ask to keep both.
void ExcludeContentFromBackup()
{
    const char* Home = SDL_getenv("HOME");
    if (!Home)
        return;
    for (const char* Dir : ContentDirs)
    {
        char Path[1024];
        SDL_snprintf(Path, sizeof(Path), "%s/Documents/%s", Home, Dir);
        if (SDL_GetPathInfo(Path, NULL))
            ExcludeFromBackup(Path);
    }
}
#endif

// Archives and folders come from anywhere, so only files inside the content folders are written.
// The folders may sit one level down, as in an archive of a whole game folder.
bool ContentPath(const FInstall& I, const char* Rel, char* Dest, size_t DestSize)
{
    if (SDL_strstr(Rel, ".."))
        return false;
    for (int Level = 0; Level < 2 && Rel; Level++)
    {
        for (const char* Dir : ContentDirs)
        {
            size_t Len = SDL_strlen(Dir);
            if (SDL_strncasecmp(Rel, Dir, Len) == 0 && Rel[Len] == '/' && Rel[Len + 1])
            {
                // The engine looks the folders up by these names.
                SDL_snprintf(Dest, DestSize, "%s/%s%s", I.Root, Dir, Rel + Len);
                return !I.Expected || I.Expected->count(ContentKey(Dest + SDL_strlen(I.Root) + 1));
            }
        }
        Rel = SDL_strchr(Rel, '/');
        if (Rel)
            Rel++;
    }
    return false;
}

std::vector<std::string>* CreatedFiles;

SDL_IOStream* CreateContentFile(const char* Dest)
{
    if (CreatedFiles)
        CreatedFiles->push_back(Dest);
    char Dir[1024];
    SDL_strlcpy(Dir, Dest, sizeof(Dir));
    *SDL_strrchr(Dir, '/') = 0;
    SDL_CreateDirectory(Dir);
    return SDL_IOFromFile((std::string(Dest) + ".part").c_str(), "wb");
}

bool FinishContentFile(SDL_IOStream* File, const char* Dest, bool Ok)
{
    std::string Part = std::string(Dest) + ".part";
    if (SDL_CloseIO(File) && Ok && SDL_RenamePath(Part.c_str(), Dest))
        return true;
    SDL_RemovePath(Part.c_str());
    return false;
}

static uint32_t Le16(const uint8_t* P) { return P[0] | P[1] << 8; }
static uint32_t Le32(const uint8_t* P) { return Le16(P) | (uint32_t)Le16(P + 2) << 16; }
static uint64_t Le64(const uint8_t* P) { return Le32(P) | (uint64_t)Le32(P + 4) << 32; }

static bool ReadAt(SDL_IOStream* Zip, void* Out, size_t N, Sint64 Offset)
{
    return !SetupQuit && SDL_SeekIO(Zip, Offset, SDL_IO_SEEK_SET) == Offset && SDL_ReadIO(Zip, Out, N) == N;
}

// Writes one zip entry, stored or deflated, to Dest.
static bool UnzipEntry(SDL_IOStream* Zip, FInstall& I, Sint64 Offset, Sint64 CSize, int Method, const char* Dest)
{
    static uint8_t In[1 << 16], Out[1 << 18];
    SDL_IOStream* File = CreateContentFile(Dest);
    if (!File)
        return I.WriteFailed();
    z_stream Z = {};
    bool Ok = Method == 0 || inflateInit2(&Z, -MAX_WBITS) == Z_OK;
    bool Inflating = Ok && Method == 8;
    bool WriteOk = true;
    for (Sint64 Left = CSize; Ok && WriteOk; )
    {
        if (!Z.avail_in)
        {
            if (!Left)
            {
                // Stored data ends with its size, a deflate stream has to reach its end marker first.
                Ok = Method == 0;
                break;
            }
            size_t N = (size_t)SDL_min(Left, (Sint64)sizeof(In));
            Ok = ReadAt(Zip, In, N, Offset);
            Offset += N;
            Left -= N;
            I.Progress(N);
            Z.next_in = In;
            Z.avail_in = (uInt)N;
            continue;
        }
        if (Method == 0)
        {
            WriteOk = SDL_WriteIO(File, In, Z.avail_in) == Z.avail_in;
            Z.avail_in = 0;
            continue;
        }
        Z.next_out = Out;
        Z.avail_out = sizeof(Out);
        int Ret = inflate(&Z, Z_NO_FLUSH);
        size_t Got = sizeof(Out) - Z.avail_out;
        Ok = Ret == Z_OK || Ret == Z_STREAM_END;
        WriteOk = SDL_WriteIO(File, Out, Got) == Got;
        if (Ret == Z_STREAM_END)
            break;
    }
    if (Inflating)
        inflateEnd(&Z);
    if (!FinishContentFile(File, Dest, Ok && WriteOk) && Ok)
        WriteOk = false;
    if (!WriteOk)
        return I.WriteFailed();
    return Ok || I.Fail("%s is damaged.");
}

static bool Unzip(SDL_IOStream* Zip, FInstall& I)
{
    Sint64 Size = SDL_GetIOSize(Zip);
    if (Size < 0)
        return I.Fail("%s can't be read as a local file, which zip archives need.");
    static uint8_t Tail[22 + 65535];
    Sint64 TailLen = SDL_min(Size, (Sint64)sizeof(Tail));
    if (!ReadAt(Zip, Tail, (size_t)TailLen, Size - TailLen))
        return I.Fail("Couldn't read %s.");
    Sint64 End = TailLen - 22;
    while (End >= 0 && Le32(Tail + End) != 0x06054b50)
        End--;
    if (End < 0)
        return I.Fail("%s is damaged.");
    uint64_t Count = Le16(Tail + End + 10), DirSize = Le32(Tail + End + 12), DirOffset = Le32(Tail + End + 16);
    uint8_t Zip64[56];
    if (End >= 20 && Le32(Tail + End - 20) == 0x07064b50)
    {
        if (!ReadAt(Zip, Zip64, sizeof(Zip64), Le64(Tail + End - 12)) || Le32(Zip64) != 0x06064b50)
            return I.Fail("%s is damaged.");
        Count = Le64(Zip64 + 32);
        DirSize = Le64(Zip64 + 40);
        DirOffset = Le64(Zip64 + 48);
    }
    if (DirOffset + DirSize > (uint64_t)Size)
        return I.Fail("%s is damaged.");
    uint8_t* Dir = (uint8_t*)SDL_malloc((size_t)DirSize);
    bool Ok = Dir && ReadAt(Zip, Dir, (size_t)DirSize, DirOffset);
    if (!Ok)
        I.Fail("Couldn't read %s.");
    const uint8_t* P = Dir;
    const uint8_t* DirEnd = Dir + DirSize;
    for (uint64_t i = 0; Ok && i < Count; i++)
    {
        if (P + 46 > DirEnd || Le32(P) != 0x02014b50 || P + 46 + Le16(P + 28) + Le16(P + 30) + Le16(P + 32) > DirEnd)
        {
            Ok = I.Fail("%s is damaged.");
            break;
        }
        int Flags = Le16(P + 8), Method = Le16(P + 10), NameLen = Le16(P + 28), ExtraLen = Le16(P + 30);
        uint64_t CSize = Le32(P + 20), USize = Le32(P + 24), Local = Le32(P + 42);
        // Zip64 moves the fields that overflowed into an extra record, in this order.
        const uint8_t* ExtraEnd = P + 46 + NameLen + ExtraLen;
        for (const uint8_t* E = P + 46 + NameLen; E + 4 <= ExtraEnd; E += 4 + Le16(E + 2))
        {
            if (Le16(E) != 0x0001)
                continue;
            const uint8_t* F = E + 4;
            const uint8_t* FEnd = SDL_min(E + 4 + Le16(E + 2), ExtraEnd);
            if (USize == 0xFFFFFFFF && F + 8 <= FEnd) { USize = Le64(F); F += 8; }
            if (CSize == 0xFFFFFFFF && F + 8 <= FEnd) { CSize = Le64(F); F += 8; }
            if (Local == 0xFFFFFFFF && F + 8 <= FEnd) Local = Le64(F);
        }
        char Name[1024];
        SDL_snprintf(Name, sizeof(Name), "%.*s", NameLen, (const char*)P + 46);
        // Some Windows tools write backslashes.
        for (char* C = Name; *C; C++)
            if (*C == '\\')
                *C = '/';
        P = ExtraEnd + Le16(P + 32);

        char Dest[1024];
        uint8_t LocalHdr[30];
        if (!Name[0] || Name[SDL_strlen(Name) - 1] == '/' || !ContentPath(I, Name, Dest, sizeof(Dest)))
            I.Progress(CSize);
        else if (Flags & 1)
            Ok = I.Fail("%s is encrypted.");
        else if (Method != 0 && Method != 8)
            Ok = I.Fail("%s uses a compression other than deflate.");
        else if (!ReadAt(Zip, LocalHdr, sizeof(LocalHdr), Local) || Le32(LocalHdr) != 0x04034b50)
            Ok = I.Fail("%s is damaged.");
        else
        {
            Ok = UnzipEntry(Zip, I, Local + 30 + Le16(LocalHdr + 26) + Le16(LocalHdr + 28), CSize, Method, Dest);
            I.Files++;
        }
    }
    SDL_free(Dir);
    return Ok;
}

// Packages on the retail discs are compressed in chunks, each an int32 compressed and uncompressed size and zlib data.
static bool UnUz2(SDL_IOStream* Iso, FInstall& I, Sint64 Offset, Sint64 Size, const char* Dest)
{
    static uint8_t In[1 << 17], Out[1 << 17];
    SDL_IOStream* File = CreateContentFile(Dest);
    if (!File)
        return I.WriteFailed();
    bool Ok = true, WriteOk = true;
    for (Sint64 End = Offset + Size; Ok && WriteOk && Offset < End; )
    {
        uint8_t Hdr[8];
        Ok = Offset + 8 <= End && ReadAt(Iso, Hdr, 8, Offset);
        uint32_t Packed = Ok ? Le32(Hdr) : 0, Unpacked = Ok ? Le32(Hdr + 4) : 0;
        Ok = Ok && Packed <= sizeof(In) && Unpacked <= sizeof(Out) && Offset + 8 + Packed <= End && ReadAt(Iso, In, Packed, Offset + 8);
        uLongf Got = Unpacked;
        Ok = Ok && uncompress(Out, &Got, In, Packed) == Z_OK && Got == Unpacked;
        WriteOk = !Ok || SDL_WriteIO(File, Out, Unpacked) == Unpacked;
        Offset += 8 + Packed;
        I.Progress(8 + Packed);
    }
    if (!FinishContentFile(File, Dest, Ok && WriteOk) && Ok)
        WriteOk = false;
    if (!WriteOk)
        return I.WriteFailed();
    return Ok || I.Fail("%s is damaged.");
}

static bool IsoFile(SDL_IOStream* Iso, FInstall& I, std::string Rel, Sint64 Offset, Sint64 Size)
{
    bool Uz2 = Rel.size() > 4 && SDL_strcasecmp(Rel.c_str() + Rel.size() - 4, ".uz2") == 0;
    if (Uz2)
        Rel.resize(Rel.size() - 4);
    char Dest[1024];
    if (!ContentPath(I, Rel.c_str(), Dest, sizeof(Dest)))
    {
        I.Progress(Size);
        return true;
    }
    I.Files++;
    // A stored zip entry is a plain copy.
    return Uz2 ? UnUz2(Iso, I, Offset, Size, Dest) : UnzipEntry(Iso, I, Offset, Size, 0, Dest);
}

// Walks a directory of the Joliet tree. Three levels reach the content folders on a multi disc DVD such as CD1/Maps.
static bool IsoDir(SDL_IOStream* Iso, FInstall& I, Sint64 Sector, Sint64 Size, const std::string& Path, int Depth)
{
    uint8_t Block[2048];
    for (Sint64 Pos = 0; Pos < Size; Pos += sizeof(Block))
    {
        if (!ReadAt(Iso, Block, sizeof(Block), Sector * 2048 + Pos))
            return I.Fail("Couldn't read %s.");
        // Records don't cross blocks, a zero length pads the rest of one.
        for (int R = 0; R + 33 < (int)sizeof(Block) && Block[R]; R += Block[R])
        {
            const uint8_t* Rec = Block + R;
            int NameLen = Rec[32];
            if (Rec[0] < 33 + NameLen || R + Rec[0] > (int)sizeof(Block))
                return I.Fail("%s is damaged.");
            // . and ..
            if (NameLen == 1 && Rec[33] <= 1)
                continue;
            if (Rec[25] & 0x80)
                return I.Fail("%s holds a file in several parts, which the setup can't read.");
            // UCS-2 big endian, up to the version suffix.
            std::string Name;
            for (int C = 0; C + 1 < NameLen; C += 2)
            {
                unsigned Code = Rec[33 + C] << 8 | Rec[34 + C];
                if (Code == ';')
                    break;
                if (Code < 0x80)
                    Name += (char)Code;
                else if (Code < 0x800)
                    Name += { (char)(0xC0 | Code >> 6), (char)(0x80 | (Code & 0x3F)) };
                else
                    Name += { (char)(0xE0 | Code >> 12), (char)(0x80 | (Code >> 6 & 0x3F)), (char)(0x80 | (Code & 0x3F)) };
            }
            bool Ok = !(Rec[25] & 2) ? IsoFile(Iso, I, Path + Name, Le32(Rec + 2) * (Sint64)2048, Le32(Rec + 10))
                : Depth >= 3 || IsoDir(Iso, I, Le32(Rec + 2), Le32(Rec + 10), Path + Name + "/", Depth + 1);
            if (!Ok)
                return false;
        }
    }
    return true;
}

// Only the Joliet names keep the case and length of the retail file names.
static bool UnIso(SDL_IOStream* Iso, FInstall& I)
{
    uint8_t Desc[2048];
    for (Sint64 Sector = 16; ReadAt(Iso, Desc, sizeof(Desc), Sector * 2048) && SDL_memcmp(Desc + 1, "CD001", 5) == 0 && Desc[0] != 255; Sector++)
        if (Desc[0] == 2 && Desc[88] == '%' && Desc[89] == '/' && (Desc[90] == '@' || Desc[90] == 'C' || Desc[90] == 'E'))
            return IsoDir(Iso, I, Le32(Desc + 158), Le32(Desc + 166), "", 1);
    return I.Fail("%s has no Joliet file names, which the setup needs.");
}

bool UnpackArchive(SDL_IOStream* Archive, FInstall& I)
{
    uint8_t Magic[5];
    if (ReadAt(Archive, Magic, 4, 0) && SDL_memcmp(Magic, "PK\3\4", 4) == 0)
        return Unzip(Archive, I);
    if (ReadAt(Archive, Magic, 5, 32769) && SDL_memcmp(Magic, "CD001", 5) == 0)
        return UnIso(Archive, I);
    return I.Fail("%s is not a .zip or .iso archive.");
}

bool UnpackFile(FInstall& I)
{
    SDL_IOStream* Archive = SDL_IOFromFile(I.Src, "rb");
    if (!Archive)
        return I.Fail("Couldn't open %s.");
    I.Size = SDL_GetIOSize(Archive);
    I.Done = I.Drawn = 0;
    I.Draw();
    bool Ok = UnpackArchive(Archive, I);
    SDL_CloseIO(Archive);
    return Ok;
}
