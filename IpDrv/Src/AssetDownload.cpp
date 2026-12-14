// Download step for the stock packages a reduced content set lacks, from the port's asset host.

// Standard headers go before the engine's, whose macros (check, min, max) break them.
#include "HttpTransfer.h"

#include "UnIpDrv.h"
#include "FConfigCacheIni.h"

// A host that is down would cost every package of a join its timeout, so it is left alone for a while.
static DOUBLE GHostRetryTime;
enum { HOST_RETRY_SECONDS = 300 };

static const FString& HostUrl()
{
	return ((UDownload*)UAssetDownload::StaticClass()->GetDefaultObject())->DownloadParams;
}

#if !__EMSCRIPTEN__
// Named like the downloads from a server's list, so either finds the other's copy.
static FString CacheFile( const FString& Guid )
{
	return GSys->CachePath * Guid + TEXT("-1") + GSys->CacheExt;
}

// A complete copy of any generation, from a server's list or from here. The callers' buffers hold 256 characters.
static FString FindCachedCopy( const FString& Guid, INT Size )
{
	TArray<FString> Files = GFileManager->FindFiles( *(GSys->CachePath * Guid + TEXT("-*") + GSys->CacheExt), 1, 0 );
	for( INT i=0; i<Files.Num(); i++ )
	{
		FString File = GSys->CachePath * Files(i);
		if( File.Len()<256 && GFileManager->FileSize( *File )==Size )
			return File;
	}
	return TEXT("");
}

static UBOOL DownloadToCache( const FString& Guid, INT Size, const FString& MD5, const FString& Path )
{
	TCHAR Temp[256];
	appCreateTempFilename( *GSys->CachePath, Temp );
	FArchive* Ar = GFileManager->CreateFileWriter( Temp );
	if( !Ar )
		return 0;
	debugf( NAME_DevNet, TEXT("Asset host: %s"), *Path );
	FHttpRequest Request;
	Request.Url = appToUtf8( *(FString(HostUrl()) + Path) ).GetTypedData();
	Request.StallTime = 20;
	Request.MaxSize = Size;
	Request.Receive = [Ar]( const char* Data, size_t Count )
	{
		Ar->Serialize( (void*)Data, (INT)Count );
		return true;
	};
	FHttpTransfer Transfer( Request );
	Transfer.Run();
	delete Ar;

	if( Transfer.Ok() && GFileManager->FileSize( Temp )==Size && UDownload::FileMD5( Temp )==MD5 && GFileManager->Move( *CacheFile( Guid ), Temp ) )
	{
		FString Name = Path.Mid( Path.InStr( TEXT("/"), 1 ) + 1 );
		FConfigCacheIni CacheIni;
		CacheIni.SetString( TEXT("Cache"), *(FString(Guid) + TEXT("-1")), *Name.Left( Name.InStr( TEXT(".") ) ), *(GSys->CachePath * TEXT("cache.ini")) );
		return 1;
	}
	GFileManager->Delete( Temp );
	// A bad copy says nothing about the host, only no answer or a server error leaves it alone.
	long Status = Transfer.Complete ? Transfer.Status : 0;
	if( Status==0 || Status>=500 )
		GHostRetryTime = appSeconds() + HOST_RETRY_SECONDS;
	debugf( NAME_DevNet, TEXT("Asset host failed: %s (%i)"), *Path, (INT)Status );
	return 0;
}
#endif

// A map loaded from disk names its packages, which no server lists for download.
UBOOL UAssetDownload::FetchStockPackage( const TCHAR* Name, FGuid& OutGuid )
{
	guard(UAssetDownload::FetchStockPackage);
#if !__EMSCRIPTEN__
	FString Guid, MD5, Path;
	INT Size;
	if( !StockPackageNamed( Name, Guid, Size, MD5, Path ) || CacheFile( Guid ).Len()>=256 || !Parse( *(FString(TEXT("Guid=")) + Guid), TEXT("Guid="), OutGuid ) )
		return 0;
	if( FindCachedCopy( Guid, Size ).Len() )
		return 1;

	// A package the host lacks would otherwise stall every later load of it. A host that did not answer is backed off instead.
	static TArray<FString> Failed;
	if( !HostUrl().Len() || appSeconds()<GHostRetryTime || Failed.FindItemIndex( Guid )!=INDEX_NONE )
		return 0;
	if( DownloadToCache( Guid, Size, MD5, Path ) )
		return 1;
	if( appSeconds()>=GHostRetryTime )
		Failed.AddItem( Guid );
#endif
	return 0;
	unguard;
}

