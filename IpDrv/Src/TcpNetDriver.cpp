/*=============================================================================
	TcpNetDriver.cpp: Unreal TCP/IP driver.
	Copyright 1997-1999 Epic Games, Inc. All Rights Reserved.

Revision history:
	* Created by Tim Sweeney.
=============================================================================*/

// The system headers go before the engine's, whose macros break them
#pragma pack(push, 8)
#include <random>
#pragma pack(pop)

#include "UnIpDrv.h"
#include "UnTcpNetDriver.h"

/*-----------------------------------------------------------------------------
	Declarations.
-----------------------------------------------------------------------------*/

// Size of a UDP header.
#define IP_HEADER_SIZE     (20)
#define UDP_HEADER_SIZE    (IP_HEADER_SIZE+8)
#define SLIP_HEADER_SIZE   (UDP_HEADER_SIZE+4)
#define WINSOCK_MAX_PACKET (512)
#define NETWORK_MAX_PACKET (576)
#define WEBRTC_FALLBACK_TIME 5.0

// A connection exists from the first packet of an address, which may be forged. A real client answers the challenge
// within one round trip. The cap bounds what a flood from forged addresses can hold, evicting the oldest first.
#define UNCHALLENGED_LIFETIME	15.0
#define MAX_UNCHALLENGED		1024
// A full 64 player server takes about 320 a tick, more only starves the game.
#define MAX_DATAGRAMS_PER_TICK	4096

// Variables.
UBOOL GIpDrvInitialized;

/*-----------------------------------------------------------------------------
	UTcpipConnection.
-----------------------------------------------------------------------------*/

//
// Windows socket class.
//
// Constructors and destructors.
UTcpipConnection::UTcpipConnection( SOCKET InSocket, UNetDriver* InDriver, sockaddr_in InRemoteAddr, EConnectionState InState, UBOOL InOpenedLocally, const FURL& InURL )
:	UNetConnection	( InDriver, InURL )
,	Socket			( InSocket )
,	RemoteAddr		( InRemoteAddr )
,	OpenedLocally	( InOpenedLocally )
{
	guard(UTcpipConnection::UTcpipConnection);

	// Init the connection.
	State                 = InState;
	MaxPacket			  = WINSOCK_MAX_PACKET;
	PacketOverhead		  = SLIP_HEADER_SIZE;
	OpenedTime			  = GCurrentTime;
	InitOut();

	// In connecting, figure out IP address.
	if( InOpenedLocally )
	{
		const TCHAR* s = *InURL.Host;
		INT i;
		for( i=0; i<4 && s!=NULL && *s>='0' && *s<='9'; i++ )
		{
			s = appStrchr(s,'.');
			if( s )
				s++;
		}
		if( i==4 && !s )
		{
			// Get numerical address directly.
			IpSetInt(RemoteAddr.sin_addr, inet_addr( appToAnsi(*InURL.Host)));
		}
		else
		{
			// Create thread to resolve the address.
			ResolveInfo = new FResolveInfo( *InURL.Host );
		}
	}
	unguard;
}

void UTcpipConnection::LowLevelSend( void* Data, INT Count )
{
	guard(UTcpipConnection::LowLevelSend);
	if( ResolveInfo )
	{
		// If destination address isn't resolved yet, send nowhere.
		if( !ResolveInfo->Resolved() )
		{
			// Host name still resolving.
			return;
		}
		else if( ResolveInfo->GetError() )
		{
			// A name without an IPv4 address may still be joined over WebRTC, which the next tick tries
			if( URL.GetOption( TEXT("WebRTC="), NULL ) )
				return;
			// Host name resolution just now failed.
			debugf( NAME_Log, TEXT("%s"), ResolveInfo->GetError() );
			Driver->ServerConnection->State = USOCK_Closed;
			delete ResolveInfo;
			ResolveInfo = NULL;
			return;
		}
		else
		{
			// Host name resolution just now succeeded.
			RemoteAddr.sin_addr = ResolveInfo->GetAddr();
			debugf( TEXT("Resolved %s (%s)"), ResolveInfo->GetHostName(), *IpString(ResolveInfo->GetAddr()) );
			delete ResolveInfo;
			ResolveInfo = NULL;
		}
	}
	// Between losing the network and binding the game port again
	if( !Socket )
		return;
		// Send to remote.
	clockScope(Driver->SendCycles);
	sendto( Socket, (char *)Data, Count, 0, (sockaddr*)&RemoteAddr, sizeof(RemoteAddr) );
	unguard;
}

