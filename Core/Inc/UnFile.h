/*=============================================================================
	UnFile.h: General-purpose file utilities.
	Copyright 1997-1999 Epic Games, Inc. All Rights Reserved.
=============================================================================*/

/*-----------------------------------------------------------------------------
	Global variables.
-----------------------------------------------------------------------------*/

// Global variables.
CORE_API extern DWORD GCRCTable[];

/*----------------------------------------------------------------------------
	Byte order conversion.
----------------------------------------------------------------------------*/

// Bitfields.

#define NEXT_BITFIELD(b) ((b)<<1)
#define FIRST_BITFIELD   (1)

// All supported platforms are little-endian like the package format.
#define INTEL_ORDER16(x)   (x)
#define INTEL_ORDER32(x)   (x)
#define INTEL_ORDER64(x)   (x)


/*-----------------------------------------------------------------------------
	Stats.
-----------------------------------------------------------------------------*/

#if DO_STAT
	#define STAT(x) x
#else
	#define STAT(x) {}
#endif

/*-----------------------------------------------------------------------------
	Global init and exit.
-----------------------------------------------------------------------------*/

CORE_API void appInit( const TCHAR* InPackage, const TCHAR* InCmdLine, FMalloc* InMalloc, FOutputDevice* InLog, FOutputDeviceError* InError, FFeedbackContext* InWarn, FFileManager* InFileManager, FConfigCache*(*ConfigFactory)(), UBOOL RequireConfig );
CORE_API void appPreExit();
CORE_API void appExit();

/*-----------------------------------------------------------------------------
	Logging and critical errors.
-----------------------------------------------------------------------------*/

CORE_API void appRequestExit( UBOOL Force );

CORE_API void VARARGS appFailAssert( const ANSICHAR* Expr, const ANSICHAR* File, INT Line );
[[noreturn]] CORE_API void appIndexFail( INT Index, INT Num );
CORE_API void VARARGS appUnwindf( const TCHAR* Fmt, ... );
CORE_API const TCHAR* appGetSystemErrorMessage( INT Error=0 );
CORE_API const UBOOL appMsgf( INT Type, const TCHAR* Fmt, ... );
CORE_API const void EdClearLoadErrors();
CORE_API const void EdLoadErrorf( INT Type, const TCHAR* Fmt, ... );
CORE_API void appDebugBreak();
CORE_API UBOOL appIsDebuggerPresent();

#define debugf				GLog->Logf
#define appErrorf			GError->Logf

#if DO_GUARD_SLOW
	#define debugfSlow		GLog->Logf
	#define appErrorfSlow	GError->Logf
#else
	#define debugfSlow		GNull->Logf
	#define appErrorfSlow	GNull->Logf
#endif

/*-----------------------------------------------------------------------------
	Misc.
-----------------------------------------------------------------------------*/

CORE_API void* appGetDllHandle( const TCHAR* DllName );
CORE_API void appFreeDllHandle( void* DllHandle );
CORE_API void* appGetDllExport( void* DllHandle, const TCHAR* ExportName );
CORE_API void appLaunchURL( const TCHAR* URL, const TCHAR* Parms=NULL, FString* Error=NULL );
CORE_API void* appCreateProc( const TCHAR* URL, const TCHAR* Parms );
CORE_API UBOOL appGetProcReturnCode( void* ProcHandle, INT* ReturnCode );
CORE_API class FGuid appCreateGuid();
CORE_API void appCreateTempFilename( const TCHAR* Path, TCHAR* Result256 );
CORE_API void appCleanFileCache();
CORE_API UBOOL appFindPackageFile( const TCHAR* In, const FGuid* Guid, TCHAR* Out, INT GenerationLevel=0 );
CORE_API UBOOL appCheckPackageFileGUID( const TCHAR* InFilename, const FGuid* InGuid );
CORE_API INT appCreateBitmap( const TCHAR* Pattern, INT Width, INT Height, DWORD* Data, FFileManager* FileManager = GFileManager ); // gam

