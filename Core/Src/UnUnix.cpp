/*=============================================================================
	UnIX: Unix port of UnVcWin32.cpp.
	Copyright 1997-1999 Epic Games, Inc. All Rights Reserved.

	Revision history:
		* Cloned by Mike Danylchuk
		* Severely amputated and mutilated by Brandon Reinhart
		* Surgically altered by Jack Porter
		* Mangled and rehabilitated by Brandon Reinhart
		* Obfuscated by Daniel Vogel
		* Peed on by Ryan C. Gordon
=============================================================================*/
#if __GNUC__

// Standard includes.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <float.h>
#include <time.h>
#include <errno.h>

// System includes.
#include <sys/param.h>
#include <unistd.h>
#include <dirent.h>
#include <sys/time.h>
#include <sys/stat.h>
#include <sys/resource.h>

#if !UT_NO_DLOPEN
#include <dlfcn.h>
#endif

#include <sys/types.h>
#include <sys/wait.h>
#include <spawn.h>

#if __FILE_NOCASE
#include <dirent.h>
#endif

// Bionic declares backtrace only from API 33.
#if !__ANDROID__ && __has_include(<execinfo.h>)
#include <execinfo.h>
#define UT_HAS_BACKTRACE 1
#endif

#if __EMSCRIPTEN__
#include <emscripten.h>
#endif

#if __APPLE__
#include <crt_externs.h>
#include <mach-o/dyld.h>
#endif

// Core includes.
#include "CorePrivate.h"

// rcg04232002 Just to make sure this is sane...
#if defined(NO_UNICODE_OS_SUPPORT)
#  if defined(UNICODE)
#    undef UNICODE
#    define UNICODE 0
#  endif
#endif

#if UNICODE
#include <locale.h>
#include <langinfo.h>
#endif

#include "vorbis/codec.h"
#include "vorbis/vorbisfile.h"

/*-----------------------------------------------------------------------------
	Globals
-----------------------------------------------------------------------------*/

// Module
ANSICHAR GModule[32];

// Environment
#if __APPLE__
// Only executables can link environ directly on macOS.
#define environ (*_NSGetEnviron())
#else
extern char **environ;
#endif

TCHAR *GUnixSpawnOnExit = NULL;

HINSTANCE hInstance = 0;


#if UNICODE
CORE_API void unicode_str_to_stdout(const UNICHAR *str)
{
    if (str == NULL)
        str = TEXT("(null)");

    printf("UNICODE str: ");
    for (int i = 0; str[i]; i++)
        printf("%c", (ANSICHAR) str[i]);
    printf("\n");
}


CORE_API ANSICHAR* unixToANSI( ANSICHAR* ACh, const UNICHAR* InUCh )
{
	guardSlow(unixToANSI);
	if(InUCh)
	{
        INT Index;
		for(Index = 0;InUCh[Index] != 0;Index++)
		{
			ACh[Index] = (ANSICHAR) InUCh[Index];
		}
        ACh[Index] = 0;
		return ACh;
	}
	else
	{
		ACh[0] = 0;
		return ACh;
	}
	unguardSlow;
}


CORE_API INT unixGetSizeANSI( const UNICHAR* InUCh )
{
	guardSlow(unixGetSizeANSI);
	if(InUCh)
		return (wcslen(InUCh) + 1) * sizeof(ANSICHAR);
	else
		return sizeof(ANSICHAR);
	unguardSlow;
}


CORE_API UNICHAR* unixToUNICODE( UNICHAR* UCh, const ANSICHAR* InACh )
{
	guardSlow(unixToUNICODE);
	if(InACh)
	{
        INT Index;
		for(Index = 0;InACh[Index] != 0;Index++)
        {
			UCh[Index] = (UNICHAR) InACh[Index];
        }
        UCh[Index] = 0;
		return UCh;
	}
	else
	{
		UCh[0] = 0;
		return UCh;
	}
    unguardSlow;
}


CORE_API INT unixGetSizeUNICODE( const ANSICHAR* InACh )
{
	guardSlow(unixGetSizeUNICODE);
	if(InACh)
		return (strlen(InACh) + 1) * sizeof(UNICHAR);
	else
		return sizeof(UNICHAR);
    unguardSlow;
}


CORE_API UNICHAR* unixANSIToUNICODE(char* str)
{
	guardSlow(unixANSIToUnicode);
	INT iLength = unixGetSizeUNICODE(str);
	UNICHAR* pBuffer = new UNICHAR[iLength];
	appStrcpy(pBuffer,TEXT(""));
	return unixToUNICODE(pBuffer,str);
    unguardSlow;
}


CORE_API void unixDetectUNICODE( void )
{
    guard(unixDetectUNICODE);

    unguard;
}
#endif


#if UNICODE_BY_HAND
CORE_API UNICHAR* wcscpy( UNICHAR* _Dest, const UNICHAR* Src)
{
    guardSlow(wcscpy)

    UNICHAR *Dest = _Dest;

    while (*Src)
    {
        *Dest = *Src;
        Dest++;
        Src++;
    }

    *Dest = 0;

    return(_Dest);

    unguardSlow;
}


CORE_API UNICHAR* wcsncpy( UNICHAR* _Dest, const UNICHAR* Src, INT MaxLen )
{
    guardSlow(wcsncpy)

    UNICHAR *Dest = _Dest;

    if (MaxLen <= 0)
        return(Dest);

    MaxLen--;  // always leave room for null char.
    for (INT i = 0; ((i < MaxLen) && (*Src)); i++)
    {
        *Dest = *Src;
        Dest++;
        Src++;
    }

    *Dest = 0;

    return(Dest);

    unguardSlow;
}


CORE_API INT wcslen( const UNICHAR* String )
{
    guardSlow(wcslen);

    INT retval = 0;
    for (retval = 0; *String; String++)
        retval++;

    return(retval);

    unguardSlow;
}


CORE_API INT wcscmp( const UNICHAR* Str1, const UNICHAR *Str2 )
{
    guardSlow(wcscmp);

    while (true)
    {
        UNICHAR ch1 = *Str1;
        UNICHAR ch2 = *Str2;

        if ((ch1 == 0) && (ch1 == ch2))
            return(0);

        if (ch1 < ch2)
            return(-1);
        else if (ch1 > ch2)
            return(1);

        Str1++;
        Str2++;
    }

    return(1);  // shouldn't ever hit this.

    unguardSlow;
}


CORE_API INT wcsncmp( const UNICHAR* Str1, const UNICHAR *Str2, INT max )
{
    guardSlow(wcscmp);

    INT i = 0;
    while (true)
    {
        UNICHAR ch1 = *Str1;
        UNICHAR ch2 = *Str2;

        if (i == max)
            return(0);

        if ((ch1 == 0) && (ch1 == ch2))
            return(0);

        if (ch1 < ch2)
            return(-1);
        else if (ch1 > ch2)
            return(1);

        i++;
        Str1++;
        Str2++;
    }

    return(1);  // shouldn't ever hit this.

    unguardSlow;
}