FString UTcpipConnection::LowLevelGetRemoteAddress()
{
	guard(UTcpipConnection::LowLevelGetRemoteAddress);
	// Favorites and saved admin logins are keyed by this text. Every host without an address has address 0,
	// and a server joined by its domain is found again after its address changed.
	if( Driver && Driver->ServerConnection==this && (HostTextSignal( *URL.Host ) || HostTextDomain( *URL.Host.Locs() )) )
		return FString::Printf( TEXT("%s:%i"), *URL.Host, URL.Port );
	return IpString(RemoteAddr.sin_addr,ntohs(RemoteAddr.sin_port));
	unguard;
}

FString UTcpipConnection::LowLevelDescribe()
{
	guard(UTcpipConnection::LowLevelDescribe);
	return FString::Printf
	(
		TEXT("%s %s state: %s"),
		*URL.Host,
		*IpString(RemoteAddr.sin_addr,ntohs(RemoteAddr.sin_port)),
			State==USOCK_Pending	?	TEXT("Pending")
		:	State==USOCK_Open		?	TEXT("Open")
		:	State==USOCK_Closed		?	TEXT("Closed")
		:								TEXT("Invalid")
	);
	unguard;
}

IMPLEMENT_CLASS(UTcpipConnection);

/*-----------------------------------------------------------------------------
	UTcpNetDriver.
-----------------------------------------------------------------------------*/

//
// Windows sockets network driver.
//
UBOOL UTcpNetDriver::InitConnect( FNetworkNotify* InNotify, FURL& ConnectURL, FString& Error )
{
	guard(UTcpNetDriver::InitConnect);
	if( !Super::InitConnect( InNotify, ConnectURL, Error ) )
		return 0;
	// Such a client never sends UDP, and a browser has no UDP socket to open. Nor has a web-only server one to answer,
	// or a host without an address. Every other server is tried over UDP first, its WebRTC details are for when that gets no answer.
	if( WebRtcOnly() || ConnectURL.GetOption(TEXT("WebOnly="), NULL) || HostTextSignal( *ConnectURL.Host ) )
	{
		// The pending level reads from its connection which way the join went
		ConnectURL.AddOption( TEXT("WebOnly=1") );
		if( !InitSockets( Error ) || !WebRtcConnect( ConnectURL, Error ) )
			return 0;
		UAssetDownload::Offer( ServerConnection );
		return 1;
	}
	ConnectTime = appSeconds();
	if( !InitBase( 1, InNotify, ConnectURL, Error ) )
		return 0;

	// Connect to remote.
	sockaddr_in TempAddr;
	TempAddr.sin_family           = AF_INET;
	TempAddr.sin_port             = htons(ConnectURL.Port);
	IpSetBytes(TempAddr.sin_addr, 0, 0, 0, 0);

	// Create new connection.
	ServerConnection = new UTcpipConnection( Socket, this, TempAddr, USOCK_Pending, 1, ConnectURL );
	debugf( NAME_DevNet, TEXT("Game client on port %i, rate %i"), ntohs(LocalAddr.sin_port), ServerConnection->CurrentNetSpeed );
	UAssetDownload::Offer( ServerConnection );

	// Create channel zero.
	GetServerConnection()->CreateChannel( CHTYPE_Control, 1, 0 );

	return 1;
	unguard;
}

