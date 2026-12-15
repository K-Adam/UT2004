#include <arpa/inet.h>
#include <netdb.h>
#include <netinet/in.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <sys/reent.h>
#include <sys/socket.h>
#include <unistd.h>
#include <switch.h>
#include <SDL3/SDL_log.h>
#include <SDL3/SDL_messagebox.h>

// Before the engine's headers, whose macros break the standard ones.
#include <mutex>
#include "SDLLaunchContent.h"
#include "SDLLaunchPrivate.h"

extern "C" void __libc_fini_array();

// SDL logs to stderr, which goes nowhere on the console.
static void SDLCALL LogSdl( void* UserData, int Category, SDL_LogPriority Priority, const char* Message )
{
	svcOutputDebugString( Message, strlen(Message) );
}

static NifmRequest NetworkRequest;

// libnx calls these around main. Nothing else starts the sockets.
extern "C" void userAppInit()
{
	// libnx runs the static constructors but not the destructors, and the log file is flushed and closed by one
	atexit( __libc_fini_array );
	// Each blocking socket call holds a session. libdatachannel and libjuice keep a thread each in poll(), so the
	// default three would leave the game waiting on them.
	SocketInitConfig Config = *socketGetDefaultInitConfig();
	Config.num_bsd_sessions = 8;
	socketInitialize( &Config );
	// Without a request of its own an application gets no say in keeping the console online. Submitted without waiting,
	// the game also starts offline.
	if( R_SUCCEEDED( nifmInitialize( NifmServiceType_User ) ) && R_SUCCEEDED( nifmCreateRequest( &NetworkRequest, true ) ) )
		nifmRequestSubmit( &NetworkRequest );
	SDL_SetLogOutputFunction( LogSdl, NULL );
}

extern "C" void userAppExit()
{
	if( serviceIsActive( &NetworkRequest.s ) )
		nifmRequestClose( &NetworkRequest );
	nifmExit();
	socketExit();
}

// newlib leaves getentropy to the platform, and libnx has none.
extern "C" int _getentropy_r( struct _reent* Reent, void* Buffer, size_t Length )
{
	randomGet( Buffer, Length );
	return 0;
}

// newlib's pthread_detach ends here and libnx has none, so std::thread::detach would throw. libdatachannel detaches
// one cleanup thread per teardown, whose memory is then never given back, as a libnx thread cannot free itself.
extern "C" int __syscall_thread_detach( struct __pthread_t* Thread )
{
	return 0;
}

extern "C" int mbedtls_hardware_poll( void* Data, unsigned char* Output, size_t Length, size_t* OutLength )
{
	randomGet( Output, Length );
	*OutLength = Length;
	return 0;
}

extern "C" int64_t mbedtls_ms_time( void )
{
	return (int64_t)(armTicksToNs( armGetSystemTick() ) / 1000000);
}

// libnx has no pipe. libjuice and libdatachannel only use one to wake their poll loops, which two connected loopback
// UDP sockets do as well, as on Windows.
extern "C" int pipe( int Fds[2] )
{
	int S[2] = { socket( AF_INET, SOCK_DGRAM, 0 ), socket( AF_INET, SOCK_DGRAM, 0 ) };
	sockaddr_in Addr[2] = {};
	bool Ok = S[0]>=0 && S[1]>=0;
	for( int i=0; Ok && i<2; i++ )
	{
		Addr[i].sin_family = AF_INET;
		Addr[i].sin_addr.s_addr = htonl( INADDR_LOOPBACK );
		socklen_t Len = sizeof(Addr[i]);
		Ok = bind( S[i], (sockaddr*)&Addr[i], sizeof(Addr[i]) )==0 && getsockname( S[i], (sockaddr*)&Addr[i], &Len )==0;
	}
	Ok = Ok && connect( S[0], (sockaddr*)&Addr[1], sizeof(Addr[1]) )==0 && connect( S[1], (sockaddr*)&Addr[0], sizeof(Addr[0]) )==0;
	if( !Ok )
	{
		for( int Fd : S )
			if( Fd>=0 )
				close( Fd );
		return -1;
	}
	Fds[0] = S[0];
	Fds[1] = S[1];
	return 0;
}

// libjuice and libdatachannel only ask for numeric names, which need no call to the resolver service. Ryujinx does
// not implement that call at all.
extern "C" int __real_getnameinfo( const struct sockaddr* Addr, socklen_t AddrLen, char* Host, socklen_t HostLen, char* Serv, socklen_t ServLen, int Flags );
extern "C" int __wrap_getnameinfo( const struct sockaddr* Addr, socklen_t AddrLen, char* Host, socklen_t HostLen, char* Serv, socklen_t ServLen, int Flags )
{
	bool Numeric = (Flags & NI_NUMERICHOST) && ((Flags & NI_NUMERICSERV) || !Serv || !ServLen);
	if( !Numeric || !Addr || (Addr->sa_family!=AF_INET && Addr->sa_family!=AF_INET6) )
		return __real_getnameinfo( Addr, AddrLen, Host, HostLen, Serv, ServLen, Flags );
	const void* Ip;
	int Port;
	if( Addr->sa_family==AF_INET )
	{
		Ip = &((const sockaddr_in*)Addr)->sin_addr;
		Port = ntohs( ((const sockaddr_in*)Addr)->sin_port );
	}
	else
	{
		Ip = &((const sockaddr_in6*)Addr)->sin6_addr;
		Port = ntohs( ((const sockaddr_in6*)Addr)->sin6_port );
	}
	if( Host && HostLen && !inet_ntop( Addr->sa_family, Ip, Host, HostLen ) )
		return EAI_OVERFLOW;
	if( Serv && ServLen && snprintf( Serv, ServLen, "%d", Port )>=(int)ServLen )
		return EAI_OVERFLOW;
	return 0;
}