/*-----------------------------------------------------------------------------
	Clipboard.
-----------------------------------------------------------------------------*/

CORE_API void appClipboardCopy( const TCHAR* Str );
CORE_API FString appClipboardPaste();
// The client sets these to the system clipboard, without them the clipboard only works inside the game.
CORE_API extern void (*GClipboardCopy)( const TCHAR* Str );
CORE_API extern FString (*GClipboardPaste)();
// Opens a link where Core has no way of its own, the client sets it
CORE_API extern UBOOL (*GLaunchURL)( const TCHAR* URL );

/*-----------------------------------------------------------------------------
	Guards for call stack display.
-----------------------------------------------------------------------------*/

//
// A guard links itself into a list of the thread's guarded frames. The list is
// read where a failure is noticed (appErrorf, a crash, terminate) while every
// frame on it is still alive, and becomes the error history.
//
class FString;
struct FGuardFrame
{
	const TCHAR* Name;
	FString (*Describe)( const void* Context );
	const void* Context;
	FGuardFrame* Prev;
};

// The current thread's innermost frame. An exported function, as thread_local data cannot be exported.
CORE_API FGuardFrame*& appGuardTop();

// Adds the current thread's frames to the error history, once per run. Descriptions
// read objects that may be what broke, only Windows survives a fault in one.
CORE_API void appGuardHistory( UBOOL WithDescriptions=1 );

// Runs Func where a crash is seen before the stack unwinds, so appGuardHistory can read the frames.
CORE_API void appGuardedCall( void (*Func)( void* ), void* Arg );
template<class F> void appGuarded( const F& Func )
{
	appGuardedCall( []( void* Arg ){ (*(const F*)Arg)(); }, (void*)&Func );
}

#if DO_GUARD && !UT_DEBUG
	#define UT_GUARDS 1
#else
	#define UT_GUARDS 0
#endif

#if UT_GUARDS
	class FGuard : protected FGuardFrame
	{
	public:
		explicit FGuard( const TCHAR* InName, FString (*InDescribe)( const void* )=NULL, const void* InContext=NULL )
		: FGuardFrame{ InName, InDescribe, InContext, NULL }
		, Top( appGuardTop() )
		{
			Prev = Top;
			Top  = this;
		}
		~FGuard()
		{
			Top = Prev;
		}
		FGuard( const FGuard& ) = delete;
		FGuard& operator=( const FGuard& ) = delete;
	private:
		FGuardFrame*& Top;
	};
	#define guard(func)		{ FGuard Guard( TEXT(#func) );
#else
	class FGuard
	{
	public:
		explicit FGuard( const TCHAR*, FString (*)( const void* )=NULL, const void* =NULL )
		{}
	};
	#define guard(func)		{
#endif
#define unguard				}

//
// guardSlow/unguardSlow for performance-critical functions, disabled in release builds.
//
#if UT_GUARDS && DO_GUARD_SLOW
	#define guardSlow(func)	guard(func)
#else
	#define guardSlow(func)	{
#endif
#define unguardSlow			}

//
// For throwing string-exceptions which safely propagate through guard/unguard.
//
CORE_API void VARARGS appThrowf( const TCHAR* Fmt, ... );

/*-----------------------------------------------------------------------------
	Check macros for assertions.
-----------------------------------------------------------------------------*/

// gam ---

//
// "check" expressions are only evaluated if enabled.
// "verify" expressions are always evaluated, but only cause an error if enabled.
//
#if DO_CHECK
	#define check(expr)  {if(!(expr)) appFailAssert( #expr, __FILE__, __LINE__ );}
	#define verify(expr) {if(!(expr)) appFailAssert( #expr, __FILE__, __LINE__ );}
#else
	#define check(expr) {}
	#define verify(expr) if(expr){}
#endif