CORE_API INT _wcsicmp( const UNICHAR* String1, const UNICHAR* String2 )
{
    guardSlow(_wcsicmp);

    while (true)
    {
        int ch1 = toupper((int) *String1);
        int ch2 = toupper((int) *String2);

        if ((ch1 == 0) && (ch1 == ch2))
            return(0);

        if (ch1 < ch2)
            return(-1);
        else if (ch1 > ch2)
            return(1);

        String1++;
        String2++;
    }

    return(1);  // shouldn't ever hit this.

    unguardSlow;
}



CORE_API INT _wcsnicmp( const UNICHAR* Str1, const UNICHAR *Str2, INT max )
{
    guardSlow(_wcsnicmp);

    INT i = 0;
    while (true)
    {
        UNICHAR ch1 = toupper((int) *Str1);
        UNICHAR ch2 = toupper((int) *Str2);

        if (i == max)
            return(0);

        if ((ch1 == 0) && (ch1 == ch2))
            return(0);

        if (ch1 < ch2)
            return(-1);
        else if (ch1 > ch2)
            return(1);

        i++;
        Str1++;
        Str2++;
    }

    return(1);  // shouldn't ever hit this.

    unguardSlow;
}


CORE_API UNICHAR* wcschr( const UNICHAR* String, const UNICHAR Find )
{
    guardSlow(wcschr);

    while (*String)
    {
        if (*String == Find)
            return((UNICHAR *) String);

        String++;
    }

    return(NULL);

    unguardSlow;
}


CORE_API UNICHAR* wcsstr( const UNICHAR* String, const UNICHAR* Find )
{
    guardSlow(wcsstr);
    INT findlen = wcslen(Find);

    while (true)
    {
        String = wcschr(String, *Find);
        if ( String == NULL)
            return(NULL);

        if (wcsncmp(String, Find, findlen) == 0)
            return((UNICHAR *) String);

        String++;
    }

    return(NULL);  // shouldn't ever hit this point.
    unguardSlow;
}


CORE_API UNICHAR* wcscat( UNICHAR* String, const UNICHAR *Add )
{
    guardSlow(wcscat);
    wcscpy(String + wcslen(String), Add);
    return(String);
    unguardSlow;
}


CORE_API UNICHAR* _wcsupr( UNICHAR* String )
{
    guardSlow(_wcsupr);
    for (UNICHAR *ptr = String; *ptr; ptr++)
        *ptr = (UNICHAR) toupper((int) *ptr);

    return(String);
    unguardSlow;
}


CORE_API INT _wtoi( const UNICHAR* Str )
{
    char *ansistr = TCHAR_TO_ANSI(Str);
    return(atoi(ansistr));
}


CORE_API INT wcstoul( const TCHAR* Start, TCHAR** End, INT Base )
{
    ANSICHAR* Ansi = TCHAR_TO_ANSI(Start);
    ANSICHAR* AnsiEnd;
    INT Result = strtoul(Ansi, &AnsiEnd, Base);
    if( End )
        *End = (TCHAR*)Start + (AnsiEnd-Ansi);
    return Result;
}

// glibc's wide functions expect a 4-byte wchar_t, so this scans ANSI copies with sscanf. It supports
// the plain %d, %f and %s conversions the importers use and widens %s results into their TCHAR buffers.
// The format follows the input string as a variadic argument to keep this apart from glibc's swscanf.
CORE_API INT swscanf( const UNICHAR* Str, ... )
{
    va_list Args;
    va_start( Args, Str );
    const UNICHAR* Fmt = va_arg( Args, const UNICHAR* );

    enum { MAX_CONVERSIONS=16, MAX_STRING=256 };
    void* Targets[MAX_CONVERSIONS] = {};
    UNICHAR* WideTargets[MAX_CONVERSIONS];
    ANSICHAR Strings[MAX_CONVERSIONS][MAX_STRING];
    ANSICHAR AnsiFmt[1024];
    INT Count=0, Len=0;
    for( const UNICHAR* F=Fmt; *F && Len<(INT)sizeof(AnsiFmt)-8; F++ )
    {
        AnsiFmt[Len++] = (ANSICHAR) *F;
        if( F[0]!='%' )
            continue;
        if( F[1]=='%' )
        {
            AnsiFmt[Len++] = (ANSICHAR) *++F;
            continue;
        }
        check(Count<MAX_CONVERSIONS);
        if( F[1]=='s' )
        {
            // Bounded, because the conversion lands in a fixed buffer first.
            Len += sprintf( AnsiFmt+Len, "%d", MAX_STRING-1 );
            WideTargets[Count] = va_arg( Args, UNICHAR* );
            Targets[Count] = Strings[Count];
        }
        else
        {
            WideTargets[Count] = NULL;
            Targets[Count] = va_arg( Args, void* );
        }
        Count++;
    }
    AnsiFmt[Len] = 0;
    va_end( Args );

    INT StrLen = appStrlen( Str );
    ANSICHAR* AnsiStr = (ANSICHAR*) appAlloca( StrLen+1 );
    for( INT i=0; i<=StrLen; i++ )
        AnsiStr[i] = (ANSICHAR) Str[i];

    INT Result = sscanf( AnsiStr, AnsiFmt, Targets[0], Targets[1], Targets[2], Targets[3], Targets[4], Targets[5],
        Targets[6], Targets[7], Targets[8], Targets[9], Targets[10], Targets[11], Targets[12], Targets[13],
        Targets[14], Targets[15] );
    for( INT i=0; i<Result && i<Count; i++ )
        if( WideTargets[i] )
            for( INT j=0; (WideTargets[i][j]=(UNICHAR)Strings[i][j])!=0; j++ );
    return Result;
}