UBOOL UTcpNetDriver::InitListen( FNetworkNotify* InNotify, FURL& LocalURL, FString& Error )
{
	guard(UTcpNetDriver::InitListen);
	if( !Super::InitListen( InNotify, LocalURL, Error ) )
		return 0;
	// Only the WebRTC port is opened, players reach it from the listing's WebRTC details
	if( WebRtcOnly() )
	{
		if( !InitSockets( Error ) )
			return 0;
		Parse( appCmdLine(), TEXT("PORT="), LocalURL.Port );
		LocalAddr.sin_family = AF_INET;
		LocalAddr.sin_addr = getlocalbindaddr( *GLog );
		LocalAddr.sin_port = htons( LocalURL.Port );
	}
	else
	if( !InitBase( 0, InNotify, LocalURL, Error ) )
		return 0;

	// Update result URL.
	LocalURL.Host = IpString(LocalAddr.sin_addr);
	LocalURL.Port = ntohs( LocalAddr.sin_port );
	debugf( NAME_DevNet, TEXT("TcpNetDriver on port %i"), LocalURL.Port );
	WebRtcListen();
	if( WebRtcOnly() && !WebRtc )
	{
		Error = TEXT("WebRTC listening failed");
		return 0;
	}
	PackageServerStart( this );

	return 1;
	unguard;
}

