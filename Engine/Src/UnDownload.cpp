/*=============================================================================
	UnDownload.cpp: Unreal file-download interface
	Copyright 1997-2000 Epic Games, Inc. All Rights Reserved.

Revision history:
	* Created by Jack Porter.
=============================================================================*/

#include "EnginePrivate.h"
#include "UnNet.h"
#include "FConfigCacheIni.h"

/*-----------------------------------------------------------------------------
	UDownload implementation.
-----------------------------------------------------------------------------*/

void UDownload::StaticConstructor()
{
	guard(UDownload::StaticConstructor);
	DownloadParams = TEXT("");
	UseCompression = 0;
	unguard;
}
void UDownload::Serialize( FArchive& Ar )
{
	guard(UDownload::Serialize);
	Super::Serialize( Ar );
	Ar << Connection;
	unguard;
}
UBOOL UDownload::TrySkipFile()
{
	guard(UDownload::TrySkipFile);
	if( RecvFileAr && Info->PackageFlags & PKG_ClientOptional )
	{
		SkippedFile = 1;
		return 1;
	}
	return 0;
	unguard;
}
void UDownload::ReceiveFile( UNetConnection* InConnection, INT InPackageIndex, const TCHAR *Params, UBOOL InCompression, INT InAttempt )
{
	guard(UDownload::ReceiveFile);
	Connection = InConnection;
	PackageIndex = InPackageIndex;
	Info = &Connection->PackageMap->List( PackageIndex );
	AttemptNumber = InAttempt;
	// An earlier download method may have left its own size behind.
	ExpectedSize = Info->DownloadSize = Info->FileSize;
	unguard;
}
static UBOOL ParseStockLine( FString Line, INT& Size, FString& MD5, FString& Path )
{
	TArray<FString> Parts;
	if( Line.ParseIntoArray( TEXT(" "), &Parts )!=3 )
		return 0;
	Size = appAtoi( *Parts(0) );
	MD5 = Parts(1);
	Path = Parts(2);
	return 1;
}
UBOOL UDownload::StockPackage( const FGuid& Guid, INT& Size, FString& MD5, FString& Path )
{
	guard(UDownload::StockPackage);
	FString Line;
	return GConfig->GetString( TEXT("Stock"), Guid.String(), Line, TEXT("StockPackages.ini") ) && ParseStockLine( Line, Size, MD5, Path );
	unguard;
}
UBOOL UDownload::StockPackageNamed( const TCHAR* Name, FString& Guid, INT& Size, FString& MD5, FString& Path )
{
	guard(UDownload::StockPackageNamed);
	TMultiMap<FString,FString>* Stock = GConfig->GetSectionPrivate( TEXT("Stock"), 0, 1, TEXT("StockPackages.ini") );
	if( !Stock )
		return 0;
	const TCHAR* Base = Name;
	for( const TCHAR* C=Name; *C; C++ )
		if( *C=='/' || *C=='\\' )
			Base = C + 1;
	FString Wanted = Base;
	UBOOL HasExt = Wanted.InStr( TEXT(".") )>=0;

	// Some names are both a texture and a static mesh package, a bare one of those is left alone.
	INT Matches = 0;
	for( TMultiMap<FString,FString>::TIterator It(*Stock); It; ++It )
	{
		INT ItSize;
		FString ItMD5, ItPath;
		if( !ParseStockLine( It.Value(), ItSize, ItMD5, ItPath ) || ItPath.Left(5)==TEXT("Maps/") )
			continue;
		FString File = ItPath.Mid( ItPath.InStr( TEXT("/"), 1 ) + 1 );
		if( appStricmp( HasExt ? *File : *File.Left( File.InStr( TEXT(".") ) ), *Wanted )==0 )
		{
			Matches++;
			Guid = It.Key();
			Size = ItSize;
			MD5 = ItMD5;
			Path = ItPath;
		}
	}
	return Matches==1;
	unguard;
}
FString UDownload::FileMD5( const TCHAR* Filename )
{
	FMD5Context Context;
	appMD5Init( &Context );
	FArchive* Ar = GFileManager->CreateFileReader( Filename );
	BYTE Buffer[65536];
	for( INT Left=Ar ? Ar->TotalSize() : 0; Left>0; )
	{
		INT Count = Min<INT>( Left, sizeof(Buffer) );
		Ar->Serialize( Buffer, Count );
		appMD5Update( &Context, Buffer, Count );
		Left -= Count;
	}
	delete Ar;
	BYTE Digest[16];
	appMD5Final( Digest, &Context );
	FString Result;
	for( INT i=0; i<16; i++ )
		Result += FString::Printf( TEXT("%02x"), Digest[i] );
	return Result;
}
// Blocks unpack to a thousand times their size, so a small download could fill the disk before the size check
// after unpacking sees it.
SQWORD UDownload::UnpackedSize( const TCHAR* Filename )
{
	FArchive* Ar = GFileManager->CreateFileReader( Filename );
	if( !Ar )
		return -1;
	SQWORD Total = 0;
	while( !Ar->IsError() && Ar->Tell()+8<=Ar->TotalSize() )
	{
		DWORD ComSize, UncSize;
		Ar->Serialize( &ComSize, sizeof(ComSize) );
		Ar->Serialize( &UncSize, sizeof(UncSize) );
		ComSize = INTEL_ORDER32(ComSize);
		if( ComSize > (DWORD)(Ar->TotalSize()-Ar->Tell()) )
			break;
		Total += INTEL_ORDER32(UncSize);
		Ar->Seek( Ar->Tell()+ComSize );
	}
	if( Ar->IsError() || Ar->Tell()!=Ar->TotalSize() )
		Total = -1;
	delete Ar;
	return Total;
}
void UDownload::ReceiveData( BYTE* Data, INT Count )
{
	guard(UDownload::ReceiveData)
	// Receiving spooled file data.
	if( Transfered==0 && !RecvFileAr )
	{
		// Open temporary file initially.
		debugf( NAME_DevNet, TEXT("Receiving package '%s'"), Info->Parent->GetName() );
		GFileManager->MakeDirectory( *GSys->CachePath, 1 );
		appCreateTempFilename( *GSys->CachePath, TempFilename );
		RecvFileAr = GFileManager->CreateFileWriter( TempFilename );
	}

	// Receive.
	if( !RecvFileAr )
	{
		// Opening file failed.
		DownloadError( LocalizeError(TEXT("NetOpen"),TEXT("Engine")) );
	}
	else if( ExpectedSize<0 || (QWORD)Transfered+Count > (IsCompressed ? (QWORD)ExpectedSize+ExpectedSize/16+4096 : (QWORD)ExpectedSize) )
	{
		// The size check after the transfer comes too late to stop a server from filling the disk. Compressed
		// data may grow a little over the package size.
		DownloadError( LocalizeError(TEXT("NetSize"),TEXT("Engine")) );
	}
	else
	{
		if( Count > 0 )
			RecvFileAr->Serialize( Data, Count );
		if( RecvFileAr->IsError() )
		{
			// Write failed.
			DownloadError( *FString::Printf( LocalizeError(TEXT("NetWrite"),TEXT("Engine")), TempFilename ) );
		}
		else
		{
			// Successful.
			Transfered += Count;
			ShowProgress( Transfered );
		}
	}	
	unguard;
}
// Rounded down, so a file never shows its total before it is complete.
static FString FormatSize( INT Bytes, FLOAT Scale, UBOOL Decimal )
{
	return Decimal ? FString::Printf( TEXT("%.1f"), appFloor(Bytes*10.f/Scale)/10.f ) : FString::Printf( TEXT("%i"), (INT)(Bytes/Scale) );
}
void UDownload::ShowProgress( INT Received )
{
	guard(UDownload::ShowProgress);
	// Decimal units, as phones and desktops show them. Both numbers take the unit of the total so the line holds still.
	INT Total = Info->DownloadSize;
	// Compressed channel data can run a little over the package size.
	Received = Min( Received, Total );
	UBOOL Mega = Total>=1000000, Kilo = Total>=1000;
	FLOAT Scale = Mega ? 1000000.f : Kilo ? 1000.f : 1.f;
	UBOOL Decimal = Kilo && Total/Scale<100.f;
	const TCHAR* Unit = LocalizeProgress( Mega ? TEXT("UnitMB") : Kilo ? TEXT("UnitKB") : TEXT("UnitB"), TEXT("Engine") );
	INT Percent = Total>0 ? (INT)(100.0*Received/Total) : 0;
	TCHAR Msg1[256], Msg2[256];
	appSprintf( Msg1, (Info->PackageFlags&PKG_ClientOptional)?LocalizeProgress(TEXT("ReceiveOptionalFile"),TEXT("Engine")):LocalizeProgress(TEXT("ReceiveFile"),TEXT("Engine")), Info->Parent->GetName() );
	appSprintf( Msg2, FileCount ? TEXT("%i/%i, ") : TEXT(""), FileNumber, FileCount );
	appSprintf( Msg2 + appStrlen(Msg2), LocalizeProgress(TEXT("ReceiveProgress"),TEXT("Engine")), *FormatSize(Received,Scale,Decimal), *FormatSize(Total,Scale,Decimal), Unit, Percent );
	Connection->Driver->Notify->NotifyProgress( TEXT(""), Msg1, Msg2, 4.f );
	unguard;
}
void UDownload::DownloadError( const TCHAR* InError )
{
	guard(UDownload::DownloadError);
	// Failure.
	appStrncpy( Error, InError, ARRAY_COUNT(Error) );
	unguard;
}
void UDownload::DownloadDone()
{
	guard(UDownload::DownloadDone);
	if( RecvFileAr )
	{
		delete RecvFileAr;
		RecvFileAr = NULL;
	}
	if( SkippedFile )
	{
		debugf( TEXT("Skipped download of '%s'"), Info->Parent->GetName() );
		// A download that ends before any data came has no temporary file.
		if( *TempFilename )
			GFileManager->Delete( TempFilename );
		TCHAR Msg[256];
		appSprintf( Msg, TEXT("Skipped '%s'"), Info->Parent->GetName() );
		Connection->Driver->Notify->NotifyProgress( TEXT(""),TEXT("Success"), Msg, 4.f );
		Connection->Driver->Notify->NotifyReceivedFile( Connection, PackageIndex, TEXT(""), 1, AttemptNumber );
	}
	else
	{
		TCHAR Dest[256];

		// Tack on the generation information about a package

		appSprintf( Dest, TEXT("%s") PATH_SEPARATOR TEXT("%s-%i.uxx"), *GSys->CachePath, Info->Guid.String(), Info->RemoteGeneration );

		if( !*Error && Transfered==0 )
			DownloadError( *FString::Printf( LocalizeError(TEXT("NetRefused"),TEXT("Engine")), Info->Parent->GetName() ) );
		if( !*Error && IsCompressed )
		{
			TCHAR CFilename[256], CFilenameWithExt[256];
			appStrcpy( CFilename, TempFilename );
			appStrcpy( CFilenameWithExt, TempFilename );
			appStrcat( CFilenameWithExt, COMPRESSED_EXTENSION );
			appCreateTempFilename( *GSys->CachePath, TempFilename );
			if( !GFileManager->Move( CFilenameWithExt, CFilename, 1, 1 ) )
				DownloadError( LocalizeError(TEXT("NetWrite"),TEXT("Engine")) );
			if( !*Error && UnpackedSize( CFilenameWithExt )!=ExpectedSize )
				DownloadError( LocalizeError(TEXT("NetSize"),TEXT("Engine")) );
			if( !*Error && GFileManager->Copy( TempFilename, CFilename, 1, 1, 0, FILECOPY_Decompress, NULL ) != COPY_OK )
				DownloadError( LocalizeError(TEXT("NetSize"),TEXT("Engine")) );
			GFileManager->Delete( CFilenameWithExt );
		}
		if( !*Error && GFileManager->FileSize(TempFilename)!=ExpectedSize )
			DownloadError( LocalizeError(TEXT("NetSize"),TEXT("Engine")) );
		if( !*Error && !appCheckPackageFileGUID(TempFilename, &Info->Guid) )
			DownloadError( *FString::Printf( LocalizeError(TEXT("PackageVersion"),TEXT("Core")),Info->Parent->GetName()) );
		// Servers send stock packages with data cut out, which is all a client may get. A copy of the retail size has to be the retail file.
		INT StockSize;
		FString StockMD5, StockPath;
		if( !*Error && StockPackage( Info->Guid, StockSize, StockMD5, StockPath ) && (ExpectedSize>StockSize || (ExpectedSize==StockSize && FileMD5(TempFilename)!=StockMD5)) )
			DownloadError( *FString::Printf( LocalizeError(TEXT("PackageVersion"),TEXT("Core")),Info->Parent->GetName()) );
		if( !*Error && !GFileManager->Move( Dest, TempFilename ) )
			DownloadError( LocalizeError(TEXT("NetMove"),TEXT("Engine")) );
		if( *Error )
		{
			if( *TempFilename )
				GFileManager->Delete( TempFilename );
			Connection->Driver->Notify->NotifyReceivedFile( Connection, PackageIndex, Error, 0, AttemptNumber );
		}
		else
		{
			// Success.
			TCHAR Msg[256];
			TCHAR IniName[256];
			FConfigCacheIni CacheIni;
			appSprintf( IniName, TEXT("%s") PATH_SEPARATOR TEXT("cache.ini"), *GSys->CachePath );

			CacheIni.SetString( TEXT("Cache"), *FString::Printf(TEXT("%s-%i"),Info->Guid.String(),Info->RemoteGeneration ), *(*Info->URL) ? *Info->URL : Info->Parent->GetName(), IniName );

			appSprintf( Msg, TEXT("Received '%s'"), Info->Parent->GetName() );
			Connection->Driver->Notify->NotifyProgress( TEXT(""), TEXT("Success"), Msg, 4.f );
			Connection->Driver->Notify->NotifyReceivedFile( Connection, PackageIndex, Error, 0, AttemptNumber );
		}
	}
	unguard;
}
void UDownload::Destroy()
{
	guard(UDownload::Destroy);
	if( RecvFileAr )
	{
		delete RecvFileAr;
		RecvFileAr = NULL;
		GFileManager->Delete( TempFilename );
	}
	if( Connection && Connection->Download == this )
		Connection->Download = NULL;
	Connection = NULL;
	Super::Destroy();
	unguard;
}
IMPLEMENT_CLASS(UDownload)

