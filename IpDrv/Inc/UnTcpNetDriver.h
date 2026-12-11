/*=============================================================================
	UnTcpNetDriver.h: Unreal TCP/IP driver.
	Copyright 1997-2000 Epic Games, Inc. All Rights Reserved.

Revision history:
	* Created by Brandon Reinhart.
=============================================================================*/

/*-----------------------------------------------------------------------------
	UTcpipConnection.
-----------------------------------------------------------------------------*/

//
// Windows socket class.
//
class IPDRV_API UTcpipConnection : public UNetConnection
{
	DECLARE_CLASS(UTcpipConnection,UNetConnection,CLASS_Config|CLASS_Transient,IpDrv)
	NO_DEFAULT_CONSTRUCTOR(UTcpipConnection)

	// Variables.
	sockaddr_in		RemoteAddr;
	SOCKET			Socket;
	UBOOL			OpenedLocally;
	FResolveInfo*	ResolveInfo;
	DOUBLE			OpenedTime;
	UBOOL			LoggedPortUnreach;
	// A client's rebind requests, and the cookie the server answered the last one with
	DOUBLE			NextRebindTime;
	FString			RebindCookie;

	// Constructors and destructors.
	UTcpipConnection( SOCKET InSocket, UNetDriver* InDriver, sockaddr_in InRemoteAddr, EConnectionState InState, UBOOL InOpenedLocally, const FURL& InURL );

	void LowLevelSend( void* Data, INT Count );
	FString LowLevelGetRemoteAddress();
	FString LowLevelDescribe();
};

/*-----------------------------------------------------------------------------
	Rebind datagrams, see TcpNetDriver.cpp.
-----------------------------------------------------------------------------*/

enum ERebindType { REBIND_Request='R', REBIND_Cookie='C' };
#define REBIND_TOKEN 16
#define REBIND_SIZE (8+2*REBIND_TOKEN+1)
INT MakeRebind( BYTE* Out, BYTE Type, const FString& Token, const FString& Cookie );
UBOOL ParseRebind( const BYTE* Data, INT Size, BYTE& Type, FString& Token, FString& Cookie );

/*-----------------------------------------------------------------------------
	UTcpNetDriver.
-----------------------------------------------------------------------------*/

//
// BSD sockets network driver.
//
class IPDRV_API UTcpNetDriver : public UNetDriver
{
	DECLARE_CLASS(UTcpNetDriver,UNetDriver,CLASS_Transient|CLASS_Config,IpDrv)

	UBOOL LogPortUnreach;
	INT MaxConnPerIPPerMinute;
	UBOOL LogMaxConnPerIPPerMin;
	UBOOL LimitConnPerIPRangePerMinute;

	// Variables.
	sockaddr_in	LocalAddr;
	SOCKET		Socket;

	// WebRTC peers next to the UDP socket, implemented in WebRtc.cpp.
	// Details are "<port>,<fingerprint>" while listening, or "signal:<id>" for a page.
	struct FWebRtcHost* WebRtc;
	FString		WebRtcDetails;
	// When a UDP connect started, it falls back to WebRTC after 5 seconds without an answer
	DOUBLE		ConnectTime;
	// The game port to bind again after the network went down, and when to try next
	INT			ReopenPort;
	DOUBLE		ReopenTime;

	// Constructor.
	void StaticConstructor();
	UTcpNetDriver()
	{}

	// UNetDriver interface.
	UBOOL InitConnect( FNetworkNotify* InNotify, FURL& ConnectURL, FString& Error );
	UBOOL InitListen( FNetworkNotify* InNotify, FURL& LocalURL, FString& Error );
	void TickDispatch( FLOAT DeltaTime );
	FString NewRebindToken();
	FString LowLevelGetNetworkNumber();
	void LowLevelDestroy();

	// UTcpNetDriver interface.
	UBOOL InitBase( UBOOL Connect, FNetworkNotify* InNotify, FURL& URL, FString& Error );
	SOCKET OpenSocket( UBOOL Connect, INT Port, INT Tries, FString& Error );
	void ReopenSocket();
	UTcpipConnection* GetServerConnection();
	UBOOL ReceivedRebind( const BYTE* Data, INT Size, sockaddr_in& From );
	void SendRebind();
	FSocketData GetSocketData();
	void WebRtcListen();
	// Replaces a pending UDP ServerConnection once the WebRTC peer is set up
	UBOOL WebRtcConnect( FURL& ConnectURL, FString& Error );
	void WebRtcTick();
	void WebRtcDestroy();
};

