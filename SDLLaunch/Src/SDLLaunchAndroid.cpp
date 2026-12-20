#include <time.h>  // dodging a macro clash with Unix C runtime headers...

#include "SDLLaunchPrivate.h"
#include "TarXz.h"

#pragma pack(push,8)
#include <jni.h>
#pragma pack(pop)
#include <errno.h>
#include <poll.h>
#include <unistd.h>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

// Android has one window, so SDLDrv takes this one over and the logo stays up until the game draws.
// It gets the GL ES 3 context OpenGLDrv asks for, so the window's EGL config suits that one too.
void InitSplash(const TCHAR *filename)
{
    // SDL takes a relative path on Android as one in the app's internal storage, not the working folder.
    TArray<BYTE> Data;
    SDL_Surface *image = filename && appLoadFileToArray(Data, filename) ? SDL_LoadSurface_IO(SDL_IOFromConstMem(Data.GetData(), Data.Num()), true) : NULL;
    if (image == NULL || !SDL_Init(SDL_INIT_VIDEO))
    {
        SDL_DestroySurface(image);
        return;
    }
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 0);
    // SDLDrv destroys the renderer when it adopts the window.
    SDL_Window *window = NULL;
    SDL_Renderer *renderer = NULL;
    if (SDL_CreateWindowAndRenderer("UT2004", 0, 0, SDL_WINDOW_OPENGL | SDL_WINDOW_FULLSCREEN, &window, &renderer))
    {
        SDL_Texture *texture = SDL_CreateTextureFromSurface(renderer, image);
        int w, h;
        SDL_GetCurrentRenderOutputSize(renderer, &w, &h);
        float scale = SDL_min(0.6f * w / image->w, 0.6f * h / image->h);
        SDL_FRect dest = { (w - image->w * scale) / 2, (h - image->h * scale) / 2, image->w * scale, image->h * scale };
        SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
        SDL_RenderClear(renderer);
        SDL_RenderTexture(renderer, texture, NULL, &dest);
        SDL_RenderPresent(renderer);
        SDL_DestroyTexture(texture);
    }
    SDL_DestroySurface(image);
}

bool AndroidFail(const char* Fmt, const char* Arg)
{
    char Msg[1024];
    SDL_snprintf(Msg, sizeof(Msg), Fmt, Arg);
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "UT2004", Msg, NULL);
    return false;
}

// Decodes the APK asset <Rel>.xz into Dest.
static bool ExtractAsset(const char* Rel, const char* Dest, lzma_stream& Strm)
{
    static uint8_t InBuf[1 << 16], OutBuf[1 << 18];
    char Path[1024];
    SDL_snprintf(Path, sizeof(Path), "%s.xz", Rel);
    // A relative path is looked up in the APK assets.
    SDL_IOStream* In = SDL_IOFromFile(Path, "rb");
    if (!In)
        return false;
    SDL_strlcpy(Path, Dest, sizeof(Path));
    *SDL_strrchr(Path, '/') = 0;
    SDL_CreateDirectory(Path);
    SDL_IOStream* Out = SDL_IOFromFile(Dest, "wb");
    bool Ok = Out && lzma_stream_decoder(&Strm, UINT64_MAX, 0) == LZMA_OK;
    Strm.avail_in = 0;
    lzma_ret Ret = LZMA_OK;
    while (Ok && Ret != LZMA_STREAM_END)
    {
        if (Strm.avail_in == 0)
        {
            Strm.next_in = InBuf;
            Strm.avail_in = SDL_ReadIO(In, InBuf, sizeof(InBuf));
        }
        Strm.next_out = OutBuf;
        Strm.avail_out = sizeof(OutBuf);
        Ret = lzma_code(&Strm, Strm.avail_in ? LZMA_RUN : LZMA_FINISH);
        size_t Got = sizeof(OutBuf) - Strm.avail_out;
        Ok = (Ret == LZMA_OK || Ret == LZMA_STREAM_END) && SDL_WriteIO(Out, OutBuf, Got) == Got;
    }
    SDL_CloseIO(In);
    if (Out && !SDL_CloseIO(Out))
        Ok = false;
    return Ok;
}

// A stamp says the files before it are complete. Without the sync, a power loss can keep the stamp and lose their data.
static void SaveStamp(const char* Path, const char* Text)
{
    sync();
    SDL_SaveFile(Path, Text, SDL_strlen(Text));
}