CORE_API INT wvsnprintf( TCHAR *buf, INT max, const TCHAR *fmt, va_list args )
{
    if (fmt == NULL)
    {
        if ((max > 0) && (buf != NULL))
            *buf = 0;
        return(0);
    }
    if ((max <= 0) || (buf == NULL))
        return(0);

    TCHAR *src = (TCHAR *) appAlloca((wcslen(fmt) + 1) * sizeof (TCHAR));
    wcscpy(src, fmt);

    TCHAR *dst = buf;
    TCHAR *enddst = dst + (max - 1);

    while ((*src) && (dst < enddst))
    {
        if (*src != '%')
        {
            *dst = *src;
            dst++;
            src++;
            continue;
        }

        TCHAR *percent_ptr = src;
        INT fieldlen = -1;
        INT precisionlen = -1;

        src++; // skip the '%' char...

        while ((*src == ' ') && (dst < enddst))
        {
            *dst = ' ';
            dst++;
            src++;
        }
        if (dst >= enddst)
            break;

            // check for field width requests...
        if ((*src == '-') || ((*src >= '0') && (*src <= '9')))
        {
            TCHAR *ptr = src + 1;
            while ((*ptr >= '0') && (*ptr <= '9'))
                ptr++;

            TCHAR ch = *ptr;
            *ptr = '\0';
            fieldlen = atoi(TCHAR_TO_ANSI(src));
            *ptr = ch;

            src = ptr;
        }

        if (*src == '.')
        {
            TCHAR *ptr = src + 1;
            while ((*ptr >= '0') && (*ptr <= '9'))
                ptr++;

            TCHAR ch = *ptr;
            *ptr = '\0';
            precisionlen = atoi(TCHAR_TO_ANSI(src + 1));
            *ptr = ch;
            src = ptr;
        }

        if (*src == 'l')  /* might be meaningless; let it slide. */
            src++;

        // Longer conversions would not fit the ANSI format buffers below.
        if (src - percent_ptr > 16)
        {
            if (*src)
                src++;
            continue;
        }

        switch (*src)
        {
            case '%':
            {
                src++;
                *dst = '%';
                dst++;
            }
            break;

            case 'c':
            {
                TCHAR val = (TCHAR) va_arg(args, int);
                src++;
                *dst = val;
                dst++;
            }
            break;

            case 'd':
            case 'i':
            case 'X':
            case 'x':
            case 'u':
            {
                src++;
                int val = va_arg(args, int);
                ANSICHAR ansinum[30];
                ANSICHAR fmtbuf[30];

                // Yes, this is lame.
                INT cpyidx = 0;
                while (percent_ptr < src)
                {
                    fmtbuf[cpyidx] = (ANSICHAR) *percent_ptr;
                    percent_ptr++;
                    cpyidx++;
                }
                fmtbuf[cpyidx] = 0;

                int rc = Min<int>(snprintf(ansinum, sizeof (ansinum), fmtbuf, val), sizeof (ansinum) - 1);
                if ((dst + rc) > enddst)
                    rc = enddst - dst;
                for (int i = 0; i < rc; i++)
                {
                    *dst = (TCHAR) ansinum[i];
                    dst++;
                }
            }
            break;

            case 'I':
            {
                if ((src[1] != '6') || (src[2] != '4') || (src[3] == 0))
                {
                    debugf(TEXT("Unknown percent in UnUnix.cpp::wvsnprintf()."));
                    unicode_str_to_stdout(fmt);
                    src++;  // skip it, I guess.
                    break;
                }

                src += 4;
                QWORD val = va_arg(args, QWORD);
                ANSICHAR ansinum[60];
                ANSICHAR fmtbuf[30];
                strcpy(fmtbuf, "%L");
                percent_ptr += 4;

                // Yes, this is lame.
                INT cpyidx = 2;
                while (percent_ptr < src)
                {
                    fmtbuf[cpyidx] = (ANSICHAR) *percent_ptr;
                    percent_ptr++;
                    cpyidx++;
                }
                fmtbuf[cpyidx] = 0;

                int rc = Min<int>(snprintf(ansinum, sizeof (ansinum), fmtbuf, val), sizeof (ansinum) - 1);
                if ((dst + rc) > enddst)
                    rc = enddst - dst;
                for (int i = 0; i < rc; i++)
                {
                    *dst = (TCHAR) ansinum[i];
                    dst++;
                }
            }
            break;

            case 'f':
            {
                src++;
                double val = va_arg(args, double);
                ANSICHAR ansinum[30];
                ANSICHAR fmtbuf[30];

                // Yes, this is lame.
                INT cpyidx = 0;
                while (percent_ptr < src)
                {
                    fmtbuf[cpyidx] = (ANSICHAR) *percent_ptr;
                    percent_ptr++;
                    cpyidx++;
                }
                fmtbuf[cpyidx] = 0;

                int rc = Min<int>(snprintf(ansinum, sizeof (ansinum), fmtbuf, val), sizeof (ansinum) - 1);
                if ((dst + rc) > enddst)
                    rc = enddst - dst;
                for (int i = 0; i < rc; i++)
                {
                    *dst = (TCHAR) ansinum[i];
                    dst++;
                }
            }
            break;

            case 's':
            {
                src++;
                TCHAR *val = va_arg(args, TCHAR *);
                if (val == NULL)
                    val = TEXT("(null)");

                int rc = wcslen(val);
                if ((dst + rc) > enddst)
                    rc = enddst - dst;
                for (int i = 0; i < rc; i++)
                {
                    *dst = *val;
                    dst++;
                    val++;
                }
            }
            break;

            default:
                if (*src)
                    src++;  // skip char, I guess.
                debugf(TEXT("Unknown percent in UnUnix.cpp::wvsnprintf()."));
                unicode_str_to_stdout(fmt);
                break;
        }
    }

    *dst = 0;  // null terminate the new string.
    return(dst - buf);
}


CORE_API INT wprintf( const TCHAR* fmt, ... )
{
    va_list args;
    TCHAR buf[1024];  // (*shrug*)

    va_start(args, fmt);
    INT rc = wvsnprintf(buf, sizeof (buf) / sizeof (TCHAR), fmt, args);
    va_end(args);

    if (GUnicodeOS)
        fwrite(buf, sizeof (TCHAR), rc, stdout);
    else
        fwrite(appToAnsi(buf), sizeof (ANSICHAR), rc, stdout);

    return(rc);
}

CORE_API INT iswspace( UNICHAR ch  )
{
    return((INT) isspace((int) ch));
}

CORE_API TCHAR *_itow( const INT Num, TCHAR *Buffer, const INT Radix )
{
    return(_i64tow((SQWORD) Num, Buffer, Radix));
}

CORE_API QWORD _wcstoui64( const TCHAR* Start, TCHAR** End, INT Base )
{
    check((Base >= 2) && (Base <= 36));

    while (*Start == ' ')
        Start++;

    const TCHAR *ptr = Start;
    while (1)
    {
        char ch = toupper((char) *ptr);

        if ((ch >= 'A') && (ch <= 'Z'))
        {
            if ((Base <= 10) || (ch >= ('A' + Base)))
                break;
        }

        else if ((ch >= '0') && (ch <= '9'))
        {
            if (ch >= ('0' + Base))
                break;
        }

        else
            break;

        ptr++;
    }

    if (End != NULL)
        *End = const_cast<TCHAR *>(ptr);

    QWORD retval = 0;
    QWORD accumulator = 1;
    while (--ptr >= Start)
    {
        char ch = toupper((char) *ptr);
        QWORD val = (((ch >= 'A') && (ch <= 'Z')) ? (ch - 'A') + 10 : ch - '0');
        retval += val * accumulator;
        accumulator *= (QWORD) Base;
    }

    return(retval);
}


CORE_API TCHAR* _ui64tow( QWORD Num, TCHAR *Buffer, INT Base )
{
    check((Base >= 2) && (Base <= 36));

    int bufidx = 1;
    for (QWORD x = Num; x >= Base; x /= Base)
        bufidx++;

    Buffer[bufidx] = 0;  /* null terminate where the end will be. */

    while (--bufidx >= 0)
    {
        int val = (int) (Num % Base);
        Buffer[bufidx] = ((val > 9) ? ('a' + (val - 10)) : ('0' + val));
        Num /= Base;
    }

    return(Buffer);
}