//
// Check for development only.
//
#if DO_CHECK_SLOW
	#define checkSlow(expr)  {if(!(expr)) appFailAssert( #expr, __FILE__, __LINE__ );}
	#define verifySlow(expr) {if(!(expr)) appFailAssert( #expr, __FILE__, __LINE__ );}
#else
	#define checkSlow(expr) {}
	#define verifySlow(expr) if(expr){}
#endif

// --- gam

/*-----------------------------------------------------------------------------
	Timing macros.
-----------------------------------------------------------------------------*/

//
// Normal timing.
//

// gam ---
#if DO_CLOCK
    #define clock(Timer)   { Timer -= appCycles();}
    #define unclock(Timer) { Timer += appCycles();}
#else
    #define clock(Timer) {}
    #define unclock(Timer) {}
#endif

//
// Performance critical timing.
//
#if DO_CLOCK_SLOW
	#define clockSlow(Timer) { if( GIsClocking ) Timer-=appCycles();}
	#define unclockSlow(Timer) { if( GIsClocking ) Timer+=appCycles();}
#else
	#define clockSlow(Timer) {}
	#define unclockSlow(Timer) {}
#endif
// --- gam

/*-----------------------------------------------------------------------------
	Text format.
-----------------------------------------------------------------------------*/

CORE_API FString appFormat( FString Src, const TMultiMap<FString,FString>& Map );

/*-----------------------------------------------------------------------------
	Localization.
-----------------------------------------------------------------------------*/

CORE_API const TCHAR* Localize( const TCHAR* Section, const TCHAR* Key, const TCHAR* Package=GPackage, const TCHAR* LangExt=NULL, UBOOL Optional=0 );
CORE_API const TCHAR* LocalizeError( const TCHAR* Key, const TCHAR* Package, const TCHAR* LangExt=NULL );
CORE_API const TCHAR* LocalizeProgress( const TCHAR* Key, const TCHAR* Package, const TCHAR* LangExt=NULL );
CORE_API const TCHAR* LocalizeQuery( const TCHAR* Key, const TCHAR* Package, const TCHAR* LangExt=NULL );
CORE_API const TCHAR* LocalizeGeneral( const TCHAR* Key, const TCHAR* Package, const TCHAR* LangExt=NULL );
CORE_API void LocalizeBig( const TCHAR* Section, const TCHAR* Key, const TCHAR* Package=GPackage, const TCHAR* LangExt=NULL, UBOOL Optional=0, TCHAR* Result = NULL, INT Size = 0 );


#if UNICODE
	CORE_API const TCHAR* Localize( const ANSICHAR* Section, const ANSICHAR* Key, const TCHAR* Package=GPackage, const TCHAR* LangExt=NULL, UBOOL Optional=0 );
	CORE_API const TCHAR* LocalizeError( const ANSICHAR* Key, const TCHAR* Package, const TCHAR* LangExt=NULL );
	CORE_API const TCHAR* LocalizeProgress( const ANSICHAR* Key, const TCHAR* Package, const TCHAR* LangExt=NULL );
	CORE_API const TCHAR* LocalizeQuery( const ANSICHAR* Key, const TCHAR* Package, const TCHAR* LangExt=NULL );
	CORE_API const TCHAR* LocalizeGeneral( const ANSICHAR* Key, const TCHAR* Package, const TCHAR* LangExt=NULL );
#endif

/*-----------------------------------------------------------------------------
	File functions.
-----------------------------------------------------------------------------*/

// File utilities.
CORE_API const TCHAR* appFExt( const TCHAR* Filename );
CORE_API UBOOL appUpdateFileModTime( TCHAR* Filename );
CORE_API FString appGetGMTRef();

/*-----------------------------------------------------------------------------
	OS functions.
-----------------------------------------------------------------------------*/