// The engine reads its files with fopen, which can't see into the APK, so the ones a new APK changed are unpacked.
bool ExtractAssets(const char* Root)
{
    char* Manifest = (char*)SDL_LoadFile("manifest.txt", NULL);
    if (!Manifest || !*Manifest)
        return AndroidFail("The APK has no %s, it was built without assets.", "manifest.txt");

    char StampPath[1024];
    SDL_snprintf(StampPath, sizeof(StampPath), "%s/assets.stamp", Root);
    char* Stamp = (char*)SDL_LoadFile(StampPath, NULL);
    if (Stamp && SDL_strcmp(Stamp, Manifest) == 0)
    {
        SDL_free(Stamp);
        SDL_free(Manifest);
        return true;
    }

    // Each line is "<content hash> <file>", so a line the last unpack wrote needs nothing.
    // The lines are what the APK shipped, not what is on disk: a file the game deleted stays deleted,
    // it drops the cache records of the maps it doesn't have.
    std::unordered_set<std::string_view> Unpacked;
    std::string_view Rest(Stamp ? Stamp : "");
    for (size_t End; (End = Rest.find('\n')) != std::string_view::npos; Rest.remove_prefix(End + 1))
        Unpacked.insert(Rest.substr(0, End));
    std::vector<std::string> Changed;
    Rest = Manifest;
    for (size_t End; (End = Rest.find('\n')) != std::string_view::npos; Rest.remove_prefix(End + 1))
    {
        std::string_view Entry = Rest.substr(0, End);
        if (!Unpacked.count(Entry))
            Changed.emplace_back(Entry.substr(Entry.find(' ') + 1));
    }
    SDL_free(Stamp);

    lzma_stream Strm = LZMA_STREAM_INIT;
    bool Ok = true;
    for (size_t i = 0; Ok && !SetupQuit && i < Changed.size(); i++)
    {
        DrawProgress("Unpacking game files", (float)i / Changed.size(), false);
        char Dest[1024];
        SDL_snprintf(Dest, sizeof(Dest), "%s/%s", Root, Changed[i].c_str());
        Ok = ExtractAsset(Changed[i].c_str(), Dest, Strm);
        if (!Ok)
            AndroidFail("Couldn't unpack %s. Is the device out of storage?", Changed[i].c_str());
    }
    lzma_end(&Strm);

    // Written last, so an interrupted unpack does the changed files again on the next launch.
    Ok = Ok && !SetupQuit;
    if (Ok)
        SaveStamp(StampPath, Manifest);
    SDL_free(Manifest);
    return Ok;
}

static Sint64 ReadFd(void* Ctx, void* Buf, size_t Size)
{
    // A slow or stalled download redraws rarely, so the screen is pumped here too and Cancel answers.
    pollfd P = { *(int*)Ctx, POLLIN, 0 };
    for (int Ready = 0; !Ready && !SetupQuit; )
    {
        PumpSetup();
        Ready = poll(&P, 1, 100);
        if (Ready < 0 && errno == EINTR)
            Ready = 0;
    }
    if (SetupQuit)
        return -1;
    ssize_t Got;
    do
        Got = read(P.fd, Buf, Size);
    while (Got < 0 && errno == EINTR);
    return Got;
}

static bool Unpack(int Fd, FInstall& I)
{
    FStreamReader R(ReadFd, &Fd, I);
    if (LooksLikeTar(R))
        return UnpackTar(R, I);
    // SDL opens content:// URIs through the ContentResolver, a download has nothing to seek in.
    if (SDL_strncmp(I.Src, "content:", 8))
        return I.Fail("%s is not a .tar.xz or .tar archive, and zip and ISO archives have to be local files.");
    return UnpackFile(I);
}

// Turns a pending Java exception into the error message.
static bool JavaFailed(JNIEnv* Env, FInstall& I)
{
    jthrowable E = Env->ExceptionOccurred();
    if (!E)
        return false;
    Env->ExceptionClear();
    jclass Throwable = Env->FindClass("java/lang/Throwable");
    jstring Msg = (jstring)Env->CallObjectMethod(E, Env->GetMethodID(Throwable, "toString", "()Ljava/lang/String;"));
    const char* Chars = Msg ? Env->GetStringUTFChars(Msg, NULL) : NULL;
    SDL_snprintf(I.Err, sizeof(I.Err), "Couldn't get the game content from %s:\n%s", I.Src, Chars ? Chars : "");
    if (Chars)
        Env->ReleaseStringUTFChars(Msg, Chars);
    Env->DeleteLocalRef(Msg);
    Env->DeleteLocalRef(Throwable);
    Env->DeleteLocalRef(E);
    return true;
}