CORE_API TCHAR* _i64tow( SQWORD Num, TCHAR *Buffer, INT Base )
{
    check((Base >= 2) && (Base <= 36));

    int bufidx = 1;
    int negative = 0;
    if (Num < 0)
    {
        negative = 1;
        Num = -Num;
        bufidx++;
        Buffer[0] = '-';
    }

    for (QWORD x = Num; x >= Base; x /= Base)
        bufidx++;

    Buffer[bufidx] = 0;  /* null terminate where the end will be. */

    while ((--bufidx - negative) >= 0)
    {
        int val = (int) (Num % Base);
        Buffer[bufidx] = ((val > 9) ? ('a' + (val - 10)) : ('0' + val));
        Num /= Base;
    }

    return(Buffer);
}


CORE_API FLOAT _wtof( const TCHAR* Str )
{
    return((FLOAT) atof(appToAnsi(Str)));
}

#endif


/* Visual C++ compatibility. */
char *strlwr(char *str)
{
    for (char *p = str; *p; p++)
        *p = (char) tolower((int) *p);

    return(str);
}


CORE_API const UBOOL appMsgf( INT Type, const TCHAR* Fmt, ... )
{
	TCHAR TempStr[4096]=TEXT("");

	GET_VARARGS( TempStr, ARRAY_COUNT(TempStr), Fmt, Fmt );

    debugf( NAME_Warning, TEXT("appMsgf(): %s"), TempStr );

    return 1;
}

/*-----------------------------------------------------------------------------
	Commands.
-----------------------------------------------------------------------------*/

UBOOL appPlatformExec( const TCHAR* Cmd, FOutputDevice& Ar )
{
	if( ParseCommand(&Cmd,TEXT("MEMSTAT")) )
	{
		//!UNIX No MEMSTAT command.
		Ar.Logf( TEXT("MEMSTAT command not available.") );
		return 1;
	}
	else if( ParseCommand(&Cmd,TEXT("EXIT")) )
	{
		Ar.Log( TEXT("Closing by request") );
		appRequestExit( 0 );
		return 1;
	}
	else if( ParseCommand(&Cmd,TEXT("APP")) )
	{
		//!UNIX No APP command.
		Ar.Logf( TEXT("APP command not available.") );
		return 1;
	}
	else if( ParseCommand( &Cmd, TEXT("RELAUNCH") ) )
	{
		debugf( TEXT("Relaunch: %s"), Cmd );
		GConfig->Flush( 0 );

#if UT_IOS
		// An app can't start a copy of itself, and iOS suspends a server in the background.
		Ar.Logf( TEXT("This device can't run a dedicated server. Turn off Dedicated to host the game while you play.") );
		return 1;
#elif UT_SANDBOXED
		// Neither an app nor a page can start a copy of itself. SDLLaunch passes the arguments to its server service, or to the reloaded page.
		if( !ParseParam( Cmd, TEXT("SERVER") ) )
		{
			Ar.Logf( TEXT("Only a dedicated server can be relaunched here.") );
			return 1;
		}
		GUnixSpawnOnExit = new TCHAR[appStrlen(Cmd) + 1];
		appStrcpy( GUnixSpawnOnExit, Cmd );
#else
		// As on Windows: the same executable reads the command from the file, so no quoting is lost on the way.
		// Relative, so the file manager puts it where the new process reads it.
		if( *Cmd )
			verify(appSaveStringToFile( FString(Cmd), TEXT("ServerCommand.txt"), GFileManager ));
		const TCHAR* Args = *Cmd ? TEXT("COMMAND=ServerCommand.txt") : TEXT("");
		GUnixSpawnOnExit = new TCHAR[appStrlen(Args) + 1];
		appStrcpy( GUnixSpawnOnExit, Args );
#endif

        appRequestExit( 0 );
		return 1;
	}
	else return 0;
}

/*-----------------------------------------------------------------------------
	Exit.
-----------------------------------------------------------------------------*/

//
// Immediate exit.
//
CORE_API void appRequestExit( UBOOL Force )
{
	guard(appForceExit);
	debugf( TEXT("appRequestExit(%i)"), Force );
	if( Force )
	{
		// Force immediate exit. Dangerous because config code isn't flushed, etc.
		exit( 1 );
	}
	else
	{
		// Tell the platform specific code we want to exit cleanly from the main loop.
		//!UNIX No quit message in UNIX.
		GIsRequestingExit = 1;
	}
	unguard;
}

/*-----------------------------------------------------------------------------
	Shared libraries.
-----------------------------------------------------------------------------*/

#if UT_NO_DLOPEN
// Generated by the build from the list of linked modules.
extern "C" void* appLinkedPackage( const char* Symbol );
#endif

//
// Load a library.
//
void* appGetDllHandle( const TCHAR* Filename )
{
	guard(appGetDllHandle);

	void *Result = NULL;

	check(Filename);
	const TCHAR* PackageName = Filename;
	TCHAR* Cur;
	TCHAR* Test = appStaticString1024();

	// Get GLoadedPackage symbol name from full path.
 	while( (Cur = appStrchr( PackageName, '/' )) != NULL )
		PackageName = Cur + 1;
 	while( (Cur = appStrchr( PackageName, '\\' )) != NULL )
		PackageName = Cur + 1;
	appSprintf( Test, TEXT("GLoaded%s"), PackageName );
	if( (Cur = appStrchr( Test, '.' )) != NULL )
		*Cur = '\0';

#if UT_NO_DLOPEN
	return appLinkedPackage( appToAnsi(Test) );
#else
	const char* Error;
	dlerror();	// Clear any error condition.

	// Check if the library was linked to the executable.
#if __ANDROID__
	// The engine is libmain.so, loaded RTLD_LOCAL by the Java side, so the global scope doesn't hold its symbols.
	Dl_info Self;
	dladdr( (void*)&appGetDllHandle, &Self );
	Result = (void*)dlopen( Self.dli_fname, RTLD_NOW | RTLD_NOLOAD );
#else
	Result = (void*)dlopen( NULL, RTLD_NOW | RTLD_GLOBAL );
#endif
	Error = dlerror();
	if( Error != NULL )
		debugf( TEXT("dlerror(): %s"), Error );
	else
	{
		// Only dlerror's verdict on the lookup is needed.
		(void)dlsym( Result, appToAnsi(Test) ); // NOLINT(bugprone-unused-return-value)
		Error = dlerror();
		if( Error == NULL )
			return Result;
	}

	// Load the new library.
#if __APPLE__
	// macOS searches no folder of the executable for a bare name. The rpath points at the modules, in a build folder and in the bundle.
	FString Path = appStrchr( Filename, '/' ) ? FString(Filename) : FString(TEXT("@rpath/")) + Filename;
#else
	FString Path = Filename;
#endif
	Result = (void*)dlopen( appToAnsi(*Path), RTLD_NOW | RTLD_GLOBAL );
	if( Result == NULL )
	{
		Result = (void*)dlopen( appToAnsi(*(Path + DLLEXT)), RTLD_NOW | RTLD_GLOBAL );
		// A module that is there but fails to load is missing one of its own libraries, which only this names.
		if( Result == NULL && access( appToAnsi(*(Path + DLLEXT)), F_OK ) == 0 )
		{
			Error = dlerror();
			debugf( NAME_Warning, TEXT("%s"), ANSI_TO_TCHAR(Error) );
		}
	}

	if (Result != NULL)
	{
		const char *envr = getenv("UNREAL_PAUSE_ON_DLOPEN");
		if (envr)
		{
			const TCHAR *libname = ANSI_TO_TCHAR(envr);
			if (appStrfind(Filename, libname))
			{
				printf("%s loaded. Sleeping ten seconds...\n", envr);
				sleep(10);
			}
		}
	}

	return Result;
#endif
	unguard;
}

