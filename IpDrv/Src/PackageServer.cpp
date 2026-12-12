// An HTTP server for the packages a joining client lacks, so a server needs no web host for its redirect.
// It builds no path from what a client sent.

// Standard headers go before the engine's, whose macros (check, min, max) break them.
#include <atomic>
#include <thread>

#include "UnIpDrv.h"

#if !__EMSCRIPTEN__

enum { MAX_CLIENTS = 32, MAX_CLIENTS_PER_ADDR = 4, MAX_REQUEST = 2048, REQUEST_SECONDS = 10, STALL_SECONDS = 30, CHUNK = 65536, CHUNKS_PER_TICK = 16 };

struct FPackageClient
{
	SOCKET Socket;
	DWORD Addr;
	DOUBLE Active;
	UBOOL Whole, Answered;
	TArray<ANSICHAR> Request;
	TArray<BYTE> Out;
	FArchive* File;
	INT FileLeft;
};

static struct
{
	UNetDriver* Driver;
	SOCKET Listen;
	UBOOL Listening;
	TArray<FPackageClient> Clients;
} GServer;

static const TCHAR* Section = TEXT("IpDrv.PackageServer");

// The file name SendPackageMap gives the client.
static FString RequestName( const FPackageInfo& Info )
{
	INT Start = 0;
	for( INT i=0; i<Info.URL.Len(); i++ )
		if( Info.URL[i]=='/' || Info.URL[i]=='\\' || Info.URL[i]==':' )
			Start = i + 1;
	return Info.URL.Mid( Start ) + COMPRESSED_EXTENSION;
}

static UBOOL Served( const FPackageInfo& Info )
{
	// Only a package clients may download has a URL.
	UNetDriver* Driver = GServer.Driver;
	return Info.URL.Len() && !(Driver->MaxDownloadSize>0 && GFileManager->FileSize( *Info.URL )>Driver->MaxDownloadSize);
}

// Compressing a large package takes seconds, which the players in the game would feel on its thread.
enum { PACK_Idle, PACK_Running, PACK_Failed };
static std::atomic<INT> GPackState;
static FString GPackFile;
static TArray<FString> GPackFailed;

// The compressed copy, made when a client first asks. The size in the name tells a changed package from its copy.
// Empty with Wait set while it is being made.
static FString PackedFile( const FPackageInfo& Info, UBOOL& Wait )
{
	FString Dir = GSys->CachePath * TEXT("Redirect");
	FString Name = FString::Printf( TEXT("%s-%i"), Info.Guid.String(), GFileManager->FileSize( *Info.URL ) );
	FString File = Dir * Name + COMPRESSED_EXTENSION;
	if( GPackState==PACK_Failed )
	{
		GPackFailed.AddUniqueItem( GPackFile );
		GPackState = PACK_Idle;
	}
	Wait = GPackState==PACK_Running;
	if( Wait || GPackFailed.FindItemIndex( File )!=INDEX_NONE )
		return TEXT("");
	if( GFileManager->FileSize( *File )>0 )
		return File;

	debugf( NAME_DevNet, TEXT("Package server: compressing %s"), *Info.URL );
	GFileManager->MakeDirectory( *Dir, 1 );
	Wait = 1;
	GPackState = PACK_Running;
	GPackFile = File;
	// A copy cut short must not be taken for a whole one.
	FString Temp = Dir * Name + TEXT(".tmp"), Source = Info.URL;
	std::thread( [File, Temp, Source]() mutable
	{
		UBOOL Done = GFileManager->Copy( *Temp, *Source, 1, 1, 0, FILECOPY_Compress, NULL )==COPY_OK
			&&	GFileManager->Move( *File, *(Temp + COMPRESSED_EXTENSION) );
		GPackState = Done ? PACK_Idle : PACK_Failed;
	} ).detach();
	return TEXT("");
}

static INT HexDigit( ANSICHAR C )
{
	return C>='0' && C<='9' ? C-'0' : (C|32)>='a' && (C|32)<='f' ? (C|32)-'a'+10 : -1;
}

static FString PercentDecode( const ANSICHAR* Start, const ANSICHAR* End )
{
	FString Result;
	for( const ANSICHAR* C=Start; C<End; C++ )
	{
		if( *C=='%' && C+2<End && HexDigit( C[1] )>=0 && HexDigit( C[2] )>=0 )
		{
			Result += FString::Printf( TEXT("%c"), (TCHAR)(HexDigit( C[1] )*16 + HexDigit( C[2] )) );
			C += 2;
		}
		else
			Result += FString::Printf( TEXT("%c"), (TCHAR)(BYTE)*C );
	}
	return Result;
}