CORE_API const TCHAR* appCmdLine();
// What a launcher passes appInit: the arguments after the first First, the executable counting as one.
// It allocates nothing, appInit sets up the allocator.
CORE_API void appArgsToCmdLine( INT argc, char** argv, INT First, TCHAR* Out, INT MaxLen );
CORE_API const TCHAR* appBaseDir();
CORE_API const TCHAR* appPackage();
CORE_API const TCHAR* appComputerName();
CORE_API const TCHAR* appUserName();

/*-----------------------------------------------------------------------------
	Timing functions.
-----------------------------------------------------------------------------*/

CORE_API DWORD appCycles();
CORE_API DOUBLE appSeconds();
CORE_API void appSystemTime( INT& Year, INT& Month, INT& DayOfWeek, INT& Day, INT& Hour, INT& Min, INT& Sec, INT& MSec );
CORE_API const TCHAR* appTimestamp();
CORE_API void appSleep( FLOAT Seconds );

// Adds the cycles until scope exit to Timer.
template<class T> class TClock
{
public:
	explicit TClock( T& InTimer )
	: Timer( InTimer )
	, Start( appCycles() )
	{}
	~TClock()
	{
		Timer += (DWORD)(appCycles() - Start);
	}
	TClock( const TClock& ) = delete;
private:
	T& Timer;
	DWORD Start;
};
#if DO_CLOCK
	#define UT_JOIN_IMPL(A,B)	A##B
	#define UT_JOIN(A,B)		UT_JOIN_IMPL(A,B)
	// Unique per line so two can share a scope.
	#define clockScope(Timer)	TClock UT_JOIN(ClockScope,__LINE__)( Timer )
#else
	#define clockScope(Timer)
#endif

/*-----------------------------------------------------------------------------
	Character type functions.
-----------------------------------------------------------------------------*/

inline TCHAR appToUpper( TCHAR c )
{
	return (c<'a' || c>'z') ? (c) : (c+'A'-'a');
}
inline TCHAR appToLower( TCHAR c )
{
	return (c<'A' || c>'Z') ? (c) : (c+'a'-'A');
}
// gam ---
inline UBOOL appIsUpper( TCHAR c )
{
	return (c>='A' && c<='Z');
}
inline UBOOL appIsLower( TCHAR c )
{
	return (c>='a' && c<='z');
}
// --- gam
inline UBOOL appIsAlpha( TCHAR c )
{
	return (c>='a' && c<='z') || (c>='A' && c<='Z');
}
inline UBOOL appIsDigit( TCHAR c )
{
	return c>='0' && c<='9';
}
inline UBOOL appIsAlnum( TCHAR c )
{
	return (c>='a' && c<='z') || (c>='A' && c<='Z') || (c>='0' && c<='9');
}
// gam ---
#include <ctype.h>
inline UBOOL appIsSpace( TCHAR c )
{
#if UNICODE
    return( iswspace(c) );
#else
    return( isspace(c) );
#endif
}
// --- gam

/*-----------------------------------------------------------------------------
	String functions.
-----------------------------------------------------------------------------*/
#define STATICSTRINGLENGTH 1024 // rjp

CORE_API const ANSICHAR* appToAnsi( const TCHAR* Str, ANSICHAR* ACh=NULL, INT maxlen = STATICSTRINGLENGTH );
CORE_API const UNICHAR* appToUnicode( const TCHAR* Str, UNICHAR* UCh=NULL, INT maxlen = STATICSTRINGLENGTH );
CORE_API const TCHAR* appFromAnsi( const ANSICHAR* Str, TCHAR* TCh=NULL, INT maxlen = STATICSTRINGLENGTH );
CORE_API const TCHAR* appFromUnicode( const UNICHAR* Str, TCHAR* TCh=NULL, INT maxlen = STATICSTRINGLENGTH );
CORE_API UBOOL appIsPureAnsi( const TCHAR* Str );
// Null terminated, Result.GetTypedData() is the C string
CORE_API TArray<ANSICHAR> appToUtf8( const TCHAR* Str );
CORE_API void appToUtf8( const TCHAR* Str, ANSICHAR* Out, INT MaxLen );
CORE_API FString appFromUtf8( const ANSICHAR* Str );
CORE_API void appFromUtf8( const ANSICHAR* Str, TCHAR* Out, INT MaxLen );