//
// Free a library.
//
void appFreeDllHandle( void* DllHandle )
{
	guard(appFreeDllHandle);
	check(DllHandle);

	if (DllHandle == (void *) -1)
		return;

#if !UT_NO_DLOPEN
	dlclose( DllHandle );
#endif

	unguard;
}

//
// Lookup the address of a shared library function.
//
void* appGetDllExport( void* DllHandle, const TCHAR* ProcName )
{
	guard(appGetDllExport);
	check(DllHandle);
	check(ProcName);

#if UT_NO_DLOPEN
	return NULL;
#else
	void* Result = NULL;

	const char *Error;

	dlerror();	// Clear any error condition.

	Result = (void*)dlsym( DllHandle, appToAnsi(ProcName) );
	Error = dlerror();
	if( Error != NULL )
		debugf( TEXT("dlerror: %s"), ANSI_TO_TCHAR(Error) );

	return Result;
#endif

	unguard;
}

//
// Break the debugger.
//
void appDebugBreak()
{
	guard(appDebugBreak);
	raise(SIGTRAP);
	unguard;
}

//
// IsDebuggerPresent()
//
UBOOL appIsDebuggerPresent()
{
	// Does not need to be implemented.
	return 0;
}

/*-----------------------------------------------------------------------------
	External processes.
-----------------------------------------------------------------------------*/

static TMap<pid_t,int>* ExitCodeMap = NULL;

void* appCreateProc( const TCHAR* URL, const TCHAR* Parms )
{
	guard(appCreateProc);

	debugf( TEXT("Create Proc: %s %s"), URL, Parms );

#if UT_SANDBOXED
	// Apps can't start processes.
	return NULL;
#else
	TCHAR LocalParms[PATH_MAX] = TEXT("");
	appStrcpy(LocalParms, URL);
	appStrcat(LocalParms, TEXT(" "));
	appStrcat(LocalParms, Parms);

	pid_t pid = fork();
	if (pid == 0)
		_exit( system( appToAnsi(LocalParms) ) );

	return (void*) ((PTRINT) pid);
#endif
	unguard;
}

UBOOL appGetProcReturnCode( void* ProcHandle, INT* ReturnCode )
{
	guard(appGetProcReturnCode);
	int* p = ExitCodeMap->Find( (pid_t) ((PTRINT) ProcHandle) );
	if(p)
	{
		*ReturnCode = *p;
		ExitCodeMap->Remove( (pid_t) ((PTRINT) ProcHandle) );
		return 1;
	}
	return 0;
	unguard;
}

/*-----------------------------------------------------------------------------
	Signal Handling.
-----------------------------------------------------------------------------*/

static void HandleChild(int Signal)
{
	int Status;
	pid_t pid;
	while( (pid=waitpid(-1, &Status, WNOHANG)) > 0 )
		ExitCodeMap->Set( pid, WEXITSTATUS(Status) );
}

static pid_t mainPID;
static INT AlreadyAborting	= 0;
static INT SignalExit		= 0;
static INT SignalCritical	= 0;
static DOUBLE SignalExitTime	= 0;

static DOUBLE SignalClock()
{
	timespec Now;
	clock_gettime( CLOCK_MONOTONIC, &Now );
	return Now.tv_sec + Now.tv_nsec * 1e-9;
}

static void HandleSignal( int Signal )
{
	char* sig_text;
	switch (Signal)
	{
		case SIGHUP:
			sig_text = "Signal: SIGHUP [hangup]";
			SignalExit++;
			break;
		case SIGQUIT:
			sig_text = "Signal: SIGQUIT [quit]";
			SignalExit++;
			break;
		case SIGILL:
			sig_text = "Signal: SIGILL [illegal instruction]";
			SignalCritical++;
			break;
		case SIGTRAP:
			sig_text = "Signal: SIGTRAP [trap]";
			SignalCritical++;
			break;
		case SIGIOT:
			sig_text = "Signal: SIGIOT [iot trap]";
			SignalCritical++;
			break;
		case SIGBUS:
			sig_text = "Signal: SIGBUS [bus error]";
			SignalCritical++;
			break;
		case SIGFPE:
			sig_text = "Signal: SIGFPE [floating point exception]";
			SignalCritical++;
			break;
		case SIGSEGV:
			sig_text = "Signal: SIGSEGV [segmentation fault]";
			SignalCritical++;
			break;
		case SIGTERM:
			sig_text = "Signal: SIGTERM [terminate]";
			SignalExit++;
			break;
		case SIGINT:  // must have gone through HandleInterrupt previously.
			sig_text = "Signal: SIGINT [interrupt]";
			SignalCritical++;
			break;
		default:
			sig_text = "Signal: UNKNOWN SIGNAL [%i]";
			SignalCritical++;
			break;
	}

	// Process managers often signal the child and then its whole group. That copy must not abort the clean exit the first one began.
	if ( SignalExit == 1 && !SignalCritical && !GIsRequestingExit )
		SignalExitTime = SignalClock();
	else if ( SignalExit > 1 && !SignalCritical && SignalExitTime > 0 && SignalClock() - SignalExitTime < 1.0 )
	{
		SignalExit--;
		return;
	}

	if ( (SignalCritical > 0) || (SignalExit > 1) )
	{
		if (!AlreadyAborting)
		{
			// Avoid calling appExit again.
			AlreadyAborting = true;

			printf( "%s\n", sig_text );
			printf( "Aborting.\n\n" );
			printf( "\nCrash information will be saved to your logfile.\n" );

			#if UT_HAS_BACKTRACE
				void *aTrace[64];
				char **tString;
				int size = backtrace(aTrace, ARRAY_COUNT(aTrace));
				tString = backtrace_symbols(aTrace, size);
				debugf(TEXT("\nDeveloper Backtrace:"));
				for (int i = 0; i < size; i++)
					debugf(TEXT("[%2.i]  %s"), i+1, appFromAnsi(tString[i]));
			#endif

			if( SignalCritical )
			{
				// A second fault in here ends the process, the lines above must be in the log by then.
				GLog->Flush();
				appGuardHistory( 0 );
				// Exiting can block in a stuck driver.
				GLog->Flush();
			}

			// As HandleError does. It stops the static classes destroyed at exit from logging through the freed name table.
			GIsCriticalError = 1;
			appExit();
		}
		exit(1);
	}
	if ( SignalExit == 1 )
	{
		printf("%s\n", sig_text);
		printf("Requesting Exit.\n");
		appRequestExit( 0 );
	}
}