// Ryujinx leaves the socket type and protocol of the results empty, and libjuice copies them from there.
extern "C" int __real_getaddrinfo( const char* Node, const char* Service, const struct addrinfo* Hints, struct addrinfo** Result );
extern "C" int __wrap_getaddrinfo( const char* Node, const char* Service, const struct addrinfo* Hints, struct addrinfo** Result )
{
	int Error = __real_getaddrinfo( Node, Service, Hints, Result );
	if( Error==0 && Hints )
		for( addrinfo* Ai=*Result; Ai; Ai=Ai->ai_next )
		{
			if( !Ai->ai_socktype )
				Ai->ai_socktype = Hints->ai_socktype;
			if( !Ai->ai_protocol )
				Ai->ai_protocol = Hints->ai_protocol;
		}
	return Error;
}

// The emulator and nxlink show this as it comes, the log file is only complete after a clean exit.
class FOutputDeviceSwitch : public FOutputDevice
{
public:
	// The newest lines, for the dedicated server's screen. Other threads log too.
	std::vector<std::string> Lines;
	std::mutex LinesLock;

	void Serialize( const TCHAR* Data, EName Event )
	{
		if( Event == NAME_Title )
			return;
		TArray<ANSICHAR> Line = appToUtf8( *(FString(FName::SafeString(Event)) + TEXT(": ") + Data) );
		svcOutputDebugString( Line.GetTypedData(), strlen(Line.GetTypedData()) );
		if( GIsClient )
			return;
		std::lock_guard<std::mutex> Lock( LinesLock );
		if( Lines.size() >= 200 )
			Lines.erase( Lines.begin() );
		Lines.push_back( Line.GetTypedData() );
	}
};

// Never destroyed, the log file's destructor writes its last line through it at exit.
static FOutputDeviceSwitch* SwitchLog = new FOutputDeviceSwitch;
FOutputDevice* GSwitchLogHook = SwitchLog;

bool PumpServerScreen()
{
	bool Stop = PollServerScreen();
	// The server ticks far more often than the screen needs to change.
	static Uint64 Next = 0;
	if( SDL_GetTicks() < Next )
		return Stop;
	Next = SDL_GetTicks() + 250;
	std::vector<std::string> Copy;
	{
		std::lock_guard<std::mutex> Lock( SwitchLog->LinesLock );
		Copy = SwitchLog->Lines;
	}
	std::vector<const char*> Lines;
	for( const std::string& Line : Copy )
		Lines.push_back( Line.c_str() );
	DrawServerScreen( Lines.data(), (int)Lines.size() );
	return Stop;
}

static char ProgramPath[FS_MAX_PATH];

void RememberProgram( const char* Argv0 )
{
	if( Argv0 )
		snprintf( ProgramPath, sizeof(ProgramPath), "%s", Argv0 );
}

// A homebrew app cannot start another, so the loader starts this one again with the server's arguments once it exits.
void RelaunchAsServer( const TCHAR* Cmd )
{
	char Args[2048];
	snprintf( Args, sizeof(Args), "\"%s\" %s", ProgramPath, appToUtf8( Cmd ).GetTypedData() );
	if( !ProgramPath[0] || !envHasNextLoad() || R_FAILED( envSetNextLoad( ProgramPath, Args ) ) )
		SDL_ShowSimpleMessageBox( SDL_MESSAGEBOX_ERROR, "UT2004",
			"This loader cannot start UT2004 again as a dedicated server. Start it from the Homebrew Menu.", NULL );
}

void LoadCommandLineFile( TCHAR* CmdLine, INT MaxLen )
{
	FILE* File = fopen( "CommandLine.txt", "rb" );
	if( !File )
		return;
	char Text[4096] = "";
	size_t Len = fread( Text, 1, sizeof(Text)-1, File );
	fclose( File );
	Text[Len] = 0;
	Text[strcspn( Text, "\r\n" )] = 0;
	// Notepad saves UTF-8 with a byte order mark
	const char* Start = strncmp( Text, "\xEF\xBB\xBF", 3 ) == 0 ? Text + 3 : Text;
	appFromUtf8( Start, CmdLine, MaxLen );
}

// The Album starts homebrew as a library applet, with far less memory than the game needs.
bool StartedAsApplication()
{
	if( appletGetAppletType() == AppletType_Application )
		return true;
	SDL_ShowSimpleMessageBox( SDL_MESSAGEBOX_ERROR, "UT2004",
		"UT2004 cannot run from the Album. Hold R while starting any game to open the Homebrew Menu, then start UT2004 from there.", NULL );
	return false;
}

struct FEngineRun
{
	const TCHAR* CmdLine;
	int Result;
};

static void* EngineThread( void* Arg )
{
	FEngineRun* Run = (FEngineRun*)Arg;
	Run->Result = RunEngine( Run->CmdLine );
	return NULL;
}

// The main thread's stack is far smaller than the 8 MB that garbage collection and script recursion get on Linux.
int RunEngineWithLargeStack( const TCHAR* CmdLine )
{
	FEngineRun Run = { CmdLine, 1 };
	pthread_attr_t Attr;
	pthread_attr_init( &Attr );
	pthread_attr_setstacksize( &Attr, 8 * 1024 * 1024 );
	pthread_t Thread;
	if( pthread_create( &Thread, &Attr, EngineThread, &Run ) != 0 )
		return 1;
	pthread_join( Thread, NULL );
	return Run.Result;
}
