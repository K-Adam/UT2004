// WebRtc.cpp's entry points for a build without a WebRTC library. Joining, hosting and the server browser stay on UDP.
#include <string>

#include "UnIpDrv.h"
#include "UnTcpNetDriver.h"

#include "WebRtc.h"

UBOOL WebRtcPeerSend( FWebRtcPeer* Peer, const void* Data, INT Count )
{
	return 0;
}

void WebRtcRemovePeer( FWebRtcHost* Host, FWebRtcPeer* Peer )
{
}

UBOOL UTcpNetDriver::WebRtcConnect( FURL& ConnectURL, FString& Error )
{
	Error = TEXT("This build cannot join over WebRTC");
	return 0;
}

void UTcpNetDriver::WebRtcListen()
{
}

void UTcpNetDriver::WebRtcTick()
{
}

void UTcpNetDriver::WebRtcDestroy()
{
}

UBOOL WebRtcHostState( const char* Json )
{
	return 0;
}

void WebRtcHostThroughWebMaster()
{
}

FString WebRtcListedDetails( const FString& Own )
{
	return Own;
}

INT WebRtcQueryOpen( const FString& Host, const FString& Details )
{
	return 0;
}

UBOOL WebRtcQuerySend( INT Id, const BYTE* Data, INT Count )
{
	return 0;
}

INT WebRtcQueryRecv( INT Id, BYTE* Data, INT Max )
{
	return -1;
}

void WebRtcQueryClose( INT Id )
{
}