// Special case for CTRL-C.
static void HandleInterrupt( int Signal )
{
    check(Signal==SIGINT);

    if (getpid() == mainPID)
    {
        static bool alreadyTriggered = false;

        if (alreadyTriggered)
        {
            // User is mashing CTRL-C, or appRequestExit() work is deadlocked.
            // Pass SIGINT to our standard interrupt handler for panic crash.
            HandleSignal(Signal);
        }

        alreadyTriggered = true;

        if (GIsRunning)   // already in main loop.
        {
            // let the engine try to shut down cleanly.
            debugf(TEXT("CTRL-C has been pressed.\n"));
            appRequestExit(0);
        }

        else
        {
            // Need to force an immediate termination with _exit(),
            //  since things with static destructors may not be initialized
            //  yet! Otherwise, this could cause a confusing segfault in
            //  the normal exit() processing. Please note that calling
            //  appRequestExit(1) will result in a normal exit() call.
            printf("CTRL-C before main loop ... forcing exit.\n");
            _exit(42);  // all threads should die.
        }
    }
}


/*-----------------------------------------------------------------------------
	Link functions.
-----------------------------------------------------------------------------*/



// Arguments arrive in UTF-8. One that holds a space loses its quotes, as it always did here.
CORE_API void appArgsToCmdLine( INT argc, char** argv, INT First, TCHAR* Out, INT MaxLen )
{
	INT Len = 0;
	// A separator needs room for something after it
	for( INT i=First; i<argc && Len<MaxLen-2; i++ )
	{
		if( i>First )
			Out[Len++] = ' ';
		appFromUtf8( argv[i], Out+Len, MaxLen-Len );
		Len += appStrlen( Out+Len );
	}
	Out[Len] = 0;
}


#if !UT_SANDBOXED
// The new process outlives this one or replaces it, it must not keep this one's sockets, log and audio device open.
static INT SpawnDetached( char* const* Argv, UBOOL Search )
{
	posix_spawn_file_actions_t Actions;
	posix_spawn_file_actions_init( &Actions );
	posix_spawnattr_t Attr;
	posix_spawnattr_init( &Attr );
#if __APPLE__
	posix_spawnattr_setflags( &Attr, POSIX_SPAWN_CLOEXEC_DEFAULT );
	for( INT Fd=0; Fd<3; Fd++ )
		posix_spawn_file_actions_addinherit_np( &Actions, Fd );
#else
	posix_spawn_file_actions_addclosefrom_np( &Actions, 3 );
#endif
	pid_t Pid;
	INT Error = Search ? posix_spawnp( &Pid, Argv[0], &Actions, &Attr, Argv, environ ) : posix_spawn( &Pid, Argv[0], &Actions, &Attr, Argv, environ );
	posix_spawnattr_destroy( &Attr );
	posix_spawn_file_actions_destroy( &Actions );
	return Error;
}

// Out holds PATH_MAX bytes.
static UBOOL ExecutablePath( char* Out )
{
#if __APPLE__
	char Raw[PATH_MAX];
	uint32_t Size = sizeof(Raw);
	return _NSGetExecutablePath( Raw, &Size )==0 && realpath( Raw, Out );
#else
	ssize_t Len = readlink( "/proc/self/exe", Out, PATH_MAX-1 );
	// A path that fills the buffer may be cut off
	if( Len<=0 || Len>=PATH_MAX-1 )
		return 0;
	Out[Len] = 0;
	return 1;
#endif
}
#endif

//
// Launch a uniform resource locator (i.e. http://www.epicgames.com/unreal).
// This is expected to return immediately as the URL is launched by another
// task.
//
void appLaunchURL( const TCHAR* URL, const TCHAR* Parms, FString* Error )
{
	guard(appLaunchURL);

#if __EMSCRIPTEN__
	EM_ASM( window.open(UTF8ToString($0), '_blank', 'noopener'), appToUtf8(URL).GetTypedData() );
	if( Error )
		*Error = TEXT("");
#elif UT_SANDBOXED
	// No xdg-open here, the client opens it. A server without a client cannot.
	UBOOL Failed = !GLaunchURL || !GLaunchURL( URL );
	if( Error )
		*Error = Failed ? LocalizeError(TEXT("UrlFailed"),TEXT("Core")) : TEXT("");
#else
	// HandleChild reaps the process.
	char Url[PATH_MAX];
	appToUtf8( URL, Url, sizeof(Url) );
#if __APPLE__
	char Opener[] = "open";
#else
	char Opener[] = "xdg-open";
#endif
	char* Argv[] = { Opener, Url, NULL };
	UBOOL Failed = SpawnDetached( Argv, 1 ) != 0;
	if( Failed )
		debugf( NAME_Warning, TEXT("Couldn't run %s for %s"), appFromAnsi(Opener), URL );
	if( Error )
		*Error = Failed ? LocalizeError(TEXT("UrlFailed"),TEXT("Core")) : TEXT("");
#endif

	unguard;
}

/*-----------------------------------------------------------------------------
	Guids.
-----------------------------------------------------------------------------*/

//
// Create a new globally unique identifier.
//
CORE_API FGuid appCreateGuid()
{
	guard(appCreateGuid);

	// Random like CoCreateGuid on Windows, callers use it for secrets too.
	FGuid Result;
#if __APPLE__
	// The iOS SDK does not declare getentropy, arc4random_buf is on every Apple platform.
	arc4random_buf( &Result, sizeof(Result) );
#else
	verify( getentropy( &Result, sizeof(Result) )==0 );
#endif
	return Result;

	unguard;
}

/*-----------------------------------------------------------------------------
	Command line.
-----------------------------------------------------------------------------*/

// Get startup directory.
CORE_API const TCHAR* appBaseDir()
{
	guard(appBaseDir);
	static TCHAR BaseDir[PATH_MAX]=TEXT("");
	if( !BaseDir[0] )
	{
		ANSICHAR Dir[PATH_MAX] = "";
#if !UT_SANDBOXED
		// The folder of the executable, as on Windows, so the game starts from anywhere. A sandboxed launcher has
		// changed into the folder.
		if( !ExecutablePath( Dir ) )
			Dir[0] = 0;
		if( char* Slash = strrchr( Dir, '/' ) )
			*Slash = 0;
		else
			Dir[0] = 0;
#if __APPLE__
		// A bundle keeps the game folder in its resources, beside the folder of the executables.
		static const char Bundled[] = "/Contents/MacOS", Game[] = "/Contents/Resources/System";
		size_t Len = strlen( Dir );
		if( Len>=sizeof(Bundled)-1 && !strcmp( Dir+Len-(sizeof(Bundled)-1), Bundled ) && Len-(sizeof(Bundled)-1)+sizeof(Game)<=sizeof(Dir) )
			strcpy( Dir+Len-(sizeof(Bundled)-1), Game );
#endif
#endif
		if( !Dir[0] )
			getcwd( Dir, sizeof(Dir) );
		appFromUtf8( Dir, BaseDir, ARRAY_COUNT(BaseDir) );
		appStrcat( BaseDir, TEXT("/") );
	}
	return BaseDir;
	unguard;
}

// Get computer name.
CORE_API const TCHAR* appComputerName()
{
	guard(appComputerName);
	static TCHAR Result[256]=TEXT("");
	static ANSICHAR AnsiResult[256];
	if( !Result[0] )
	{
		gethostname( AnsiResult, sizeof(AnsiResult) );
		appStrcpy( Result, ANSI_TO_TCHAR(AnsiResult));
	}
	return Result;
	unguard;
}