/*-----------------------------------------------------------------------------
	UChannelDownload implementation.
-----------------------------------------------------------------------------*/

void UChannelDownload::StaticConstructor()
{
	guard(UChannelDownload::StaticConstructor);
	DownloadParams = TEXT("Enabled");
	unguard;
}
void UChannelDownload::Serialize( FArchive& Ar )
{
	guard(UChannelDownload::Serialize);
	Super::Serialize( Ar );
	Ar << Ch;
	unguard;
}
UBOOL UChannelDownload::TrySkipFile()
{
	guard(UChannelDownload::TrySkipFile);
	if( Ch && Super::TrySkipFile() )
	{
		FOutBunch Bunch( Ch, 1 );
		FString Cmd = TEXT("SKIP");
		Bunch << Cmd;
		Bunch.bReliable = 1;
		Ch->SendBunch( &Bunch, 0 );
		return 1;
	}
	return 0;
	unguard;
}
void UChannelDownload::ReceiveFile( UNetConnection* InConnection, INT InPackageIndex, const TCHAR *Params, UBOOL InCompression, INT InAttempt )
{
	guard(UChannelDownload::ReceiveFile);
	UDownload::ReceiveFile( InConnection, InPackageIndex, Params, InCompression, InAttempt );

	// Create channel.
	Ch = (UFileChannel *)Connection->CreateChannel( CHTYPE_File, 1 );
	if( !Ch )
	{
		DownloadError( LocalizeError(TEXT("ChAllocate"),TEXT("Engine")) );
		DownloadDone();
		return;
	}

	// Set channel properties.
	Ch->Download = this;
	Ch->PackageIndex = PackageIndex;

	// Send file request.
	FOutBunch Bunch( Ch, 0 );
	Bunch << Info->Guid;
	Bunch.bReliable = 1;
	check(!Bunch.IsError());
	Ch->SendBunch( &Bunch, 0 );
	
	unguard;
}
void UChannelDownload::Destroy()
{
	guard(UChannelDownload);
	if( Ch && Ch->Download == this )
		Ch->Download = NULL;
	Ch = NULL;
	Super::Destroy();
	unguard;
}
IMPLEMENT_CLASS(UChannelDownload)

/*-----------------------------------------------------------------------------
	The End.
-----------------------------------------------------------------------------*/