static bool CopyFile(const char* Uri, const char* Dest, FInstall& I)
{
    static uint8_t Buf[1 << 18];
    // SDL opens content:// URIs through the ContentResolver.
    SDL_IOStream* In = SDL_IOFromFile(Uri, "rb");
    if (!In)
        return I.Fail("Couldn't open a file in %s.");
    SDL_IOStream* Out = CreateContentFile(Dest);
    bool WriteOk = Out != NULL;
    size_t Got;
    while (WriteOk && (Got = SDL_ReadIO(In, Buf, sizeof(Buf))) > 0)
        WriteOk = SDL_WriteIO(Out, Buf, Got) == Got;
    bool ReadOk = SDL_GetIOStatus(In) != SDL_IO_STATUS_ERROR;
    SDL_CloseIO(In);
    if (Out && !FinishContentFile(Out, Dest, ReadOk && WriteOk) && ReadOk)
        WriteOk = false;
    if (!WriteOk)
        return I.WriteFailed();
    return ReadOk || I.Fail("Couldn't read a file in %s.");
}

static bool CopyTree(JNIEnv* Env, jobjectArray Tree, FInstall& I)
{
    jsize Total = Env->GetArrayLength(Tree) / 2;
    bool Ok = true;
    for (jsize i = 0; Ok && !SetupQuit && i < Total; i++)
    {
        jstring JUri = (jstring)Env->GetObjectArrayElement(Tree, 2 * i);
        jstring JRel = (jstring)Env->GetObjectArrayElement(Tree, 2 * i + 1);
        const char* Uri = Env->GetStringUTFChars(JUri, NULL);
        const char* Rel = Env->GetStringUTFChars(JRel, NULL);
        char Dest[1024], Label[128];
        SDL_snprintf(Label, sizeof(Label), "Copying assets  %d / %d files", (int)i, (int)Total);
        DrawProgress(Label, (float)i / Total, true);
        if (ContentPath(I, Rel, Dest, sizeof(Dest)))
        {
            Ok = CopyFile(Uri, Dest, I);
            I.Files++;
        }
        Env->ReleaseStringUTFChars(JUri, Uri);
        Env->ReleaseStringUTFChars(JRel, Rel);
        Env->DeleteLocalRef(JUri);
        Env->DeleteLocalRef(JRel);
    }
    return Ok;
}

// The download is unpacked while it arrives, as the device may not have room for the archive too.
static bool DigestMatches(JNIEnv* Env, jclass Activity, int Fd)
{
    static uint8_t Buf[1 << 16];
    // The digest covers every byte of the download, which may go on past the end of the archive.
    while (ReadFd(&Fd, Buf, sizeof(Buf)) > 0) {}
    jstring JDigest = (jstring)Env->GetStaticObjectField(Activity, Env->GetStaticFieldID(Activity, "assetDigest", "Ljava/lang/String;"));
    const char* Digest = JDigest ? Env->GetStringUTFChars(JDigest, NULL) : NULL;
    bool Ok = !SetupQuit && Digest && SDL_strcasecmp(Digest, UT_ASSETS_SHA256) == 0;
    if (Digest)
        Env->ReleaseStringUTFChars(JDigest, Digest);
    Env->DeleteLocalRef(JDigest);
    return Ok;
}

// The engine can't start without Entry, so it stands for the whole content.
static bool ContentPresent(const char* ContentRoot)
{
    char EntryPath[1024];
    SDL_snprintf(EntryPath, sizeof(EntryPath), "%s/Maps/Entry.ut2", ContentRoot);
    return SDL_GetPathInfo(EntryPath, NULL);
}