// Get user name.
CORE_API const TCHAR* appUserName()
{
	guard(appUserName);
	static TCHAR Result[256]=TEXT("");
	// Horizon has no user database
#ifndef __SWITCH__
	if( !Result[0] )
	{
		ANSICHAR *str = getlogin();
		if( str )
			appStrncpy( Result, ANSI_TO_TCHAR(str), ARRAY_COUNT(Result) );
	}
#endif
	return Result;
	unguard;
}

// Get launch package base name.
CORE_API const TCHAR* appPackage()
{
	guard(appPackage);
	return(appStrcpy(appStaticString1024(), ANSI_TO_TCHAR(GModule)));
	unguard;
}



/*-----------------------------------------------------------------------------
	App init/exit.
-----------------------------------------------------------------------------*/

//
// Platform specific initialization.
//
void appPlatformPreInit()
{
#if UNICODE
    unixDetectUNICODE();
#endif

#if __ANDROID__
    // No OS enum exists for it, and the 64-bit Linux one is the closest to what servers expect.
    GRunningOS = OS_LINUX_X86_64;
    appSprintf(GMachineOS, TEXT("arm64 Android"));
#elif __EMSCRIPTEN__
    GRunningOS = OS_LINUX_X86_64;
    appSprintf(GMachineOS, TEXT("Web"));
#elif UT_IOS
    GRunningOS = OS_LINUX_X86_64;
    appSprintf(GMachineOS, TEXT("arm64 iOS"));
#elif __APPLE__
    GRunningOS = OS_LINUX_X86_64;
    appSprintf(GMachineOS, TEXT("arm64 macOS"));
#elif __SWITCH__
    GRunningOS = OS_LINUX_X86_64;
    appSprintf(GMachineOS, TEXT("Nintendo Switch"));
#elif defined __aarch64__
    GRunningOS = OS_LINUX_X86_64;
    appSprintf(GMachineOS, TEXT("arm64 Linux"));
#elif defined __x86_64__
    GRunningOS = OS_LINUX_X86_64;
    appSprintf(GMachineOS, TEXT("x86-64 Linux"));
#else
    GRunningOS = OS_LINUX_X86;
    appSprintf(GMachineOS, TEXT("x86 Linux"));
#endif

    mainPID = getpid();
}


#define DESIRED_FILE_HANDLES 1024
void appPlatformInit()
{
	guard(appPlatformInit);

	// System initialization.
	GSys = new USystem;
	GSys->AddToRoot();
	const TCHAR* Home = GFileManager->CalcHomeDir();
	const char* XdgCache = getenv("XDG_CACHE_HOME");
	if( XdgCache && XdgCache[0]=='/' )
		GSys->CachePath = appFromUtf8(XdgCache) * TEXT("ut2004");
	// Without a home folder the cache stays next to the game, as on Windows
	else if( Home==appBaseDir() )
		GSys->CachePath = FString(Home) + TEXT("../Cache");
#if __APPLE__
	// Beside Application Support, which holds the home folder.
	else
		GSys->CachePath = FString(Home) + TEXT("../../../Caches/UT2004");
#else
	else
		GSys->CachePath = FString(Home) + TEXT("../../.cache/ut2004");
#endif
	// Old mods such as AntiTCC 1.19 locate package files by the ".." that starts a retail relative path.
	// Relative to the file manager's base dir, because that is where it resolves writes.
	{
		FString BaseStr = Home;
		if( BaseStr.Right(1) != TEXT("/") )
			BaseStr += TEXT("/");
		const TCHAR* Base = *BaseStr;
		FString Target = GSys->CachePath + TEXT("/");
		INT Common = 0;
		for( INT i=0; Base[i] && Base[i]==(*Target)[i]; i++ )
			if( Base[i]=='/' )
				Common = i+1;
		FString Relative;
		for( INT i=Common; Base[i]; i++ )
			if( Base[i]=='/' )
				Relative += TEXT("../");
		Relative += Target.Mid( Common );
		if( Relative.Len() )
			GSys->CachePath = Relative.LeftChop( 1 );
	}
	for( INT i=0; i<GSys->Suppress.Num(); i++ )
		GSys->Suppress(i).SetFlags( RF_Suppress );

	// Randomize.
	srand( (unsigned)time( NULL ) );

	// Exit code handling
	ExitCodeMap = new TMap<pid_t,int>;

	debugf( NAME_Init, TEXT("OS Type=%s"), GMachineOS );

	// Horizon delivers no signals, a crash goes to the system's own report.
#ifndef __SWITCH__
	// A stack overflow leaves no stack for the handler to run on.
	static BYTE SignalStack[256*1024];
	stack_t AltStack;
	AltStack.ss_sp    = SignalStack;
	AltStack.ss_size  = sizeof(SignalStack);
	AltStack.ss_flags = 0;
	sigaltstack( &AltStack, NULL );

	struct sigaction SigAction;

	// Only try once.
	INT DefaultFlag			= SA_RESETHAND | SA_ONSTACK;

	SigAction.sa_handler	= HandleSignal;
	SigAction.sa_flags		= DefaultFlag;
	sigemptyset( &SigAction.sa_mask );
	sigaction( SIGSEGV, &SigAction, 0 );

	SigAction.sa_handler	= HandleSignal;
	SigAction.sa_flags		= DefaultFlag;
	sigemptyset( &SigAction.sa_mask );
	sigaction( SIGILL, &SigAction, 0 );

	// Try multiple times.
	DefaultFlag				= 0;

	SigAction.sa_handler	= HandleChild;
	SigAction.sa_flags		= 0;
	sigemptyset( &SigAction.sa_mask );
	sigaction(SIGCHLD, &SigAction, 0);

	SigAction.sa_handler	= HandleSignal;
	SigAction.sa_flags		= DefaultFlag;
	sigemptyset( &SigAction.sa_mask );
	sigaction( SIGHUP, &SigAction, 0 );

	SigAction.sa_handler	= HandleSignal;
	SigAction.sa_flags		= DefaultFlag;
	sigemptyset( &SigAction.sa_mask );
	sigaction( SIGQUIT, &SigAction, 0 );

	SigAction.sa_handler	= HandleSignal;
	SigAction.sa_flags		= DefaultFlag;
	sigemptyset( &SigAction.sa_mask );
	sigaction( SIGTRAP, &SigAction, 0 );

	SigAction.sa_handler	= HandleSignal;
	SigAction.sa_flags		= DefaultFlag;
	sigemptyset( &SigAction.sa_mask );
	sigaction( SIGIOT, &SigAction, 0 );

	SigAction.sa_handler	= HandleSignal;
	SigAction.sa_flags		= DefaultFlag;
	sigemptyset( &SigAction.sa_mask );
	sigaction( SIGBUS, &SigAction, 0 );

	SigAction.sa_handler	= HandleSignal;
	SigAction.sa_flags		= DefaultFlag;
	sigemptyset( &SigAction.sa_mask );
	sigaction( SIGFPE, &SigAction, 0 );

	SigAction.sa_handler	= HandleSignal;
	SigAction.sa_flags		= DefaultFlag;
	sigemptyset( &SigAction.sa_mask );
	sigaction( SIGTERM, &SigAction, 0 );

	SigAction.sa_handler	= HandleInterrupt;
	SigAction.sa_flags		= DefaultFlag;
	sigemptyset( &SigAction.sa_mask );
	sigaction( SIGINT, &SigAction, 0 );

	signal( SIGPIPE, SIG_IGN );
#endif

#ifdef RLIMIT_NOFILE
    // attempt to change max file handles for this process...
    struct rlimit rl;
    if (getrlimit(RLIMIT_NOFILE, &rl) != -1)
        debugf(NAME_Init, TEXT("File handle limit is soft=(%d), hard=(%d)."), (int) rl.rlim_cur, (int) rl.rlim_max);
    else
    {
        rl.rlim_cur = DESIRED_FILE_HANDLES; // wing it.
        rl.rlim_max = RLIM_INFINITY;
    }

    if ( ((rl.rlim_cur != RLIM_INFINITY) && (rl.rlim_cur < DESIRED_FILE_HANDLES)) ||
         ((rl.rlim_max != RLIM_INFINITY) && (rl.rlim_max < DESIRED_FILE_HANDLES)) )
    {
        bool changed = false;

        if ((rl.rlim_cur != RLIM_INFINITY) && (rl.rlim_cur < DESIRED_FILE_HANDLES))
            rl.rlim_cur = DESIRED_FILE_HANDLES;
        if ((rl.rlim_max != RLIM_INFINITY) && (rl.rlim_max < DESIRED_FILE_HANDLES))
            rl.rlim_max = RLIM_INFINITY;

        changed = (setrlimit(RLIMIT_NOFILE, &rl) != -1);
        if (!changed)
        {
            debugf(NAME_Init, TEXT("failed to set open file limit to %d, %d."), (int) rl.rlim_cur, (int) rl.rlim_max);
            rl.rlim_max = DESIRED_FILE_HANDLES;
            changed = (setrlimit(RLIMIT_NOFILE, &rl) != -1);
            if (!changed)
                debugf(NAME_Init, TEXT("failed to set open file limit to %d, %d."), (int) rl.rlim_cur, (int) rl.rlim_max);
        }

        if (changed)
        {
            getrlimit(RLIMIT_NOFILE, &rl);
            debugf(NAME_Init, TEXT("Changed file handle limit to soft=(%d), hard=(%d)."), (int) rl.rlim_cur, (int) rl.rlim_max);
        }
    }
#endif

	unguard;
}