void UAssetDownload::StaticConstructor()
{
	guard(UAssetDownload::StaticConstructor);
	// An emptied key turns the step off.
	new(GetClass(),TEXT("URL"),RF_Public)UStrProperty(CPP_PROPERTY(DownloadParams), TEXT("Settings"), CPF_Config );
	unguard;
}

void UAssetDownload::Offer( UNetConnection* Connection )
{
	guard(UAssetDownload::Offer);
	const FString& Url = HostUrl();
	if( !Url.Len() )
		return;
	// Ahead of the server's methods, as a server redirect can be far slower than the host.
	FDownloadInfo& Info = Connection->DownloadInfo( Connection->DownloadInfo.AddZeroed() );
	Info.Class = StaticClass();
	Info.ClassName = StaticClass()->GetPathName();
	Info.Params = Url;
	Connection->ClientDownloads = Connection->DownloadInfo.Num();
	unguard;
}

void UAssetDownload::ReceiveFile( UNetConnection* InConnection, INT InPackageIndex, const TCHAR* Params, UBOOL InCompression, INT InAttempt )
{
	guard(UAssetDownload::ReceiveFile);
	UDownload::ReceiveFile( InConnection, InPackageIndex, Params, InCompression, InAttempt );

	// Maps are not hosted.
	INT StockSize;
	FString StockMD5, StockPath;
	if( appSeconds()<GHostRetryTime || !StockPackage( Info->Guid, StockSize, StockMD5, StockPath ) || StockPath.Left(5)==TEXT("Maps/") )
	{
		// The caller still sets this download up after the call, so Tick reports the failure.
		DownloadError( LocalizeError(TEXT("ConnectionFailed"),TEXT("Engine")) );
		return;
	}
	ExpectedSize = Info->DownloadSize = StockSize;
	debugf( NAME_DevNet, TEXT("Asset host: %s"), *StockPath );

	FHttpRequest Request;
	Request.Url = appToUtf8( *(FString(Params) + StockPath) ).GetTypedData();
	// A package can take minutes, so only a transfer that stalls is given up.
	Request.StallTime = 20;
	Request.Receive = [this]( const char* Data, size_t Count )
	{
		ReceiveData( (BYTE*)Data, (INT)Count );
		return !*Error;
	};
	Transfer = new FHttpTransfer( Request );

	// Show progress while connecting.
	ReceiveData( NULL, 0 );
	unguard;
}

void UAssetDownload::Tick()
{
	guard(UAssetDownload::Tick);
	if( Transfer && !SkippedFile && !*Error )
	{
		// The web page holds the body in memory until it is complete, so one that outgrows the package is dropped here.
		UBOOL Done = Transfer->Poll();
		if( Transfer->Received>ExpectedSize )
			DownloadError( LocalizeError(TEXT("NetSize"),TEXT("Engine")) );
		else if( !Done )
		{
			// The web page gets the body only at the end, so progress comes from the transfer.
			ShowProgress( (INT)Transfer->Received );
			return;
		}
		long Status = Transfer->Complete ? Transfer->Status : 0;
		if( !Transfer->Ok() && !*Error )
		{
			debugf( NAME_DevNet, TEXT("Asset host failed: %s (%i) %s"), Info->Parent->GetName(), (INT)Status, *appFromUtf8( Transfer->Error.c_str() ) );
			DownloadError( LocalizeError(TEXT("ConnectionFailed"),TEXT("Engine")) );
			// A file the host lacks says nothing about the host, and neither does an address that a server named.
			if( (Status<400 || Status>=500) && Connection->DownloadInfo(AttemptNumber).Params==HostUrl() )
				GHostRetryTime = appSeconds() + HOST_RETRY_SECONDS;
		}
	}
	// This deletes the download.
	DownloadDone();
	unguard;
}

UBOOL UAssetDownload::TrySkipFile()
{
	guard(UAssetDownload::TrySkipFile);
	if( !Super::TrySkipFile() )
		return 0;
	// The server takes a skipped package off its list as well.
	Connection->Logf( TEXT("SKIP GUID=%s"), Info->Guid.String() );
	return 1;
	unguard;
}

void UAssetDownload::Destroy()
{
	guard(UAssetDownload::Destroy);
	if( Transfer )
	{
		delete Transfer;
		Transfer = NULL;
	}
	Super::Destroy();
	unguard;
}
IMPLEMENT_CLASS(UAssetDownload)