CORE_API TCHAR* appStrcpy( TCHAR* Dest, const TCHAR* Src );
CORE_API INT appStrcpy( const TCHAR* String );
CORE_API INT appStrlen( const TCHAR* String );
CORE_API TCHAR* appStrstr( const TCHAR* String, const TCHAR* Find );
CORE_API TCHAR* appStrchr( const TCHAR* String, INT c );
CORE_API TCHAR* appStrcat( TCHAR* Dest, const TCHAR* Src );
CORE_API INT appStrcmp( const TCHAR* String1, const TCHAR* String2 );
CORE_API INT appStricmp( const TCHAR* String1, const TCHAR* String2 );
CORE_API INT appStrncmp( const TCHAR* String1, const TCHAR* String2, INT Count );
CORE_API TCHAR* appStaticString1024();
CORE_API ANSICHAR* appAnsiStaticString1024();

CORE_API const TCHAR* appSpc( int Num );
CORE_API TCHAR* appStrncpy( TCHAR* Dest, const TCHAR* Src, int Max);
CORE_API TCHAR* appStrncat( TCHAR* Dest, const TCHAR* Src, int Max);
CORE_API TCHAR* appStrupr( TCHAR* String );
CORE_API const TCHAR* appStrfind(const TCHAR* Str, const TCHAR* Find);
CORE_API DWORD appStrCrc( const TCHAR* Data );
CORE_API DWORD appStrCrcCaps( const TCHAR* Data );
CORE_API INT appAtoi( const TCHAR* Str );
CORE_API TCHAR* appItoa( const INT Num );
CORE_API FLOAT appAtof( const TCHAR* Str );
CORE_API QWORD appStrtoq( const TCHAR* Start, TCHAR** End, INT Base );
CORE_API TCHAR* appQtoa( QWORD Num, INT Base=10 );
CORE_API INT appStrtoi( const TCHAR* Start, TCHAR** End, INT Base );
CORE_API INT appStrnicmp( const TCHAR* A, const TCHAR* B, INT Count );
// Whether a name taken from a package can only mean a file in the current folder. Windows takes device names
// such as CON as the device in any folder.
inline UBOOL appIsBareFileName( const TCHAR* Name )
{
	const TCHAR* Devices[] = { TEXT("CON"), TEXT("PRN"), TEXT("AUX"), TEXT("NUL"), TEXT("CONIN$"), TEXT("CONOUT$") };
	for( INT i=0; i<(INT)(sizeof(Devices)/sizeof(Devices[0])); i++ )
		if( !appStricmp(Name,Devices[i]) )
			return 0;
	if( (!appStrnicmp(Name,TEXT("COM"),3) || !appStrnicmp(Name,TEXT("LPT"),3)) && Name[3]>='0' && Name[3]<='9' && !Name[4] )
		return 0;
	for( ; *Name; Name++ )
		if( *Name=='/' || *Name=='\\' || *Name==':' || *Name=='.' )
			return 0;
	return 1;
}
// The same for a name that may have an extension.
inline UBOOL appIsFileNameInFolder( const TCHAR* Name )
{
	return !appStrchr(Name,'/') && !appStrchr(Name,'\\') && !appStrchr(Name,':') && !appStrstr(Name,TEXT(".."));
}
CORE_API INT appSprintf( TCHAR* Dest, const TCHAR* Fmt, ... );
CORE_API INT appSnprintf( TCHAR* Dest, INT Count, const TCHAR* Fmt, ... );
CORE_API void appTrimSpaces( ANSICHAR* String);
CORE_API INT appStrPrefix( const TCHAR* Str, const TCHAR* Prefix ); // gam