static bool TryInstall(JNIEnv* Env, jclass Activity, FInstall& I, bool Importing)
{
    // The full game is too large to unpack while it arrives, and its download has to survive a lost connection.
    if (SDL_strcmp(I.Src, UT_FULL_URL) == 0)
    {
        std::string Stock = std::string(I.Root) + "/System/StockPackages.ini";
        return InstallFull(I, Stock.c_str());
    }
    jstring JSrc = Env->NewStringUTF(I.Src);
    jmethodID ListTree = Env->GetStaticMethodID(Activity, "listAssetTree", "(Ljava/lang/String;)[Ljava/lang/String;");
    jobjectArray Tree = (jobjectArray)Env->CallStaticObjectMethod(Activity, ListTree, JSrc);
    bool Ok = !JavaFailed(Env, I);
    if (Ok && Tree)
        Ok = CopyTree(Env, Tree, I);
    else if (Ok)
    {
        jmethodID Open = Env->GetStaticMethodID(Activity, "openAssetStream", "(Ljava/lang/String;)[J");
        I.Verb = SDL_strncmp(I.Src, "content:", 8) ? "Downloading assets" : "Unpacking assets";
        I.Draw();
        jlongArray Stream = (jlongArray)Env->CallStaticObjectMethod(Activity, Open, JSrc);
        Ok = !JavaFailed(Env, I);
        if (Ok)
        {
            jlong FdSize[2];
            Env->GetLongArrayRegion(Stream, 0, 2, FdSize);
            Env->DeleteLocalRef(Stream);
            I.Size = FdSize[1];
            // Only the built-in download has a known digest, anything else is the player's own choice.
            // An import overwrites existing files, so it never takes what it wrote out again.
            bool Checked = !Importing && UT_ASSETS_SHA256[0] && SDL_strcmp(I.Src, UT_ASSETS_URL) == 0;
            std::vector<std::string> Created;
            CreatedFiles = Checked ? &Created : NULL;
            Ok = Unpack((int)FdSize[0], I);
            CreatedFiles = NULL;
            if (Checked && !(Ok && DigestMatches(Env, Activity, (int)FdSize[0])))
            {
                // Only what this download wrote goes, the folders may hold files the player put there.
                for (const std::string& Path : Created)
                    SDL_RemovePath(Path.c_str());
                if (Ok && !SetupQuit)
                    Ok = I.Fail("%s is not the published game content, its SHA-256 does not match.");
            }
            close((int)FdSize[0]);
        }
    }
    Env->DeleteLocalRef(Tree);
    Env->DeleteLocalRef(JSrc);
    if (Ok && SetupQuit)
        Ok = I.Fail("Setup was closed.");
    Ok = Ok && I.FoundContent();
    return Ok;
}

static bool JavaSource(JNIEnv* Env, jclass Activity, const char* Method, const char* First, const char* Second, char* Src, size_t SrcSize)
{
    jmethodID Ask = Env->GetStaticMethodID(Activity, Method, "(Ljava/lang/String;Ljava/lang/String;)Ljava/lang/String;");
    jstring JFirst = Env->NewStringUTF(First), JSecond = Env->NewStringUTF(Second);
    jstring JSrc = (jstring)Env->CallStaticObjectMethod(Activity, Ask, JFirst, JSecond);
    Env->ExceptionClear();
    Env->DeleteLocalRef(JFirst);
    Env->DeleteLocalRef(JSecond);
    if (!JSrc)
        return false;
    const char* Chars = Env->GetStringUTFChars(JSrc, NULL);
    SDL_strlcpy(Src, Chars, SrcSize);
    Env->ReleaseStringUTFChars(JSrc, Chars);
    Env->DeleteLocalRef(JSrc);
    return true;
}

