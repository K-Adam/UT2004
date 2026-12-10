/*=============================================================================
	TcpNetDriver.cpp: Unreal TCP/IP driver.
	Copyright 1997-1999 Epic Games, Inc. All Rights Reserved.

Revision history:
	* Created by Tim Sweeney.
=============================================================================*/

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
	// Favorites and saved admin logins are keyed by this text, and every such host has address 0
	if( Driver && Driver->ServerConnection==this && HostTextSignal( *URL.Host ) )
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
					// We received an ICMP port unreachable from the client, meaning the client is no longer running the game
					// (or someone is trying to perform a DoS attack on the client)

					// rcg08182002 Some buggy firewalls get occasional ICMP port
					// unreachable messages from legitimate players. Still, this code
					// will drop them unceremoniously, so there's an option in the .INI
					// file for servers with such flakey connections to let these
					// players slide...which means if the client's game crashes, they
					// might get flooded to some degree with packets until they timeout.
					// Either way, this should close up the usual DoS attacks.
					if ((Connection->State != USOCK_Open) || (!AllowPlayerPortUnreach))
					{
						if (LogPortUnreach)
							debugf( TEXT("Received ICMP port unreachable from client %s:%d.  Disconnecting."), *IpString(FromAddr.sin_addr), ntohs(FromAddr.sin_port) );
						delete Connection;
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
	WebRtcTick();

	// A filtered game port never answers, the WebRTC port the server advertises may still get through
	UTcpipConnection* Pending = GetServerConnection();
	if( ConnectTime && Pending && Pending->Socket && Pending->State==USOCK_Pending && Pending->InPacketId==-1 && !Pending->ResolveInfo
	&&	appSeconds()-ConnectTime > WEBRTC_FALLBACK_TIME && Pending->URL.GetOption(TEXT("WebRTC="), NULL) )
	{
		ConnectTime = 0;
		debugf( TEXT("UDP got no answer, trying WebRTC") );
		FURL URL = Pending->URL;
		URL.AddOption( TEXT("WebOnly=1") );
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
	// and thus we rely on Windows Sockets to buffer a lot of data on the server.
	INT RecvSize = Connect ? 0x8000 : 0x20000;
	SOCKLEN SizeSize = sizeof(RecvSize);
	INT SendSize = Connect ? 0x8000 : 0x20000;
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
	new(GetClass(),TEXT("AllowPlayerPortUnreach"),	RF_Public)UBoolProperty (CPP_PROPERTY(AllowPlayerPortUnreach), TEXT("Client"), CPF_Config );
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

