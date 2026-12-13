/*=============================================================================
	HTTPDownload.cpp: Unreal HTTP File Download
	Copyright 1997-1999 Epic Games, Inc. All Rights Reserved.

Revision history:
	* Created by Jack Porter
=============================================================================*/

// Standard headers go before the engine's, whose macros (check, min, max) break them.
#include "HttpTransfer.h"

#include "UnIpDrv.h"
#include "HTTPDownload.h"

/*-----------------------------------------------------------------------------
	UHTTPDownload implementation.
-----------------------------------------------------------------------------*/
UHTTPDownload::UHTTPDownload()
{
	guard(UHTTPDownload::UHTTPDownload);
	// Init.
	ServerSocket = INVALID_SOCKET;
	ResolveInfo = NULL;
	HTTPState = HTTP_Initialized;

	FString Error;
	InitSockets( Error );

	unguard;
}
void UHTTPDownload::Serialize( FArchive& Ar )
{
	guard(UHTTPDownload::Serialize);
	Super::Serialize( Ar );
	Ar << ReceivedData << Headers << DownloadURL;
	unguard;
}
void UHTTPDownload::StaticConstructor()
{
	guard(UHTTPDownload::StaticConstructor);
	// Config.
	new(GetClass(),TEXT("ProxyServerHost"),		RF_Public)UStrProperty(CPP_PROPERTY(ProxyServerHost		), TEXT("Settings"), CPF_Config );
	new(GetClass(),TEXT("ProxyServerPort"),		RF_Public)UIntProperty(CPP_PROPERTY(ProxyServerPort		), TEXT("Settings"), CPF_Config );
	new(GetClass(),TEXT("RedirectToURL"),		RF_Public)UStrProperty(CPP_PROPERTY(DownloadParams		), TEXT("Settings"), CPF_Config );
	new(GetClass(),TEXT("UseCompression"),		RF_Public)UBoolProperty(CPP_PROPERTY(UseCompression		), TEXT("Settings"), CPF_Config );
	new(GetClass(),TEXT("MaxRedirection"),		RF_Public)UIntProperty(CPP_PROPERTY(MaxRedirection		), TEXT("Settings"), CPF_Config );
	unguard;
}
static FString FormatFilename( const TCHAR* InFilename )
{
	FString Result;
	for( INT i=0;InFilename[i];i++ )
	{
		if( (InFilename[i]>='a'&&InFilename[i]<='z') || 
			(InFilename[i]>='A'&&InFilename[i]<='Z') || 
			(InFilename[i]>='0'&&InFilename[i]<='9') || 
			InFilename[i]=='/' || InFilename[i]=='?' || 
			InFilename[i]=='&' || InFilename[i]=='.' || 
			InFilename[i]=='=' || InFilename[i]=='-'
		  )
			Result = Result + FString::Printf(TEXT("%c"),InFilename[i]);
		else
			Result = Result + FString::Printf(TEXT("%%%02x"),InFilename[i]);
	}
	return Result;
}
void UHTTPDownload::ReceiveFile( UNetConnection* InConnection, INT InPackageIndex, const TCHAR *Params, UBOOL InCompression, INT InAttempt )
{
	guard(UHTTPDownload::ReceiveFile);
	UDownload::ReceiveFile( InConnection, InPackageIndex, Params, InCompression, InAttempt );

	// The caller still sets this download up after the call, so Tick reports the failure.
	if( !*Params )
	{
		DownloadError( LocalizeError( TEXT("ConnectionFailed"), TEXT("Engine") ) );
		HTTPState = HTTP_Closed;
		return;
	}
	IsCompressed = InCompression;
	// mh -- HTTP 301/302 support
	CurRedirectLevel = 0;
	if (MaxRedirection < 1) MaxRedirection = 5; // default to 5
	// -- mh

	FPackageInfo& Info = Connection->PackageMap->List( PackageIndex );
	FURL Base(NULL, TEXT(""), TRAVEL_Absolute);
	Base.Port = 80;

	FString File = *Info.URL;

	INT i = File.InStr(TEXT("."), 1);
	FString Extension = i == -1 ? TEXT("") : File.Mid(i+1);
	if( IsCompressed )
		File = File + COMPRESSED_EXTENSION;

	UBOOL FoundSubst = 0;
	FString StrURL = Params;
	while( (i=StrURL.Locs().InStr(TEXT("%guid%")))!=-1 )
	{
		StrURL = StrURL.Left(i) + FString(Info.Guid.String()) + StrURL.Mid(i+6);
		FoundSubst = 1;
	}
	while( (i=StrURL.Locs().InStr(TEXT("%ext%")))!=-1 )
	{
		StrURL = StrURL.Left(i) + Extension + StrURL.Mid(i+5);
		FoundSubst = 1;
	}
	while( (i=StrURL.Locs().InStr(TEXT("%lcext%")))!=-1 )
	{
		StrURL = StrURL.Left(i) + Extension.Locs() + StrURL.Mid(i+7);
		FoundSubst = 1;
	}
	while( (i=StrURL.Locs().InStr(TEXT("%ucext%")))!=-1 )
	{
		StrURL = StrURL.Left(i) + Extension.Caps() + StrURL.Mid(i+7);
		FoundSubst = 1;
	}
	while( (i=StrURL.Locs().InStr(TEXT("%file%")))!=-1 )
	{
		StrURL = StrURL.Left(i) + File + StrURL.Mid(i+6);
		FoundSubst = 1;
	}
	while( (i=StrURL.Locs().InStr(TEXT("%lcfile%")))!=-1 )
	{
		StrURL = StrURL.Left(i) + File.Locs() + StrURL.Mid(i+8);
		FoundSubst = 1;
	}
	while( (i=StrURL.Locs().InStr(TEXT("%ucfile%")))!=-1 )
	{
		StrURL = StrURL.Left(i) + File.Caps() + StrURL.Mid(i+8);
		FoundSubst = 1;
	}
	// if we didn't subsitute anything, just take th filename on the end.
	if( !FoundSubst )
		StrURL = StrURL + File;

	DownloadURL = FURL(&Base, *StrURL, TRAVEL_Relative);
	Resolve();
	// Show progress while connecting.
	ReceiveData( NULL, 0 );
	unguard;
}
void UHTTPDownload::Resolve()
{
	guard(UHTTPDownload::Resolve);
	// The host goes into the request as it is, where a line break would add headers of the server's choosing.
	UBOOL Valid = DownloadURL.Host.Len()>0;
	for( INT i=0; i<DownloadURL.Host.Len(); i++ )
		Valid = Valid && (appIsAlnum( DownloadURL.Host[i] ) || DownloadURL.Host[i]=='.' || DownloadURL.Host[i]=='-');
	if( !Valid )
	{
		DownloadError( LocalizeError( TEXT("ConnectionFailed"), TEXT("Engine") ) );
		HTTPState = HTTP_Closed;
		return;
	}
	UBOOL Https = DownloadURL.Protocol.Caps()==TEXT("HTTPS");
#if __EMSCRIPTEN__
	// A page has no sockets. Its browser refuses plain http from a secure page by itself.
	const UBOOL Fetch = 1;
#else
	const UBOOL Fetch = Https;
#endif
	if( Fetch )
	{
		FString Url = FString(Https ? TEXT("https://") : TEXT("http://")) + DownloadURL.Host;
		// The port a plain download defaults to means the address named none.
		if( DownloadURL.Port!=80 )
			Url += FString::Printf( TEXT(":%i"), DownloadURL.Port );
		Url += FString(TEXT("/")) + FormatFilename( *(DownloadURL.Map+DownloadURL.OptionString()) );
		debugf( TEXT("Download from: %s"), *Url );

		FHttpRequest Request;
		Request.Url = appToUtf8( *Url ).GetTypedData();
		// The package server may compress for that long before its first byte.
		Request.StallTime = 30;
		Request.FollowRedirects = true;
		Request.MaxSize = (size_t)MaxTransfer();
		Request.Receive = [this]( const char* Data, size_t Count )
		{
			ReceiveData( (BYTE*)Data, (INT)Count );
			return !*Error;
		};
		Transfer = new FHttpTransfer( Request );
		ConnectStartTime = GCurrentTime;
		HTTPState = HTTP_Transfer;
		return;
	}
	const TCHAR *h = (*(*ProxyServerHost)) ? *ProxyServerHost : *DownloadURL.Host;
	DWORD addr = inet_addr(appToAnsi(h));
	if( addr==INADDR_NONE )
	{
		ResolveInfo = new FResolveInfo(h);
		ConnectStartTime = GCurrentTime;
		HTTPState = HTTP_Resolving;
	}
	else
	{
		ServerAddr.sin_addr	= *((in_addr*)&addr);
		debugf( TEXT("Decoded IP %s (%s)"), h, *IpString(ServerAddr.sin_addr) );
		HTTPState = HTTP_Resolved;	
	}
	unguard;
}
void UHTTPDownload::Tick(void)
{
	guard(UHTTPDownload::Tick);
	switch( HTTPState )
	{
	case HTTP_Resolving:
		check(ResolveInfo);
		// If destination address isn't resolved yet, send nowhere.
		if( !ResolveInfo->Resolved() )
		{
			// The lookup thread owns the info until it is done, so one that hangs is left behind.
			if( GCurrentTime - ConnectStartTime > 30 )
			{
				DownloadError( LocalizeError( TEXT("ConnectionFailed"), TEXT("Engine") ) );
				HTTPState = HTTP_Closed;
				ResolveInfo = NULL;
			}
			break;
		}
		else if( ResolveInfo->GetError() )
		{
			// Host name resolution just now failed.
			DownloadError( *FString::Printf( LocalizeError( TEXT("InvalidUrl"), TEXT("Engine") ), (*(*ProxyServerHost)) ? *ProxyServerHost : *DownloadURL.Host ) );
			HTTPState  = HTTP_Closed;
			delete ResolveInfo;
			ResolveInfo = NULL;
			return;
		}
		else
		{
			// Host name resolution just now succeeded.
			debugf( TEXT("Resolved %s (%s)"), ResolveInfo->GetHostName(), *IpString(ResolveInfo->GetAddr()) );
			ServerAddr.sin_addr	= ResolveInfo->GetAddr();
			delete ResolveInfo;
			ResolveInfo = NULL;
			HTTPState = HTTP_Resolved;
		}
		break;
	case HTTP_Resolved:
		{
			ServerAddr.sin_family	= AF_INET;
			ServerAddr.sin_port		= htons( (*(*ProxyServerHost)) ? ProxyServerPort : DownloadURL.Port );

			// Connect	
			ServerSocket = socket( AF_INET, SOCK_STREAM, IPPROTO_TCP );
			SetSocketReuseAddr( ServerSocket );
			if( ServerSocket == INVALID_SOCKET )
			{
				DownloadError( LocalizeError( TEXT("ConnectionFailed"), TEXT("Engine") ) );
				HTTPState  = HTTP_Closed;
				return;
			}

			// No SetSocketLinger here, it breaks on Linux 2.4+.

			LocalAddr.sin_family      = AF_INET;
			LocalAddr.sin_addr        = getlocalbindaddr( *GLog );
			if( !bindnextport( ServerSocket, &LocalAddr, 20, 1 ) )
			{
				debugf( NAME_DevNet, TEXT("HTTPDownload: bind() failed") );
				DownloadError( LocalizeError( TEXT("ConnectionFailed"), TEXT("Engine") ) );
				HTTPState  = HTTP_Closed;
				return;
			}
			SetNonBlocking( ServerSocket );
			INT rc = connect( ServerSocket, (SOCKADDR*) &ServerAddr, sizeof(ServerAddr) );
			if ( rc == SOCKET_ERROR )
			{
				INT err = WSAGetLastError();
				if ((err != WSAEINPROGRESS) && (err != WSAEWOULDBLOCK))
				{
					debugf( NAME_DevNet, TEXT("HTTPDownload: connect() failed") );
					DownloadError( LocalizeError( TEXT("ConnectionFailed"), TEXT("Engine") ) );
					HTTPState  = HTTP_Closed;
					return;
				}
			}
			ConnectStartTime = GCurrentTime;
			HTTPState  = HTTP_Connecting;
		}
		break;
	case HTTP_Connecting:
		INT err;
		{
			fd_set SocketSet;
			TIMEVAL SelectTime = {0, 0};
			FD_ZERO( &SocketSet );
			FD_SET( ServerSocket, &SocketSet );
			// Check for writability.  If the socket is writable, the
			// connection attempt succeeded.
			err = select( ServerSocket + 1, 0, &SocketSet, 0, &SelectTime);
		}
		if ( err == SOCKET_ERROR )
		{
			debugf( NAME_DevNet, TEXT("HTTPDownload: select() failed") );
			DownloadError( LocalizeError( TEXT("ConnectionFailed"), TEXT("Engine") ) );
			HTTPState  = HTTP_Closed;
			return;
		}
		else if ( err == 0 )
		{
			if( GCurrentTime - ConnectStartTime > 30 )
			{
				debugf( NAME_DevNet, TEXT("HTTPDownload: connection timed out") );
				DownloadError( LocalizeError( TEXT("ConnectionFailed"), TEXT("Engine") ) );
				HTTPState  = HTTP_Closed;
			}
			//!! Still connecting - timeout?
			return;
		}
		// Socket is writable, so we are connected.  Send HTTP request.
		{
			FString Request = FString::Printf
			(
				TEXT("GET %s HTTP/1.1\r\nHost: %s\r\nUser-Agent: Unreal\r\nConnection: close\r\n\r\n"),
				(*(*ProxyServerHost)) ? *FormatFilename(*DownloadURL.String()) : *(FString(TEXT("/"))+FormatFilename(*(DownloadURL.Map+DownloadURL.OptionString()))),
				(*(*ProxyServerHost)) ? *ProxyServerHost : *DownloadURL.Host
			);
			// appToAnsi truncates long requests, so convert the whole string.
			TArray<ANSICHAR> AnsiRequest( Request.Len() );
			for( INT i=0; i<Request.Len(); i++ )
				AnsiRequest(i) = ToAnsi( (*Request)[i] );
			send( ServerSocket, AnsiRequest.GetTypedData(), AnsiRequest.Num(), 0 );
		}
		ConnectStartTime = GCurrentTime;
		HTTPState = HTTP_ReceivingHeader;
		break;
	case HTTP_ReceivingHeader:
		{
			FetchData();
			for( INT i=0;i<ReceivedData.Num();i++ )
			{
				if( Headers.Num()>64 || ReceivedData.Num()>65536 )
				{
					DownloadError( LocalizeError( TEXT("ConnectionFailed"), TEXT("Engine") ) );
					HTTPState = HTTP_Closed;
					return;
				}
				if( ReceivedData(i)==13 || ReceivedData(i)==10 )
				{				
					UBOOL EOH = i==0;
					ReceivedData(i) = 0;
					Headers(Headers.AddZeroed()) = appFromAnsi((char*)ReceivedData.GetTypedData());
					if( i<ReceivedData.Num()-1 && (ReceivedData(i+1)==13 || ReceivedData(i+1)==10) )
						i++;					
					ReceivedData.Remove(0, i+1);
					if( EOH ) // end of headers
					{
						UBOOL bNeedRedir = false;
						// received a redirect header, want "Location:" header and restart
						if( (Headers(0).Mid(Headers(0).InStr(TEXT(" ")), 5) == TEXT(" 301 ")
							|| Headers(0).Mid(Headers(0).InStr(TEXT(" ")), 5) == TEXT(" 302 "))
							&& (CurRedirectLevel < MaxRedirection))
						{
							bNeedRedir = true;
							CurRedirectLevel++;
						}
						// check we got a 200 OK.
						else if( Headers(0).Mid(Headers(0).InStr(TEXT(" ")), 5) != TEXT(" 200 "))
						{
							DownloadError( *FString::Printf( LocalizeError( TEXT("InvalidUrl"), TEXT("Engine") ), *DownloadURL.String() ) );
							HTTPState  = HTTP_Closed;
							return;
						}
						for( i=0; i<Headers.Num();i++ )
						{
							// A redirect's own body length would stay as the package size when the next download method takes over.
							if( !bNeedRedir && Headers(i).Caps().Left(16) == TEXT("CONTENT-LENGTH: ") )
							{
								Info->DownloadSize = appAtoi( *Headers(i).Mid(16) );
								if( Info->DownloadSize <= 0 )
									Info->DownloadSize = Info->FileSize;
								if( !IsCompressed && Info->DownloadSize != Info->FileSize )
								{
									DownloadError( LocalizeError( TEXT("NetSize"), TEXT("Engine")) );
									HTTPState  = HTTP_Closed;
									return;
								}
							}
							// mh -- support for HTTP redirection
							else if( Headers(i).Caps().Left(10) == TEXT("LOCATION: ") && bNeedRedir)
							{
								// set the new location
								guard(TEXT("Download Redirection"));
								FURL Base(&DownloadURL, TEXT(""), TRAVEL_Relative);
								Base.Port = 80;
								DownloadURL = FURL(&Base, *(Headers(i).Mid(10)), TRAVEL_Relative);
								debugf(TEXT("Download redirection to: %s"), *DownloadURL.String());

								if( ServerSocket != INVALID_SOCKET )
								{
									closesocket( ServerSocket );
									ServerSocket = INVALID_SOCKET;
								}
								ReceivedData.Empty();
								Headers.Empty();
								Resolve();
								unguard;
								return;
							}
							// -- mh
						}
						if (bNeedRedir) // didn't receive a redirection location, but needed one
						{
							DownloadError( *FString::Printf( LocalizeError( TEXT("InvalidUrl"), TEXT("Engine") ), *DownloadURL.String() ) );
							HTTPState  = HTTP_Closed;
							return;
						}
						HTTPState = HTTP_ReceivingData;
						break;
					}
					FetchData();
					i = -1;
				}
			}
		}
		break;
	case HTTP_ReceivingData:
		// ReceiveData refuses what goes over the package's size.
		while( !*Error && (ReceivedData.Num() || FetchData()) )
		{
			ReceiveData( ReceivedData.GetTypedData(), ReceivedData.Num() );
			ReceivedData.Empty();
		}
		if( *Error )
			HTTPState = HTTP_Closed;
		break;
	case HTTP_Transfer:
		if( !*Error )
		{
			SQWORD Before = Transfer->Received;
			UBOOL Done = Transfer->Poll();
			if( Transfer->Received!=Before )
				ConnectStartTime = GCurrentTime;
			// The web page holds the body in memory until it is complete, and a size of zero sets the transfer no limit.
			if( (QWORD)Transfer->Received > MaxTransfer() )
				DownloadError( LocalizeError( TEXT("NetSize"), TEXT("Engine") ) );
			else if( Done )
			{
				if( !Transfer->Ok() && !*Error )
					DownloadError( LocalizeError( TEXT("ConnectionFailed"), TEXT("Engine") ) );
			}
			// The web page's transfer has no timeout of its own, curl gives up earlier.
			else if( GCurrentTime - ConnectStartTime > 60 )
				DownloadError( LocalizeError( TEXT("ConnectionFailed"), TEXT("Engine") ) );
			else
			{
				// A compressed file is shorter than the package size the progress starts with.
				if( Transfer->Total > 0 )
					Info->DownloadSize = (INT)Min<long long>( Transfer->Total, MaxTransfer() );
				ShowProgress( (INT)Transfer->Received );
				break;
			}
		}
		HTTPState = HTTP_Closed;
		break;
	case HTTP_Closed:
		DownloadDone();
		return;
	}
	unguard;
}
UBOOL UHTTPDownload::FetchData()
{
	guard(UHTTPDownload::FetchData);
	BYTE Buf[1024];
	INT Bytes = recv( ServerSocket, (char *)Buf, 1024, 0 );
	if( Bytes == 0 )
	{
		// Close received.
		HTTPState = HTTP_Closed;
		return 0;
	}
	if( Bytes != SOCKET_ERROR )
	{
		appMemcpy( &ReceivedData(ReceivedData.Add(Bytes)), Buf, Bytes );
		ConnectStartTime = GCurrentTime;
		return 1;
	}
	// A host that accepts the connection and then sends nothing would keep the player waiting for good.
	if( Bytes == SOCKET_ERROR && WSAGetLastError() == WSAEWOULDBLOCK && GCurrentTime - ConnectStartTime <= 30 )
		return 0; // No data

	debugf( NAME_DevNet, TEXT("HTTPDownload: recv() failed") );
	DownloadError( LocalizeError( TEXT("ConnectionFailed"), TEXT("Engine") ) );
	HTTPState  = HTTP_Closed;
	return 0;
	unguard;	
}
UBOOL UHTTPDownload::TrySkipFile()
{
	guard(UHTTPDownload::TrySkipFile);
	if( Super::TrySkipFile() )
	{
		HTTPState = HTTP_Closed;
		Connection->Logf( TEXT("SKIP GUID=%s"), Info->Guid.String() );
		return 1;
	}
	return 0;
	unguard;
}
void UHTTPDownload::Destroy()
{
	guard(UHTTPDownload::Destroy);
	if( ServerSocket != INVALID_SOCKET )
	{
		closesocket( ServerSocket );
		ServerSocket = INVALID_SOCKET;
	}
	delete Transfer;
	Transfer = NULL;
	Super::Destroy();
	unguard;
}
IMPLEMENT_CLASS(UHTTPDownload)
/*-----------------------------------------------------------------------------
	The End.
-----------------------------------------------------------------------------*/