// False while the package is being compressed.
static UBOOL Answer( FPackageClient& Client )
{
	UNetDriver* Driver = GServer.Driver;
	const ANSICHAR* Request = Client.Request.GetTypedData();
	FString File;
	if( Driver->AllowDownloads && !strncmp( Request, "GET /", 5 ) )
	{
		const ANSICHAR* End = Request + 5;
		while( *End && *End!=' ' && *End!='\r' && *End!='\n' )
			End++;
		FString Name = PercentDecode( Request + 5, End );
		// A proxy in front may serve under a folder.
		Name = Name.Mid( Name.InStr( TEXT("/"), 1 ) + 1 );
		for( INT i=0; i<Driver->MasterMap->List.Num() && !File.Len(); i++ )
		{
			const FPackageInfo& Info = Driver->MasterMap->List(i);
			UBOOL Wait = 0;
			if( appStricmp( *RequestName( Info ), *Name )==0 && Served( Info ) )
				File = PackedFile( Info, Wait );
			if( Wait )
				return 0;
		}
	}
	Client.Answered = 1;
	Client.File = File.Len() ? GFileManager->CreateFileReader( *File ) : NULL;
	FString Head;
	if( Client.File )
	{
		Client.FileLeft = Client.File->TotalSize();
		Head = FString::Printf( TEXT("HTTP/1.1 200 OK\r\nContent-Type: application/octet-stream\r\nContent-Length: %i\r\nAccess-Control-Allow-Origin: *\r\nConnection: close\r\n\r\n"), Client.FileLeft );
	}
	else
		Head = TEXT("HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
	Client.Out.Add( Head.Len() );
	for( INT i=0; i<Head.Len(); i++ )
		Client.Out(i) = (BYTE)Head[i];
	return 1;
}

// False when the client is finished or gone.
static UBOOL Serve( FPackageClient& Client, DOUBLE Now )
{
	if( !Client.Whole )
	{
		ANSICHAR Buffer[MAX_REQUEST];
		INT Count = recv( Client.Socket, Buffer, MAX_REQUEST - Client.Request.Num(), 0 );
		if( Count==0 || (Count==SOCKET_ERROR && WSAGetLastError()!=WSAEWOULDBLOCK) || Now-Client.Active>REQUEST_SECONDS )
			return 0;
		if( Count==SOCKET_ERROR )
			return 1;
		appMemcpy( &Client.Request( Client.Request.Add( Count ) ), Buffer, Count );
		Client.Request.AddItem( 0 );
		UBOOL Whole = strstr( Client.Request.GetTypedData(), "\r\n\r\n" )!=NULL;
		Client.Request.Pop();
		if( !Whole )
			return Client.Request.Num()<MAX_REQUEST;
		Client.Request.AddItem( 0 );
		Client.Whole = 1;
		Client.Active = Now;
	}
	if( !Client.Answered )
	{
		if( !Answer( Client ) )
			return Now-Client.Active<=STALL_SECONDS;
		Client.Active = Now;
	}
	// A client on a fast link takes all it is given, which would hold the game up for the whole file.
	for( INT Chunks=0; ; )
	{
		if( !Client.Out.Num() )
		{
			if( !Client.File || !Client.FileLeft )
				return 0;
			if( Chunks++==CHUNKS_PER_TICK )
				return 1;
			INT Count = Min<INT>( Client.FileLeft, CHUNK );
			Client.Out.Add( Count );
			Client.File->Serialize( Client.Out.GetData(), Count );
			if( Client.File->IsError() )
				return 0;
			Client.FileLeft -= Count;
		}
		INT Sent = send( Client.Socket, (char*)Client.Out.GetData(), Client.Out.Num(), MSG_NOSIGNAL );
		if( Sent==SOCKET_ERROR )
			return WSAGetLastError()==WSAEWOULDBLOCK && Now-Client.Active<=STALL_SECONDS;
		Client.Out.Remove( 0, Sent );
		Client.Active = Now;
	}
}

static void Drop( INT Index )
{
	FPackageClient& Client = GServer.Clients( Index );
	delete Client.File;
	shutdown( Client.Socket, 1 );
	closesocket( Client.Socket );
	GServer.Clients.Remove( Index );
}

// The address of the interface that leads to the internet. Connecting a UDP socket sends no packet.
static FString RouteHost()
{
	SOCKADDR_IN Addr;
	appMemzero( &Addr, sizeof(Addr) );
	Addr.sin_family = AF_INET;
	Addr.sin_port = htons( 53 );
	IpSetBytes( Addr.sin_addr, 1, 1, 1, 1 );
	SOCKLEN Size = sizeof(Addr);
	SOCKET Probe = socket( AF_INET, SOCK_DGRAM, IPPROTO_UDP );
	UBOOL Found = Probe!=INVALID_SOCKET && connect( Probe, (SOCKADDR*)&Addr, sizeof(Addr) )==0 && getsockname( Probe, (SOCKADDR*)&Addr, &Size )==0;
	if( Probe!=INVALID_SOCKET )
		closesocket( Probe );
	return Found ? IpString( Addr.sin_addr ) : TEXT("127.0.0.1");
}

static UBOOL PrivateHost( const FString& Host )
{
	DWORD Addr = ntohl( inet_addr( appToAnsi( *Host ) ) );
	return (Addr>>24)==10 || (Addr>>24)==127 || (Addr>>20)==0xAC1 || (Addr>>16)==0xC0A8;
}

void PackageServerStart( UNetDriver* Driver )
{
	guard(PackageServerStart);
	UBOOL Enabled = 0;
	GConfig->GetBool( Section, TEXT("bEnabled"), Enabled );
	if( !Enabled )
		return;
	// A level change makes its driver before the last level's is gone, the port stays with the new one.
	GServer.Driver = Driver;
	if( GServer.Listening )
		return;

	INT Port = 80;
	FString Host;
	GConfig->GetInt( Section, TEXT("ListenPort"), Port );
	GConfig->GetString( Section, TEXT("Host"), Host );

	SOCKADDR_IN Addr;
	appMemzero( &Addr, sizeof(Addr) );
	Addr.sin_family = AF_INET;
	Addr.sin_addr = getlocalbindaddr( *GLog );
	Addr.sin_port = htons( Port );
	SOCKLEN Size = sizeof(Addr);
	SOCKET Listen = socket( AF_INET, SOCK_STREAM, IPPROTO_TCP );
#if !_WIN32
	// Windows would let a second program take the port over.
	SetSocketReuseAddr( Listen );
#endif
	if( Listen==INVALID_SOCKET || bind( Listen, (SOCKADDR*)&Addr, sizeof(Addr) ) || listen( Listen, 16 ) || !SetNonBlocking( Listen )
	||	getsockname( Listen, (SOCKADDR*)&Addr, &Size ) )
	{
		GWarn->Logf( TEXT("Package server: cannot listen on port %i (%i)"), Port, WSAGetLastError() );
		if( Listen!=INVALID_SOCKET )
			closesocket( Listen );
		GServer.Driver = NULL;
		return;
	}
	GServer.Listen = Listen;
	GServer.Listening = 1;
	Port = ntohs( Addr.sin_port );

	DWORD Bound;
	IpGetInt( Addr.sin_addr, Bound );
	if( !Host.Len() )
		Host = Bound ? IpString( Addr.sin_addr ) : RouteHost();
	if( PrivateHost( Host ) )
		GWarn->Logf( TEXT("Package server: %s is a private address, set Host under [%s] for players outside the LAN"), *Host, Section );

	// Kept out of the ini, the address is found again at each start.
	UDownload* Redirect = (UDownload*)UHTTPDownload::StaticClass()->GetDefaultObject();
	// A full address is for a proxy in front, which this server knows nothing of.
	Redirect->DownloadParams = Host.InStr( TEXT("://") )>=0 ? Host : Port==80 ? FString::Printf( TEXT("http://%s/"), *Host ) : FString::Printf( TEXT("http://%s:%i/"), *Host, Port );
	Redirect->UseCompression = 1;
	debugf( NAME_Init, TEXT("Package server: %s"), *Redirect->DownloadParams );
	unguard;
}

void PackageServerTick( UNetDriver* Driver )
{
	guard(PackageServerTick);
	if( GServer.Driver!=Driver || !Driver->MasterMap )
		return;
	SOCKADDR_IN From;
	SOCKLEN FromSize = sizeof(From);
	for( SOCKET Socket; (Socket = accept( GServer.Listen, (SOCKADDR*)&From, &FromSize ))!=INVALID_SOCKET; FromSize=sizeof(From) )
	{
		DWORD Addr;
		IpGetInt( From.sin_addr, Addr );
		INT Same = 0;
		for( INT i=0; i<GServer.Clients.Num(); i++ )
			Same += GServer.Clients(i).Addr==Addr;
		if( GServer.Clients.Num()>=MAX_CLIENTS || (Same>=MAX_CLIENTS_PER_ADDR && !PrivateHost( IpString( From.sin_addr ) )) || !SetNonBlocking( Socket ) )
		{
			closesocket( Socket );
			continue;
		}
		FPackageClient& Client = *new(GServer.Clients)FPackageClient;
		Client.Socket = Socket;
		Client.Addr = Addr;
		Client.Active = appSeconds();
		Client.Whole = Client.Answered = 0;
		Client.File = NULL;
		Client.FileLeft = 0;
	}

	DOUBLE Now = appSeconds();
	for( INT i=GServer.Clients.Num()-1; i>=0; i-- )
		if( !Serve( GServer.Clients(i), Now ) )
			Drop( i );
	unguard;
}

void PackageServerStop( UNetDriver* Driver )
{
	guard(PackageServerStop);
	if( GServer.Driver!=Driver )
		return;
	while( GServer.Clients.Num() )
		Drop( 0 );
	closesocket( GServer.Listen );
	GServer.Listening = 0;
	GServer.Driver = NULL;
	unguard;
}

#else

void PackageServerStart( UNetDriver* ) {}
void PackageServerTick( UNetDriver* ) {}
void PackageServerStop( UNetDriver* ) {}

#endif