void UTcpNetDriver::TickDispatch( FLOAT DeltaTime )
{
	guard(UTcpNetDriver::TickDispatch);
	Super::TickDispatch( DeltaTime );

	FLOAT TCPNetDriverTime = 0.f;
	clock(TCPNetDriverTime);
	// Process all incoming packets.
	BYTE Data[NETWORK_MAX_PACKET];
	sockaddr_in FromAddr;
	if( ReopenPort )
		ReopenSocket();
	// A WebRTC only client has no UDP socket.
	for( INT Datagrams=0; Socket && Datagrams<MAX_DATAGRAMS_PER_TICK; Datagrams++ )
	{
		// Get data, if any.
		clock(RecvCycles);
		SOCKLEN FromSize = sizeof(FromAddr);
		INT Size = recvfrom( Socket, (char*)Data, sizeof(Data), 0, (sockaddr*)&FromAddr, &FromSize );
		unclock(RecvCycles);
		// Handle result.
		if( Size==SOCKET_ERROR )
		{
			INT Error = WSAGetLastError();
			if( Error == WSAEWOULDBLOCK )
			{
				// No data
				break;
			}
			else if( Error == WSAENETDOWN && ServerConnection )
			{
				ReopenPort = ntohs( LocalAddr.sin_port );
				ReopenSocket();
				break;
			}
			else
			{
                #ifdef __linux__
                    // Determine the IP address where the problem originated.
                    recvfrom(Socket, NULL, 0, MSG_ERRQUEUE, (sockaddr*)&FromAddr, &FromSize );
                #endif
                
				if( Error != UDP_ERR_PORT_UNREACH )
				{
					static UBOOL FirstError=1;
					if( FirstError )
						debugf( TEXT("UDP recvfrom error: %i from %s:%d"), Error, *IpString(FromAddr.sin_addr), ntohs(FromAddr.sin_port) );
					FirstError = 0;
					break;
				}
			}
		}
		if( Size!=SOCKET_ERROR && ReceivedRebind( Data, Size, FromAddr ) )
			continue;

		// Figure out which socket the received data came from. WebRTC connections share the address fields but never the socket.
		UTcpipConnection* Connection = NULL;
		if( GetServerConnection() && GetServerConnection()->GetClass()==UTcpipConnection::StaticClass() && IpMatches(GetServerConnection()->RemoteAddr,FromAddr) )
			Connection = GetServerConnection();
		for( INT i=0; i<ClientConnections.Num() && !Connection; i++ )
			if( ClientConnections(i)->GetClass()==UTcpipConnection::StaticClass() && IpMatches( ((UTcpipConnection*)ClientConnections(i))->RemoteAddr, FromAddr ) )
				Connection = (UTcpipConnection*)ClientConnections(i);

		if( Size==SOCKET_ERROR )
		{
			if( Connection )
			{
				if( Connection != GetServerConnection() )
				{
					// The client quit, or a NAT or firewall lost track of it for a moment, or someone forged the message.
					// A player who logged in is left to the timeout, which a forged message cannot bring forward.
					if( !Connection->PassedChallenge )
					{
						if (LogPortUnreach)
							debugf( TEXT("Received ICMP port unreachable from client %s:%d.  Disconnecting."), *IpString(FromAddr.sin_addr), ntohs(FromAddr.sin_port) );
						delete Connection;
					}
					else if( !Connection->LoggedPortUnreach )
					{
						Connection->LoggedPortUnreach = 1;
						debugf( TEXT("Received ICMP port unreachable from player %s:%d, keeping it"), *IpString(FromAddr.sin_addr), ntohs(FromAddr.sin_port) );
					}
				}
			}
			else
			{
				if (LogPortUnreach)
					debugf( TEXT("Received ICMP port unreachable from %s:%d.  No matching connection found."), *IpString(FromAddr.sin_addr), ntohs(FromAddr.sin_port) );
			}
		}
		else
		{
			// Go through existing connection list and see how many connections for this IP we have opened in the last minute.
			// Only those past the challenge count, the source of the others may be forged to lock its owner out.
			if( MaxConnPerIPPerMinute == 0 )
				MaxConnPerIPPerMinute = 5;
			INT SameIPCount=0;
			INT SameIPRangeCount = 0;
			INT Unchallenged = 0, SameIPUnchallenged = 0;
			UTcpipConnection *Oldest = NULL, *OldestSameIP = NULL;
			UBOOL CountRange = LimitConnPerIPRangePerMinute && (ClientConnections.Num() > 32);
			for( INT i=0; i<ClientConnections.Num() && !Connection; i++ )
			{
				UTcpipConnection* Other = (UTcpipConnection*)ClientConnections(i);
				if( !Other->PassedChallenge )
				{
					Unchallenged++;
					if( !Oldest || Other->OpenedTime<Oldest->OpenedTime )
						Oldest = Other;
					if( IpAddressMatches( Other->RemoteAddr, FromAddr ) )
					{
						SameIPUnchallenged++;
						if( !OldestSameIP || Other->OpenedTime<OldestSameIP->OpenedTime )
							OldestSameIP = Other;
					}
					continue;
				}
				UBOOL Recent = Other->OpenedTime > (GCurrentTime - 60.0);
				// Count connects from the same subnet, no more than 32 a minute, as many players as a server supports.
				if( CountRange && Recent && IpAddressRangeMatches( Other->RemoteAddr, FromAddr ) )
					SameIPRangeCount++;
				if( Recent && IpAddressMatches( Other->RemoteAddr, FromAddr ) )
					SameIPCount++;
			}

			if( (SameIPCount < MaxConnPerIPPerMinute) && (SameIPRangeCount < 32) )
			{
				// If we didn't find a client connection, maybe create a new one.
				if( !Connection && Notify->NotifyAcceptingConnection()==ACCEPTC_Accept )
				{
					// An address past its share replaces its own oldest, so one host cycling source ports cannot
					// push out other joins and a forged address cannot lock its owner out.
					if( SameIPUnchallenged>=2*MaxConnPerIPPerMinute )
						delete OldestSameIP;
					else if( Unchallenged>=MAX_UNCHALLENGED )
						delete Oldest;
					Connection = new UTcpipConnection( Socket, this, FromAddr, USOCK_Open, 0, FURL() );
					Connection->URL.Host = IpString(FromAddr.sin_addr);
					Notify->NotifyAcceptedConnection( Connection );
					ClientConnections.AddItem( Connection );
				}

	unclock(TCPNetDriverTime);
				// Send the packet to the connection for processing.
				if( Connection )
					Connection->ReceivedRawPacket( Data, Size );
	clock(TCPNetDriverTime);
			}
			else
			if( LogMaxConnPerIPPerMin )
				debugf( TEXT("More than %d logins per minute for %s.  Ignoring."), MaxConnPerIPPerMinute, *IpString(FromAddr.sin_addr) );
		}
	}
	for( INT i=0; i<ClientConnections.Num(); i++ )
	{
		UTcpipConnection* Other = (UTcpipConnection*)ClientConnections(i);
		if( !Other->PassedChallenge && GCurrentTime-Other->OpenedTime > UNCHALLENGED_LIFETIME )
			Other->State = USOCK_Closed;
	}
	unclock(TCPNetDriverTime);
	SendRebind();
	WebRtcTick();
	PackageServerTick( this );

	// A filtered game port never answers, the WebRTC port the server advertises may still get through
	UTcpipConnection* Pending = GetServerConnection();
	FResolveInfo* Lookup = Pending ? Pending->ResolveInfo : NULL;
	UBOOL NoAddress = Lookup && Lookup->Resolved() && Lookup->GetError();
	if( ConnectTime && Pending && Pending->Socket && Pending->State==USOCK_Pending && Pending->InPacketId==-1
	&&	(NoAddress || (!Lookup && appSeconds()-ConnectTime > WEBRTC_FALLBACK_TIME)) && Pending->URL.GetOption(TEXT("WebRTC="), NULL) )
	{
		ConnectTime = 0;
		debugf( TEXT("%s, trying WebRTC"), NoAddress ? Lookup->GetError() : TEXT("UDP got no answer") );
		FURL URL = Pending->URL;
		URL.AddOption( TEXT("WebOnly=1") );
		if( NoAddress )
		{
			delete Lookup;
			Pending->ResolveInfo = NULL;
			Pending->State = USOCK_Closed;
		}
		FString Error;
		if( WebRtcConnect( URL, Error ) )
		{
			closesocket( Socket );
			Socket = 0;
			UAssetDownload::Offer( ServerConnection );
			// Only the greeting went out before, and it is lost with the UDP connection
			ServerConnection->Logf( TEXT("HELLO REVISION=0 MINVER=%i VER=%i"), ENGINE_MIN_NET_VERSION, ENGINE_VERSION );
			ServerConnection->FlushNet();
		}
	}

	unguard;
}