#if UNICODE
	#define appSSCANF	swscanf
#else
	#define appSSCANF	sscanf
#endif

typedef int QSORT_RETURN;
typedef QSORT_RETURN(CDECL* QSORT_COMPARE)( const void* A, const void* B );
CORE_API void appQsort( void* Base, INT Num, INT Width, QSORT_COMPARE Compare );

//
// Case insensitive string hash function.
//
inline DWORD appStrihash( const TCHAR* Data )
{
	DWORD Hash=0;
	while( *Data )
	{
		TCHAR Ch = appToUpper(*Data++);
		BYTE  B  = Ch;
		Hash     = ((Hash >> 8) & 0x00FFFFFF) ^ GCRCTable[(Hash ^ B) & 0x000000FF];
#if UNICODE
		B        = Ch>>8;
		Hash     = ((Hash >> 8) & 0x00FFFFFF) ^ GCRCTable[(Hash ^ B) & 0x000000FF];
#endif
	}
	return Hash;
}

/*-----------------------------------------------------------------------------
	Parsing functions.
-----------------------------------------------------------------------------*/

CORE_API UBOOL ParseCommand( const TCHAR** Stream, const TCHAR* Match );
CORE_API UBOOL Parse( const TCHAR* Stream, const TCHAR* Match, class FName& Name );
CORE_API UBOOL Parse( const TCHAR* Stream, const TCHAR* Match, DWORD& Value );
CORE_API UBOOL Parse( const TCHAR* Stream, const TCHAR* Match, class FGuid& Guid );
CORE_API UBOOL Parse( const TCHAR* Stream, const TCHAR* Match, TCHAR* Value, INT MaxLen, TCHAR* AllowedChars = NULL );
CORE_API UBOOL Parse( const TCHAR* Stream, const TCHAR* Match, BYTE& Value );
CORE_API UBOOL Parse( const TCHAR* Stream, const TCHAR* Match, SBYTE& Value );
CORE_API UBOOL Parse( const TCHAR* Stream, const TCHAR* Match, _WORD& Value );
CORE_API UBOOL Parse( const TCHAR* Stream, const TCHAR* Match, SWORD& Value );
CORE_API UBOOL Parse( const TCHAR* Stream, const TCHAR* Match, FLOAT& Value );
CORE_API UBOOL Parse( const TCHAR* Stream, const TCHAR* Match, INT& Value );
CORE_API UBOOL Parse( const TCHAR* Stream, const TCHAR* Match, FString& Value, TCHAR* AllowedChars = NULL );
CORE_API UBOOL Parse( const TCHAR* Stream, const TCHAR* Match, QWORD& Value );
CORE_API UBOOL Parse( const TCHAR* Stream, const TCHAR* Match, SQWORD& Value );
CORE_API UBOOL ParseUBOOL( const TCHAR* Stream, const TCHAR* Match, UBOOL& OnOff );
CORE_API UBOOL ParseObject( const TCHAR* Stream, const TCHAR* Match, class UClass* Type, class UObject*& DestRes, class UObject* InParent );
CORE_API UBOOL ParseLine( const TCHAR** Stream, TCHAR* Result, INT MaxLen, UBOOL Exact=0 );
CORE_API UBOOL ParseLine( const TCHAR** Stream, FString& Resultd, UBOOL Exact=0 );
CORE_API UBOOL ParseToken( const TCHAR*& Str, TCHAR* Result, INT MaxLen, UBOOL UseEscape );
CORE_API UBOOL ParseToken( const TCHAR*& Str, FString& Arg, UBOOL UseEscape );
CORE_API FString ParseToken( const TCHAR*& Str, UBOOL UseEscape );
CORE_API void ParseNext( const TCHAR** Stream );
CORE_API UBOOL ParseParam( const TCHAR* Stream, const TCHAR* Param );