void appPlatformPreExit()
{
}




void appPlatformExit()
{
	// A sandboxed launcher takes the command instead
#if !UT_SANDBOXED
	if( !GUnixSpawnOnExit )
		return;
	char Exe[PATH_MAX], Arg[64];
	if( !ExecutablePath( Exe ) )
	{
		fprintf( stderr, "Relaunching failed, the executable was not found\n" );
		return;
	}
	// The new process reads the inis, which appExit would otherwise write after it started
	if( GConfig )
		GConfig->Flush( 0 );
	appToUtf8( GUnixSpawnOnExit, Arg, sizeof(Arg) );
	char* Argv[] = { Exe, *Arg ? Arg : NULL, NULL };
	if( INT Error = SpawnDetached( Argv, 0 ) )
		fprintf( stderr, "Relaunching %s failed: %s\n", Exe, strerror(Error) );
#endif
}

/*-----------------------------------------------------------------------------
	Pathnames.
-----------------------------------------------------------------------------*/

#if __FILE_NOCASE
// See if file specified by (Path) exists with a different case. This
//  assumes that the directories specified exist with the given case, and
//  only looks at the file part of the path. The first file found via
//  readdir() is the one picked, which may not be the first in ASCII order.
//  If a file is found, (Path) is overwritten to reflect the new case, and
//  (true) is returned. If no file is found, (Path) is untouched, and (false)
//  is returned.
static bool find_alternate_filecase(char *Path)
{
    guard(find_alternate_filecase);

    bool retval = false;
    char *ptr = strrchr(Path, '/');
    char *filename = (ptr != NULL) ? ptr + 1 : Path;
    char *basedir = (ptr != NULL) ? Path : ((char *) ".");

    if (ptr != NULL)
        *ptr = '\0';  // separate dir and filename.

    // fast rejection: only check this if there's no wildcard in filename.
    if (strchr(filename, '*') == NULL)
    {
        DIR *dir = opendir(basedir);
        if (dir != NULL)
        {
            struct dirent *ent;
            while (((ent = readdir(dir)) != NULL) && (!retval))
            {
                if (strcasecmp(ent->d_name, filename) == 0)  // a match?
                {
                    strcpy(filename, ent->d_name);  // overwrite with new case.
                    retval = true;
                }
            }
            closedir(dir);
        }
    }

    if (ptr != NULL)
        *ptr = '/';  // recombine dir and filename into one path.

    return(retval);

    unguard;
}
#endif


// Convert pathname to Unix format.
// File names on disk are UTF-8
CORE_API char* appUnixPath( const TCHAR* Path )
{
	guard(appUnixPath);
	// The package server compresses on a thread of its own.
	static thread_local char UnixPath[1024];
	char* Cur = UnixPath;
	appToUtf8( Path, UnixPath, ARRAY_COUNT(UnixPath) );

	while( Cur = strchr( Cur, '\\' ) )
		*Cur = '/';

#if __FILE_NOCASE
    // fast rejection: only check this if the current path doesn't exist...
    if (access(UnixPath, F_OK) != 0)
    {
        Cur = UnixPath;
        if (*Cur == '/')
            Cur++;

        bool keep_looking = true;
        while (keep_looking)
        {
            Cur = strchr( Cur, '/' );
            if (Cur != NULL)
                *Cur = '\0';  // null-terminate so we have this chunk of path.

            // do insensitive check only if the current path doesn't exist...
            if (access(UnixPath, F_OK) != 0)
                keep_looking = find_alternate_filecase(UnixPath);

            if (Cur == NULL)
                keep_looking = false;
            else
            {
                *Cur = '/';   // reset string for next check.
                Cur++;
            }
        }
    }
#endif

	return UnixPath;
	unguard;
}


/*-----------------------------------------------------------------------------
	String functions.
-----------------------------------------------------------------------------*/

int stricmp( const char* s, const char* t )
{
	int	i;
	for( i = 0; tolower(s[i]) == tolower(t[i]); i++ )
		if( s[i] == '\0' )
			return 0;
	return s[i] - t[i];
}

int strnicmp( const char* s, const char* t, int n )
{
	int	i;
	if( n <= 0 )
		return 0;
	for( i = 0; tolower(s[i]) == tolower(t[i]); i++ )
		if( (s[i] == '\0') || (i == n - 1) )
			return 0;
	return s[i] - t[i];
}

// C linkage because the Karma libraries call it too.
extern "C" char* strupr( char* s )
{
	int	i;
	for( i = 0; s[i] != '\0'; i++ )
		s[i] = toupper(s[i]);
	return s;
}

#endif

/*-----------------------------------------------------------------------------
	The End.
-----------------------------------------------------------------------------*/