FString UTcpNetDriver::LowLevelGetNetworkNumber()
{
	guard(UTcpNetDriver::LowLevelGetNetworkNumber);
	return IpString(LocalAddr.sin_addr);
	unguard;
}

void UTcpNetDriver::LowLevelDestroy()
{
	guard(UTcpNetDriver::LowLevelDestroy);
	WebRtcDestroy();
	PackageServerStop( this );

	// Close the socket.
	if( Socket )
	{
		if( closesocket(Socket) )
			debugf( NAME_Exit, TEXT("TcpNetDriver: Socket close error (%i)"), WSAGetLastError() );
		Socket=NULL;
		debugf( NAME_Exit, TEXT("Socket shut down") );
	}

	unguard;
}

// UTcpNetDriver interface.
UBOOL UTcpNetDriver::InitBase( UBOOL Connect, FNetworkNotify* InNotify, FURL& URL, FString& Error )
{
	guard(UTcpNetDriver::UTcpNetDriver);

	// Init WSA.
	if( !InitSockets( Error ) )
		return 0;

	INT Port = 0;
	UBOOL HardcodedPort = 0;
	if( !Connect )
	{
		// Init as a server.
		HardcodedPort = Parse( appCmdLine(), TEXT("PORT="), URL.Port );
		Port = URL.Port;
	}
	Socket = OpenSocket( Connect, Port, HardcodedPort ? 1 : 20, Error );
	return Socket != 0;
	unguard;
}