/*-----------------------------------------------------------------------------
	Math functions.
-----------------------------------------------------------------------------*/

CORE_API void appSRandInit( INT );
CORE_API FLOAT appSRand();

/*-----------------------------------------------------------------------------
	Array functions.
-----------------------------------------------------------------------------*/

// Core functions depending on TArray and FString.
CORE_API UBOOL appLoadFileToArray( TArray<BYTE>& Result, const TCHAR* Filename, FFileManager* FileManager=GFileManager, DWORD ReadFlags=0, UBOOL bLogErrors=0 );
CORE_API UBOOL appLoadFileToString( FString& Result, const TCHAR* Filename, FFileManager* FileManager=GFileManager, DWORD ReadFlags=0, UBOOL bLogErrors=0 );
CORE_API UBOOL appSaveArrayToFile( const TArray<BYTE>& Array, const TCHAR* Filename, FFileManager* FileManager=GFileManager, DWORD WriteFlags=0, UBOOL bLogErrors=0 );
CORE_API UBOOL appSaveStringToFile( const FString& String, const TCHAR* Filename, FFileManager* FileManager=GFileManager, DWORD WriteFlags=0, UBOOL bLogErrors=0 );

/*-----------------------------------------------------------------------------
	Memory functions.
-----------------------------------------------------------------------------*/

CORE_API void* appMemmove( void* Dest, const void* Src, INT Count );
CORE_API INT appMemcmp( const void* Buf1, const void* Buf2, INT Count );
CORE_API UBOOL appMemIsZero( const void* V, int Count );
CORE_API DWORD appMemCrc( const void* Data, INT Length, DWORD CRC=0 );
CORE_API void appMemswap( void* Ptr1, void* Ptr2, DWORD Size );
CORE_API void appMemset( void* Dest, INT C, INT Count );

#ifndef DEFINED_appMemcpy
CORE_API void appMemcpy( void* Dest, const void* Src, INT Count );
#endif

#ifndef DEFINED_appMemzero
CORE_API void appMemzero( void* Dest, INT Count );
#endif

//
// C style memory allocation stubs.
//
#define appMalloc     GMalloc->Malloc
#define appFree       GMalloc->Free
#define appRealloc    GMalloc->Realloc

// Plain delete frees these, so they take the standard allocator, not GMalloc.
inline void* operator new( size_t Size, const TCHAR* Tag )
{
	return ::operator new( Size );
}
inline void* operator new[]( size_t Size, const TCHAR* Tag )
{
	return ::operator new[]( Size );
}

/*-----------------------------------------------------------------------------
	Math.
-----------------------------------------------------------------------------*/

CORE_API BYTE appCeilLogTwo( DWORD Arg );

/*-----------------------------------------------------------------------------
	MD5 functions.
-----------------------------------------------------------------------------*/

//
// MD5 Context.
//
struct FMD5Context
{
	DWORD state[4];
	DWORD count[2];
	BYTE buffer[64];
};

//
// MD5 functions.
//!!it would be cool if these were implemented as subclasses of
// FArchive.
//
CORE_API void appMD5Init( FMD5Context* context );
CORE_API void appMD5Update( FMD5Context* context, BYTE* input, INT inputLen );
CORE_API void appMD5Update32( FMD5Context* context, INT val);
CORE_API void appMD5Update32( FMD5Context* context, DWORD val);
CORE_API void appMD5Update16( FMD5Context* context, _WORD val);
CORE_API void appMD5Final( BYTE* digest, FMD5Context* context );
CORE_API void appMD5Transform( DWORD* state, BYTE* block );
CORE_API void appMD5Encode( BYTE* output, DWORD* input, INT len );
CORE_API void appMD5Decode( DWORD* output, BYTE* input, INT len );

/*-----------------------------------------------------------------------------
	The End.
-----------------------------------------------------------------------------*/