// The content is too large for the APK, so the player picks on first launch where it comes from.
bool InstallContent(const char* Root)
{
    char StampPath[1024], ImportPath[1024], ContentRoot[1024];
    SDL_snprintf(StampPath, sizeof(StampPath), "%s/content.stamp", Root);
    SDL_snprintf(ImportPath, sizeof(ImportPath), "%s/import.stamp", Root);
    SDL_snprintf(ContentRoot, sizeof(ContentRoot), "%s/UT2004", Root);
    // Content deleted after the install, by the player or a cleaner app, is asked for again instead of failing in the engine.
    bool Installed = SDL_GetPathInfo(StampPath, NULL) && ContentPresent(ContentRoot);
    bool Importing = Installed && SDL_GetPathInfo(ImportPath, NULL);
    if (Installed && !Importing)
        return true;

    JNIEnv* Env = (JNIEnv*)SDL_GetAndroidJNIEnv();
    jobject ActivityObj = (jobject)SDL_GetAndroidActivity();
    jclass Activity = Env->GetObjectClass(ActivityObj);
    Env->DeleteLocalRef(ActivityObj);

    char Src[1024], Url[1024] = UT_ASSETS_URL;
    if (Importing)
        Url[0] = 0;
    auto AskFirst = [&]() {
        return Importing ? JavaSource(Env, Activity, "askAssetSource", "Pick a .zip or .iso archive. Its content folders are added to the game.", Url, Src, sizeof(Src))
            : JavaSource(Env, Activity, "askContentChoice", UT_ASSETS_URL, UT_FULL_URL, Src, sizeof(Src));
    };
    bool Ok = false;
    for (bool Asked = AskFirst(); Asked; )
    {
        FInstall I = {};
        I.Root = ContentRoot;
        I.Src = Src;
        if (TryInstall(Env, Activity, I, Importing) && (ContentPresent(ContentRoot) || I.Fail("%s doesn't hold the base game content, Maps/Entry.ut2 is missing.")))
        {
            // Written last, so an interrupted install asks again on the next launch.
            if (!Importing)
                SaveStamp(StampPath, Src);
            Ok = true;
            break;
        }
        bool Canceled = TakeCancel();
        if (SetupQuit)
            break;
        if (SDL_strncmp(Src, "content:", 8) != 0)
            SDL_strlcpy(Url, Src, sizeof(Url));
        // A picker covering the activity destroys the window surface, which must not be current then.
        CloseSetupScreen();
        if (Canceled)
            Asked = AskFirst();
        else
            Asked = JavaSource(Env, Activity, "askAssetSource", I.Err, Url, Src, sizeof(Src));
    }
    Env->DeleteLocalRef(Activity);
    // A launcher killed mid-import keeps the stamp and asks again. Backing out of an import starts the game as it was.
    SDL_RemovePath(ImportPath);
    return Ok || (Importing && !SetupQuit);
}

void StartServerService(const TCHAR* Cmd)
{
    JNIEnv* Env = (JNIEnv*)SDL_GetAndroidJNIEnv();
    jobject ActivityObj = (jobject)SDL_GetAndroidActivity();
    jclass Activity = Env->GetObjectClass(ActivityObj);
    Env->DeleteLocalRef(ActivityObj);
    jchar Chars[1024];
    jsize Len = 0;
    while (Cmd[Len] && Len < (jsize)ARRAY_COUNT(Chars))
        Chars[Len] = (jchar)Cmd[Len], Len++;
    jstring JCmd = Env->NewString(Chars, Len);
    Env->CallStaticVoidMethod(Activity, Env->GetStaticMethodID(Activity, "startServer", "(Ljava/lang/String;)V"), JCmd);
    Env->ExceptionClear();
    Env->DeleteLocalRef(JCmd);
    Env->DeleteLocalRef(Activity);
}

// ServerService has no activity, so the folders SDL finds for the game come from Java.
extern "C" JNIEXPORT jint JNICALL Java_org_ut2004_game_ServerService_runServer( JNIEnv* Env, jclass, jstring Dir, jstring Cache, jstring Cmd )
{
	const char* Chars = Env->GetStringUTFChars( Cache, NULL );
	setenv( "XDG_CACHE_HOME", Chars, 1 );
	Env->ReleaseStringUTFChars( Cache, Chars );
	Chars = Env->GetStringUTFChars( Dir, NULL );
	int Failed = chdir( Chars );
	Env->ReleaseStringUTFChars( Dir, Chars );
	if( Failed )
		return 1;
	TCHAR CmdLine[1024];
	jchar Buf[ARRAY_COUNT(CmdLine)];
	jsize Len = Min<jsize>( Env->GetStringLength( Cmd ), ARRAY_COUNT(CmdLine) - 1 );
	Env->GetStringRegion( Cmd, 0, Len, Buf );
	for( jsize i=0; i<Len; i++ )
		CmdLine[i] = Buf[i];
	CmdLine[Len] = 0;
	return RunEngine( CmdLine );
}

extern "C" JNIEXPORT void JNICALL Java_org_ut2004_game_ServerService_stopServer( JNIEnv*, jclass )
{
	GIsRequestingExit = 1;
}