// A UDP socket on the first free port from Port on, 0 with Error set when there is none.
SOCKET UTcpNetDriver::OpenSocket( UBOOL Connect, INT Port, INT Tries, FString& Error )
{
	guard(UTcpNetDriver::OpenSocket);

	// Create UDP socket and enable broadcasting.
	SOCKET S = socket( AF_INET, SOCK_DGRAM, IPPROTO_UDP );
	if( S == INVALID_SOCKET )
	{
		Error = FString::Printf( TEXT("TcpNetDriver: socket failed (%i)"), SocketError() );
		return 0;
	}
	UBOOL TrueBuffer=1;
	if( setsockopt( S, SOL_SOCKET, SO_BROADCAST, (char*)&TrueBuffer, sizeof(TrueBuffer) ) )
	{
		Error = FString::Printf( TEXT("%s: setsockopt SO_BROADCAST failed (%i)"), SOCKET_API, SocketError() );
		closesocket( S );
		return 0;
	}
	if( !SetSocketReuseAddr( S ) )
		debugf(TEXT("setsockopt with SO_REUSEADDR failed"));

	if( !SetSocketRecvErr( S ) )
		debugf(TEXT("setsockopt with IP_RECVERR failed"));

    // Increase socket queue size, because we are polling rather than threading
	// and thus we rely on the system to buffer a lot of data.
	INT RecvSize = 0x20000;
	SOCKLEN SizeSize = sizeof(RecvSize);
	INT SendSize = 0x20000;
	setsockopt( S, SOL_SOCKET, SO_RCVBUF, (char*)&RecvSize, SizeSize );
	getsockopt( S, SOL_SOCKET, SO_RCVBUF, (char*)&RecvSize, &SizeSize );
	// getsockopt writes back the length, which Ryujinx, a Switch emulator, returns as 0
	SizeSize = sizeof(SendSize);
	setsockopt( S, SOL_SOCKET, SO_SNDBUF, (char*)&SendSize, SizeSize );
	getsockopt( S, SOL_SOCKET, SO_SNDBUF, (char*)&SendSize, &SizeSize );

	// Bind socket to our port.
	LocalAddr.sin_family    = AF_INET;
	LocalAddr.sin_addr		= getlocalbindaddr( *GLog );
	LocalAddr.sin_port      = htons(Port);
	INT Bound = bindnextport( S, &LocalAddr, Tries, 1 );
	if( Bound==0 )
	{
		Error = FString::Printf( TEXT("%s: binding to port %i failed (%i)"), SOCKET_API, Port, SocketError() );
		closesocket( S );
		return 0;
	}
	// A client's port is picked by the system
	LocalAddr.sin_port = htons(Bound);
	debugf( NAME_Init, TEXT("%s: Socket queue %i / %i"), SOCKET_API, RecvSize, SendSize );
	if( !SetNonBlocking( S ) )
	{
		Error = FString::Printf( TEXT("%s: SetNonBlocking failed (%i)"), SOCKET_API, SocketError() );
		closesocket( S );
		return 0;
	}

	// Success.
	return S;
	unguard;
}

// Horizon invalidates every socket while the console's network is down. A client binds its port again, as the server
// knows it by that port, so the game goes on once the network is back. A server's master server link holds the socket too.
void UTcpNetDriver::ReopenSocket()
{
	guard(UTcpNetDriver::ReopenSocket);
	if( appSeconds() < ReopenTime )
		return;
	ReopenTime = appSeconds() + 1.0;
	if( Socket )
		closesocket( Socket );
	FString Error;
	Socket = OpenSocket( 1, ReopenPort, 1, Error );
	if( Socket )
	{
		debugf( TEXT("Bound the game port %i again"), ReopenPort );
		ReopenPort = 0;
	}
	if( GetServerConnection() && GetServerConnection()->GetClass()==UTcpipConnection::StaticClass() )
		GetServerConnection()->Socket = Socket;
	unguard;
}

