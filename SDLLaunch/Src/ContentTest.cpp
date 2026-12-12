// Checks which archive paths the content setup accepts and unpacks the zip given as the first argument
// into the folder given as the second. Tools/ContentTest.cmake builds the zip and compares the result.
// It also unpacks an ISO image like the retail DVD, with a package compressed as .uz2 in CD1/Maps.

#include "SDLLaunchContent.h"

#pragma pack(push,8)
#include <zlib.h>
#pragma pack(pop)

static void Le32(uint8_t* P, uint32_t V)
{
    for (int i = 0; i < 4; i++)
        P[i] = (uint8_t)(V >> 8 * i);
}

// A Joliet directory record with the name in UCS-2 big endian. An empty name and \1 stand for . and ..
static int Record(uint8_t* At, uint32_t Sector, uint32_t Size, bool Dir, const char* Name)
{
    int NameLen = Name[0] > 1 ? 2 * (int)SDL_strlen(Name) : 1;
    At[0] = (uint8_t)(33 + NameLen + (NameLen % 2 == 0));
    Le32(At + 2, Sector);
    Le32(At + 10, Size);
    At[25] = Dir ? 2 : 0;
    At[32] = (uint8_t)NameLen;
    for (int i = 0; Name[0] > 1 && Name[i]; i++)
        At[34 + 2 * i] = (uint8_t)Name[i];
    if (NameLen == 1)
        At[33] = (uint8_t)Name[0];
    return At[0];
}

static std::vector<uint8_t> MakeIso(const std::string& Package)
{
    // Two chunks, like the 32 KB ones of the retail files.
    std::string Uz2;
    size_t Chunk = Package.size() / 2 + 1;
    for (size_t Pos = 0; Pos < Package.size(); Pos += Chunk)
    {
        size_t Len = SDL_min(Package.size() - Pos, Chunk);
        uLongf Packed = compressBound((uLong)Len);
        std::vector<uint8_t> Hdr(8 + Packed);
        compress(Hdr.data() + 8, &Packed, (const Bytef*)Package.data() + Pos, (uLong)Len);
        Le32(Hdr.data(), (uint32_t)Packed);
        Le32(Hdr.data() + 4, (uint32_t)Len);
        Uz2.append((const char*)Hdr.data(), 8 + Packed);
    }
    const uint32_t Root = 19, Cd = 20, Maps = 21, Data = 22;
    std::vector<uint8_t> Iso((Data + 1) * 2048 + Uz2.size());
    uint8_t* S = Iso.data();
    for (uint32_t Desc = 16; Desc <= 18; Desc++)
        SDL_memcpy(S + Desc * 2048 + 1, "CD001", 5);
    S[16 * 2048] = 1;
    S[17 * 2048] = 2;
    SDL_memcpy(S + 17 * 2048 + 88, "%/E", 3);
    Record(S + 17 * 2048 + 156, Root, 2048, true, "");
    S[18 * 2048] = 255;
    uint8_t* R = S + Root * 2048;
    R += Record(R, Root, 2048, true, "");
    R += Record(R, Root, 2048, true, "\1");
    Record(R, Cd, 2048, true, "CD1");
    R = S + Cd * 2048;
    R += Record(R, Cd, 2048, true, "");
    R += Record(R, Root, 2048, true, "\1");
    R += Record(R, Maps, 2048, true, "Maps");
    Record(R, Data, 1, false, "System;1");
    R = S + Maps * 2048;
    R += Record(R, Maps, 2048, true, "");
    R += Record(R, Cd, 2048, true, "\1");
    Record(R, Data, (uint32_t)Uz2.size(), false, "c.ut2.uz2;1");
    SDL_memcpy(S + Data * 2048, Uz2.data(), Uz2.size());
    return Iso;
}

static bool Maps(const FInstall& I, const char* Rel, const char* Expected)
{
    char Dest[1024] = "";
    bool Taken = ContentPath(I, Rel, Dest, sizeof(Dest));
    std::string Want = Expected ? std::string(I.Root) + Expected : "";
    bool Ok = Expected ? Taken && Want == Dest : !Taken;
    if (!Ok)
        SDL_Log("%s gave %s", Rel, Taken ? Dest : "nothing");
    return Ok;
}

int main(int argc, char** argv)
{
    if (argc != 3)
        return 2;
    FInstall I = {};
    I.Src = argv[1];
    I.Root = argv[2];
    I.Verb = "Unpacking";
    bool Ok = Maps(I, "Maps/a.ut2", "/Maps/a.ut2")
        && Maps(I, "UT2004/Maps/a.ut2", "/Maps/a.ut2")
        && Maps(I, "ut2004/textures/Sub/b.utx", "/Textures/Sub/b.utx")
        && Maps(I, "Maps/", NULL)
        && Maps(I, "System/Core.u", NULL)
        && Maps(I, "UT2004/System/Maps/a.ut2", NULL)
        && Maps(I, "Maps/../System/a.ut2", NULL)
        && Maps(I, "MapsExtra/a.ut2", NULL);
    // A download writes only the listed retail files.
    FExpectedFiles Retail = { { "maps/a.ut2", { { 1, "" } } } };
    I.Expected = &Retail;
    Ok = Ok && Maps(I, "UT2004/maps/A.ut2", "/Maps/A.ut2") && Maps(I, "Maps/b.ut2", NULL);
    I.Expected = NULL;
    SDL_IOStream* Zip = SDL_IOFromFile(I.Src, "rb");
    if (Ok && !(Zip && UnpackArchive(Zip, I) && I.Files == 2))
    {
        SDL_Log("Unzip wrote %d files: %s", I.Files, I.Err);
        Ok = false;
    }
    if (Zip)
        SDL_CloseIO(Zip);

    std::string Package(100000, 0);
    for (size_t i = 0; i < Package.size(); i++)
        Package[i] = (char)(i * i >> 7);
    std::vector<uint8_t> Iso = MakeIso(Package);
    SDL_IOStream* Image = SDL_IOFromConstMem(Iso.data(), Iso.size());
    I.Files = 0;
    if (Ok && !(UnpackArchive(Image, I) && I.Files == 1))
    {
        SDL_Log("The ISO gave %d files: %s", I.Files, I.Err);
        Ok = false;
    }
    SDL_CloseIO(Image);
    std::string Unpacked = std::string(I.Root) + "/Maps/c.ut2";
    size_t Len = 0;
    void* Got = SDL_LoadFile(Unpacked.c_str(), &Len);
    if (Ok && !(Got && Len == Package.size() && SDL_memcmp(Got, Package.data(), Len) == 0))
    {
        SDL_Log("%s was unpacked with other content", Unpacked.c_str());
        Ok = false;
    }
    SDL_free(Got);
    return Ok ? 0 : 1;
}