UTcpipConnection* UTcpNetDriver::GetServerConnection() 
{
	return (UTcpipConnection*)ServerConnection;
}

/*-----------------------------------------------------------------------------
	Rebind.

	A client whose address changed, behind a NAT that forgot it or on another network, reaches the server from an
	address it does not know. While it hears nothing it sends its secret in a datagram that ends in a zero byte,
	which every UE2 build drops unread. The server answers one from a new address with a cookie for that address,
	and moves the connection once the cookie comes back from there, so a forged source cannot aim a player's
	stream at someone else.
-----------------------------------------------------------------------------*/

static const BYTE RebindMagic[7] = { 0xFF, 'R', 'E', 'B', 'I', 'N', 'D' };

INT MakeRebind( BYTE* Out, BYTE Type, const FString& Token, const FString& Cookie )
{
	appMemzero( Out, REBIND_SIZE );
	appMemcpy( Out, RebindMagic, sizeof(RebindMagic) );
	Out[7] = Type;
	for( INT i=0; i<REBIND_TOKEN; i++ )
	{
		Out[8+i] = i<Token.Len() ? (BYTE)(*Token)[i] : 0;
		Out[8+REBIND_TOKEN+i] = i<Cookie.Len() ? (BYTE)(*Cookie)[i] : 0;
	}
	return REBIND_SIZE;
}

UBOOL ParseRebind( const BYTE* Data, INT Size, BYTE& Type, FString& Token, FString& Cookie )
{
	if( Size!=REBIND_SIZE || appMemcmp( Data, RebindMagic, sizeof(RebindMagic) ) || Data[REBIND_SIZE-1] )
		return 0;
	TCHAR T[REBIND_TOKEN+1], C[REBIND_TOKEN+1];
	for( INT i=0; i<REBIND_TOKEN; i++ )
	{
		T[i] = Data[8+i];
		C[i] = Data[8+REBIND_TOKEN+i];
	}
	T[REBIND_TOKEN] = C[REBIND_TOKEN] = 0;
	Type = Data[7];
	Token = T;
	Cookie = C;
	return 1;
}

static FString Hex( const BYTE* Data, INT Count )
{
	FString Result;
	for( INT i=0; i<Count; i++ )
		Result += FString::Printf( TEXT("%02x"), Data[i] );
	return Result;
}

static FString RandomHex( INT Count )
{
	std::random_device Random;
	BYTE Data[16];
	for( INT i=0; i<Count; i++ )
		Data[i] = (BYTE)Random();
	return Hex( Data, Count );
}

FString UTcpNetDriver::NewRebindToken()
{
	return RandomHex( REBIND_TOKEN/2 );
}

static FString RebindCookieFor( const FString& Token, sockaddr_in& Addr )
{
	static const FString Secret = RandomHex( 16 );
	FString Text = FString::Printf( TEXT("%s %s %s:%i"), *Secret, *Token, *IpString( Addr.sin_addr ), ntohs(Addr.sin_port) );
	TArray<ANSICHAR> Utf8 = appToUtf8( *Text );
	FMD5Context Context;
	appMD5Init( &Context );
	appMD5Update( &Context, (BYTE*)Utf8.GetData(), Utf8.Num() );
	BYTE Digest[16];
	appMD5Final( Digest, &Context );
	return Hex( Digest, REBIND_TOKEN/2 );
}

UBOOL UTcpNetDriver::ReceivedRebind( const BYTE* Data, INT Size, sockaddr_in& From )
{
	BYTE Type;
	FString Token, Cookie;
	if( !ParseRebind( Data, Size, Type, Token, Cookie ) )
		return 0;
	UTcpipConnection* Server = GetServerConnection();
	if( Server )
	{
		if( Type==REBIND_Cookie && Server->GetClass()==UTcpipConnection::StaticClass() && IpMatches( Server->RemoteAddr, From ) && Token==Server->RebindToken )
			Server->RebindCookie = Cookie;
		return 1;
	}
	UTcpipConnection* Moved = Type==REBIND_Request ? (UTcpipConnection*)FindRebind( Token, UTcpipConnection::StaticClass() ) : NULL;
	// Also the requests of a client that only stopped hearing, from where the server already sends
	if( !Moved || IpMatches( Moved->RemoteAddr, From ) )
		return 1;
	FString Expected = RebindCookieFor( Token, From );
	if( Cookie != Expected )
	{
		BYTE Reply[REBIND_SIZE];
		sendto( Socket, (char*)Reply, MakeRebind( Reply, REBIND_Cookie, Token, Expected ), 0, (sockaddr*)&From, sizeof(From) );
		return 1;
	}
	// What the client sent from there before is a new connection, which goes. A player's address is never taken.
	for( INT i=ClientConnections.Num()-1; i>=0; i-- )
	{
		UTcpipConnection* Other = (UTcpipConnection*)ClientConnections(i);
		if( Other->GetClass()==UTcpipConnection::StaticClass() && IpMatches( Other->RemoteAddr, From ) )
		{
			if( Other->PassedChallenge )
				return 1;
			delete Other;
		}
	}
	debugf( TEXT("Player %s moved to %s:%i"), *Moved->LowLevelGetRemoteAddress(), *IpString(From.sin_addr), ntohs(From.sin_port) );
	Moved->RemoteAddr = From;
	return 1;
}

void UTcpNetDriver::SendRebind()
{
	UTcpipConnection* Server = GetServerConnection();
	if( Server && Server->GetClass()==UTcpipConnection::StaticClass() && Server->State==USOCK_Open && Server->RebindToken.Len()
	&&	Time - Server->LastReceiveTime > 1.0 && appSeconds() >= Server->NextRebindTime )
	{
		BYTE Request[REBIND_SIZE];
		Server->LowLevelSend( Request, MakeRebind( Request, REBIND_Request, Server->RebindToken, Server->RebindCookie ) );
		Server->NextRebindTime = appSeconds() + 0.5;
	}
}

//
// Return the NetDriver's socket.  For master server NAT socket opening purposes.
//
FSocketData UTcpNetDriver::GetSocketData()
{
	FSocketData Result;
	Result.Socket = Socket;
	if( Socket )
		Result.UpdateFromSocket();
	else
	{
		Result.Addr = LocalAddr;
		Result.Port = ntohs( LocalAddr.sin_port );
	}
	return Result;
}

void UTcpNetDriver::StaticConstructor()
{
	guard(UTcpNetDriver::StaticConstructor);
	new(GetClass(),TEXT("LogPortUnreach"),			RF_Public)UBoolProperty (CPP_PROPERTY(LogPortUnreach        ), TEXT("Client"), CPF_Config );
	new(GetClass(),TEXT("MaxConnPerIPPerMinute"),	RF_Public)UIntProperty  (CPP_PROPERTY(MaxConnPerIPPerMinute ), TEXT("Client"), CPF_Config );
	new(GetClass(),TEXT("LogMaxConnPerIPPerMin"),	RF_Public)UBoolProperty (CPP_PROPERTY(LogMaxConnPerIPPerMin ), TEXT("Client"), CPF_Config );
	new(GetClass(),TEXT("LimitConnPerIPRangePerMinute"),	RF_Public)UBoolProperty  (CPP_PROPERTY(LimitConnPerIPRangePerMinute ), TEXT("Client"), CPF_Config );
	unguard;
}

IMPLEMENT_CLASS(UTcpNetDriver);

/*-----------------------------------------------------------------------------
	The End.
-----------------------------------------------------------------------------*/

