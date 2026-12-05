/*=============================================================================
	UStreamInterface.cpp: Streaming music file manager / ID3 Tag reader/writer
	Copyright 1997-2003 Epic Games, Inc. All Rights Reserved.

Revision history:
	* Created by Ron Prestenback
=============================================================================*/
#include "UStreamPrivate.h"

IMPLEMENT_CLASS(UStreamBase);
IMPLEMENT_CLASS(UStreamInteraction);	// handles input & stream notifications
IMPLEMENT_CLASS(UStreamInterface);		// file manager
IMPLEMENT_CLASS(UStream);               // contains information regarding a single song file
IMPLEMENT_CLASS(UStreamTag);            // contains ID3 tag information

FArchive& operator<<( FArchive& Ar, EID3TextEncoding& Encoding )
{
	BYTE* B = (BYTE*)&Encoding;
	Ar << *B;
	return Ar;
}

FArchive& operator<<( FArchive& Ar, ETagGenre& Genre )
{
	BYTE* G = (BYTE*)&Genre;
	Ar << *G;
	return Ar;
}

FFilePath::FFilePath()
{ }

FFilePath::FFilePath( const TCHAR* FullPathName )
: FullPath(FullPathName)
{
	INT pos = FullPath.InStr(PATH_SEPARATOR,1);
	if ( pos != INDEX_NONE )
		pos++;

	Directory = FullPath.Left(pos);
	INT extpos = FullPath.InStr(TEXT("."),1);
	if ( extpos == INDEX_NONE )
	{
		extpos = FullPath.Len();
		FullPath += TEXT(".mp3");
	}

	Extension = FullPath.Mid(extpos+1);
	if ( Extension != TEXT("mp3") && Extension != TEXT("ogg") )
		debugf(TEXT("Invalid extension %s"), *Extension);

	Filename = FullPath.Left(extpos).Mid(pos);
}

FFilePath::FFilePath( const TCHAR* InDir, const TCHAR* InFileName, const TCHAR* InExtension )
: Directory(InDir), Filename(InFileName), Extension(InExtension)
{
	if ( Directory.Right(1) != PATH_SEPARATOR )
		Directory += PATH_SEPARATOR;
	FullPath = Directory + Filename + TEXT(".") + Extension;
}

FFilePath::FFilePath( TArray<FString>& InDirectories, const TCHAR* InDir, const TCHAR* InFileName, const TCHAR* InExtension )
: DirectoryParts(InDirectories), Directory(InDir), Filename(InFileName), Extension(InExtension)
{ }

// =======================================================================================================================================================
// =======================================================================================================================================================
// UStreamBase
// =======================================================================================================================================================
// =======================================================================================================================================================

void UStreamBase::execGetPathSeparator( FFrame& Stack, RESULT_DECL )
{
	FGuardExec Guard(TEXT("UStreamBase::execGetPathSeparator"), Stack);

	P_FINISH;

	*(FString*)Result = PATH_SEPARATOR;
}

void UStreamBase::execIsCaseSensitive( FFrame& Stack, RESULT_DECL )
{
	FGuardExec Guard(TEXT("UStreamBase::execIsCaseSensitive"), Stack);

	P_FINISH;

	*(UBOOL*)Result = GFileManager ? GFileManager->IsCaseSensitive() : 1;
}

void UStreamBase::execMultiply_StrStr( FFrame& Stack, RESULT_DECL )
{
	FGuardExec Guard(TEXT("UStreamInterface::execMultiply_StrStr"), Stack);

	P_GET_STR(A);
	P_GET_STR(B);
	P_FINISH;

	*(FString*)Result = A * B;
}

void UStreamBase::execMultiplyEqual_StrStr( FFrame& Stack, RESULT_DECL )
{
	FGuardExec Guard(TEXT("UStreamInterface::execMultiplyEqual_StrStr"), Stack);

	P_GET_STR_REF(A);
	P_GET_STR(B);
	P_FINISH;

	*(FString*)Result = ( *A *= B );
}

// =======================================================================================================================================================
// =======================================================================================================================================================
// UStreamInteraction
// =======================================================================================================================================================
// =======================================================================================================================================================

void UStreamInteraction::execIsPaused( FFrame& Stack, RESULT_DECL )
{
	FGuardExec Guard(TEXT("UStreamInteraction::execIsPaused"), Stack);

	P_GET_INT_OPTX(SongHandle,CurrentSongHandle);
	P_FINISH;

	if ( SongHandle != UCONST_INVALIDSONGHANDLE && ViewportOwner && ViewportOwner->Actor && ViewportOwner->Actor->GetLevel()->Engine->Audio )
		*(UBOOL*)Result = ViewportOwner->Actor->GetLevel()->Engine->Audio->IsPaused(SongHandle);
}

// =======================================================================================================================================================
// =======================================================================================================================================================
// UStreamInterface
// =======================================================================================================================================================
// =======================================================================================================================================================

// The music player reads and lists any file and folder, which a server's script must not.
void UStreamInterface::execGetBaseDirectory( FFrame& Stack, RESULT_DECL )
{
	FGuardExec Guard(TEXT("UStreamInterface::execGetBaseDirectory"), Stack);

	P_FINISH;
	if( GSandboxDepth )
	{
		*(FString*)Result = TEXT("");
		return;
	}

	FString OldBaseDir = GFileManager->GetDefaultDirectory();
	if ( GFileManager->SetDefaultDirectory(TEXT("..\\Music")) )
		*(FString*)Result = *GFileManager->GetDefaultDirectory();
	else *(FString*)Result = OldBaseDir;

	GFileManager->SetDefaultDirectory(*OldBaseDir);
}

void UStreamInterface::execCreateDirectory( FFrame& Stack, RESULT_DECL )
{
	FGuardExec Guard(TEXT("UStreamInterface::execCreateDirectory"), Stack);

	P_GET_STR(DirectoryName);
	P_FINISH;
	if( GSandboxDepth )
	{
		*(FString*)Result = TEXT("");
		return;
	}

	FString& StringResult = *(FString*)Result = TEXT("");
	if ( !GFileManager || DirectoryName == TEXT("") )
		return;

	if ( GFileManager->MakeDirectory(*DirectoryName) )
		StringResult = GFileManager->ExpandPath(*DirectoryName);
}

void UStreamInterface::execRemoveDirectory( FFrame& Stack, RESULT_DECL )
{
	FGuardExec Guard(TEXT("UStreamInterface::execRemoveDirectory"), Stack);

	P_GET_STR(DirectoryName);
	P_FINISH;
	if( GSandboxDepth )
	{
		*(UBOOL*)Result = 0;
		return;
	}

	*(UBOOL*)Result = GFileManager && GFileManager->DeleteDirectory(*DirectoryName);
}

void UStreamInterface::execValidDirectory( FFrame& Stack, RESULT_DECL )
{
	FGuardExec Guard(TEXT("UStreamInterface::execValidDirectory"), Stack);

	P_GET_STR_OPTX(DirectoryName,CurrentDirectory);
	P_FINISH;
	if( GSandboxDepth )
	{
		*(UBOOL*)Result = 0;
		return;
	}

	if ( !GFileManager )
	{
		*(UBOOL*)Result = 0;
		return;
	}

	FString OldDirectory = GFileManager->GetDefaultDirectory();
	*(UBOOL*)Result = GFileManager->SetDefaultDirectory(*DirectoryName);
	GFileManager->SetDefaultDirectory(*OldDirectory);
}

void UStreamInterface::execGetDriveLetters( FFrame& Stack, RESULT_DECL )
{
	guard(UStreamInterface::execGetDriveLetters);

	P_GET_TARRAY_REF(Letters,FString);
	P_FINISH;
	if( GSandboxDepth )
	{
		*(UBOOL*)Result = 0;
		return;
	}

	FString Drives;

	if ( GFileManager->GetDriveLetters( Drives ) )
		Drives.ParseIntoArray( TEXT(";"), Letters );

	*(UBOOL*)Result = Letters->Num();
	unguard;
}

void UStreamInterface::execGetDirectoryContents( FFrame& Stack, RESULT_DECL )
{
	FGuardExec Guard(TEXT("UStreamInterface::execGetDirectoryContents"), Stack);

	P_GET_TARRAY_REF(Files,FString);
	P_GET_STR_OPTX(DirectoryName,TEXT("."));
	P_GET_BYTE_OPTX(FileType,1);
	P_FINISH;
	if( GSandboxDepth )
	{
		*(UBOOL*)Result = 0;
		return;
	}

	UBOOL& BoolResult = *(UBOOL*)Result;
	TArray<FString>& ArrayResult = *Files;

	if ( GFileManager )
	{
		if ( FileType == FILE_Directory )
		{
			if ( DirectoryName.Right(1) == PATH_SEPARATOR )
				DirectoryName += TEXT("*.*");

			else if ( eventParseExtension(DirectoryName) == TEXT("") )
				DirectoryName += FString::Printf(TEXT("%s%s"), PATH_SEPARATOR, TEXT("*"));

			ArrayResult += GFileManager->FindFiles( *DirectoryName, 0, 1 );
		}
		else
		{
			INT dotpos = DirectoryName.InStr(TEXT("."),1);
			INT pathpos = DirectoryName.InStr(PATH_SEPARATOR,1);
			if ( dotpos != INDEX_NONE && (pathpos == INDEX_NONE || pathpos < dotpos) )
				DirectoryName = DirectoryName.Left(dotpos);

			else if ( DirectoryName.Right(1) == PATH_SEPARATOR )
				DirectoryName += TEXT("*");

			FString Extension = eventConvertToFileExtension(FileType);
			if ( Extension == TEXT("") )
			{
				debugf(NAME_MusicPlayer, TEXT("StreamInterface.GetDirectoryContents() - Invalid filetype requested %i"), FileType);
				return;
			}

			dotpos = Extension.InStr(TEXT(";"));
			if ( dotpos != INDEX_NONE )
			{
				// Handle multiple file extensions for this type
				TArray<FString> Extensions;
				Extension.ParseIntoArray(TEXT(";"), &Extensions);
				for ( INT i = 0; i < Extensions.Num(); i++ )
					ArrayResult += GFileManager->FindFiles( *(DirectoryName + Extensions(i)), 1, 0 );
			}
			else ArrayResult += GFileManager->FindFiles( *(DirectoryName + Extension), 1, 0 );
		}
	}

	BoolResult = Files->Num() > 0;
}

void UStreamInterface::execValidFile( FFrame& Stack, RESULT_DECL )
{
	FGuardExec Guard(TEXT("UStreamInterface::execValidFile"), Stack);

	P_GET_STR(FileName);
	P_FINISH;
	if( GSandboxDepth )
	{
		*(UBOOL*)Result = 0;
		return;
	}

	*(UBOOL*)Result = GFileManager && GFileManager->FileSize(*FileName) > 0;
}

void UStreamInterface::execCreateStream( FFrame& Stack, RESULT_DECL )
{
	FGuardExec Guard(TEXT("UStreamInterface::execCreateStream"), Stack);

	P_GET_STR(FileName);
	P_GET_UBOOL_OPTX(bStrict,0);
	P_FINISH;
	if( GSandboxDepth )
	{
		*(UObject**)Result = NULL;
		return;
	}

	*(UObject**)Result = CreateStream(FileName,bStrict);
}

UStream* UStreamInterface::CreateStream( FString& FileName, UBOOL bStrict )
{
	guard(UStreamInterface::CreateStream);

	if ( FileName == TEXT("") || !GFileManager )
		return NULL;

TryAgain:
	if ( GFileManager->FileSize(*FileName) <= 0 )
	{
		if ( !bStrict && CurrentDirectory != TEXT("*") )
		{
			FileName = CurrentDirectory + FileName;
			bStrict = 1;
			goto TryAgain;
		}

		debugf(NAME_MusicPlayer, TEXT("StreamInterface.CreateStream() - file not found '%s'"), *FileName);
		return NULL;
	}

	BYTE Type = eventConvertToFileType(FileName);
	if ( Type != FILE_Stream )
	{
		debugf(NAME_MusicPlayer, TEXT("StreamInterface.CreateStream() - invalid file type specified '%s'"), *FileName);
		return NULL;
	}

	UStream* NewStream = Cast<UStream>( StaticConstructObject(UStream::StaticClass(), UObject::GetTransientPackage(), NAME_None, 0, NULL) );
    if ( !NewStream )
		return NULL;

    NewStream->eventCreated();
	if ( eventParsePath( FileName, NewStream->PathName ) )
		NewStream->LoadID3Tag();
	else debugf(NAME_MusicPlayer, TEXT("StreamInterface.CreateStream() - Error parsing path while attempting to link tag to '%s'"), *FileName);

	NewStream->bReadOnly = GFileManager->IsReadOnly(*FileName);
	NewStream->Type = Type;

	return NewStream;

	unguard;
}

void UStreamInterface::execLoadPlaylist( FFrame& Stack, RESULT_DECL )
{
	FGuardExec Guard(TEXT("UStreamInterface::execLoadPlaylist"), Stack);

	P_GET_STR(FileName);
	P_GET_TARRAY_REF(Lines,FString);
	P_GET_UBOOL_OPTX(bStrict,0);
	P_FINISH;
	if( GSandboxDepth )
	{
		*(UBOOL*)Result = 0;
		return;
	}

	TArray<FString>& Playlist = *Lines;

	if ( eventConvertToFileType(FileName) != FILE_Playlist )
	{
		debugf(NAME_MusicPlayer, TEXT("StreamInterface.LoadPlaylist() - invalid filename specified '%s'"), *FileName);
		*(UBOOL*)Result = 0;
		return;
	}

	Playlist.Empty();
	LoadPlaylist( FileName, Playlist );
	*(UBOOL*)Result = Playlist.Num() > 0;
}

void UStreamInterface::LoadPlaylist( FString& FileName, TArray<FString>& Lines, UBOOL bStrict ) const
{
	guard(UStreamInterface::LoadPlaylist);

	FString Result;

	if ( !bStrict && CurrentDirectory != TEXT("*") && GFileManager->FileSize(*FileName) <= 0 )
		FileName = CurrentDirectory + *FileName;

	if ( !appLoadFileToString( Result, *FileName, GFileManager ) )
	{
		debugf(NAME_MusicPlayer, TEXT("StreamInterface.LoadPlaylist() - error attempting to read contents of playlist file '%s'"), *FileName);
		return;
	}

	// A playlist saved on either system reads the same on both
	Result.ParseIntoArray( TEXT("\n"), &Lines );
	for( INT i=0; i<Lines.Num(); i++ )
		if( Lines(i).Right(1)==TEXT("\r") )
			Lines(i) = Lines(i).LeftChop(1);

	unguard;
}

// =======================================================================================================================================================
// =======================================================================================================================================================
// UStream
// =======================================================================================================================================================
// =======================================================================================================================================================

void UStream::execLoadID3Tag( FFrame& Stack, RESULT_DECL )
{
	FGuardExec Guard(TEXT("UStream::execLoadID3Tag"), Stack);

	P_FINISH;

	*(UBOOL*)Result = LoadID3Tag();
}

void UStream::execSaveID3Tag( FFrame& Stack, RESULT_DECL )
{
	FGuardExec Guard(TEXT("UStream::execSaveID3Tag"), Stack);
	P_FINISH;

	*(UBOOL*)Result = SaveID3Tag();
}

UBOOL UStream::LoadID3Tag()
{
	guard(UStream::LoadIDTag);

	if ( PathName.FullPath == TEXT("") )
		return 0;

	if ( !IDTag )
		IDTag = CastChecked<UStreamTag>(StaticConstructObject(UStreamTag::StaticClass(), this));

	return IDTag->LinkTag();
	unguard;
}

UBOOL UStream::SaveID3Tag()
{
	guard(UStream::SaveID3Tag);

	check(IDTag != NULL);
	return IDTag->SaveTag();
	unguard;
}

// =======================================================================================================================================================
// =======================================================================================================================================================
// UStreamTag
// =======================================================================================================================================================
// =======================================================================================================================================================

UBOOL UStreamTag::HasV2Tag( FArchive* InReader ) const
{
	guard(UStreamTag::HasV2Tag);

	if ( !InReader )
		return 0;

	if ( InReader->TotalSize() < sizeof(FID3TagV2) )
		return 0;

	BYTE Test[3] = { 0 }, Compare[3] = { 'I','D','3' };

	InReader->Seek(0);
	InReader->Serialize( Test, 3 );
	InReader->Seek(0);

	for ( INT i = 0; i < 3; i++ )
		if ( Test[i] != Compare[i] )
			return 0;

	return 1;
	unguard;
}

UBOOL UStreamTag::HasV1Tag( FArchive* InReader ) const
{
	guard(UStreamTag::HasV1Tag);

	if ( !InReader )
		return false;

	INT size = InReader->TotalSize();
	if ( size < 128 )
		return false;

	BYTE Test[3] = { 0 }, Compare[3] = { 'T','A','G' };

	InReader->Seek( size - 128 );
	InReader->Serialize( &Test, 3 );
	InReader->Seek(0);

	for ( INT i = 0; i < 3; i++ )
		if ( Test[i] != Compare[i] )
			return false;

	return true;
	unguard;
}

UBOOL UStreamTag::LinkTag()
{
	guard(UStreamTag::LinkTag);

	V1Tag TagV1 = (V1Tag)NativeID3Tag[0];
	V2Tag TagV2 = (V2Tag)NativeID3Tag[1];

	FArchive* Reader = GFileManager->CreateFileReader( *(Cast<UStream>(GetOuter())->PathName.FullPath) );
	if ( !Reader ) return 0;
	if ( Reader->IsError() )
	{
		delete Reader;
		return 0;
	}

	if ( HasV2Tag(Reader) )
	{
		if ( !TagV2 ) TagV2 = new FID3TagV2;
		*Reader << *TagV2;
	}

	if ( HasV1Tag(Reader) )
	{
		if ( !TagV1 ) TagV1 = new FID3TagV1;
		*Reader << *TagV1;
	}

	delete Reader;

	if ( TagV2 && TagV2->Frames.Num() )
		for ( INT i = 0; i < TagV2->Frames.Num(); i++ )
			new(Fields) FID3Field(&TagV2->Frames(i));

	else if ( TagV1 )
		TagV1->RenderFields(this);

	if ( TagV1 || TagV2 )
	{
		RefreshShortcuts();
		return 1;
	}

	return 0;

	unguard;
}

UBOOL UStreamTag::SaveTag()
{
	guard(UStreamTag::SaveTag);

	return 0;

	V1Tag TagV1 = (V1Tag)NativeID3Tag[0];
	V2Tag TagV2 = (V2Tag)NativeID3Tag[1];

	if ( !TagV1 && !TagV2 )
		return 0;

	FArchive* Writer = GFileManager->CreateFileWriter( *(Cast<UStream>(GetOuter())->PathName.FullPath), FILEWRITE_AllowRead|FILEWRITE_Unbuffered );
	checkSlow(Writer);

	if ( TagV2 ) *Writer << *TagV2;
	if ( TagV1 ) *Writer << *TagV1;

	delete Writer;
	RefreshShortcuts();

	return 1;

	unguard;
}


void UStreamTag::execDumpTag( FFrame& Stack, RESULT_DECL )
{
	FGuardExec Guard(TEXT("UStreamTag::execDumpTag"), Stack);

	P_FINISH;

	V1Tag TagV1 = (V1Tag)NativeID3Tag[0];
	V2Tag TagV2 = (V2Tag)NativeID3Tag[1];

	if ( !TagV1 && !TagV2 )
	{
		debugf(TEXT("No tags!"));
		return;
	}

	debugf(NAME_MusicPlayer, TEXT("TAGDUMP: %s"), *(CastChecked<UStream>(GetOuter())->PathName.FullPath) );
	if ( TagV1 ) TagV1->DumpTag();
	if ( TagV2 ) TagV2->DumpTag();
}

void UStreamTag::RefreshShortcuts()
{
	guard(UStreamTag::RefreshShortcuts);

	if ( Fields.Num() == 0 )
	{
		debugf(NAME_MusicPlayer, TEXT("ID3 tag for %s has no fields!"), *(CastChecked<UStream>(GetOuter())->PathName.FullPath));
		return;
	}

	for ( INT i = 0; i < Fields.Num(); i++ )
	{
		switch ( Fields(i).FieldID )
		{
		case FRAME_TITLE:             Title = Fields(i); break;
		case FRAME_TRACKNUM:    TrackNumber = Fields(i); break;
		case FRAME_LEADARTIST:       Artist = Fields(i); break;
		case FRAME_ALBUM:             Album = Fields(i); break;
		case FRAME_YEAR:               Year = Fields(i); break;
		case FRAME_CONTENTTYPE:       Genre = Fields(i); break;
		case FRAME_SONGLEN:        Duration = Fields(i); break;
		}
	}

	if ( DELEGATE_IS_SET(OnRefresh) )
		delegateOnRefresh();

	unguard;
}

FID3Field::FID3Field( PTRINT Ref, BYTE ID ) : Reference(Ref), FieldID(ID) 
{
	appMemzero( IDCode, 4 );
}

FID3Field::FID3Field( const FID3V2Frame* frame )            // Conversion constructor
{
	guard(FID3Field::FID3Field);

	if ( frame )
	{
		Reference = (PTRINT) &frame;

		TCHAR CodeText[5];
		INT i;

		appMemcpy( IDCode, frame->Header.IDText, 4 );

		FrameTypeList* List = UStreamInteraction::GetFrameTypes();
		for ( i = 0; i < ARRAY_COUNT(List->FrameTypes); i++ )
		{
			if ( List->FrameTypes[i].TestFrameID(appFromAnsi((ANSICHAR*)IDCode,NULL,5), FieldID, FieldName) )
				break;
		}
		
		if ( i == ARRAY_COUNT(List->FrameTypes) )
			debugf(NAME_MusicPlayer, TEXT("Couldn't find a matching frametype for %s"), CodeText);

		FieldValue = frame->Data;
	}

	unguard;
}

 // Copy constructor
FID3Field::FID3Field( const FID3Field& Other )
: FieldID(Other.FieldID), Reference(Other.Reference), FieldName(Other.FieldName), FieldValue(Other.FieldValue)
{
	appMemcpy( IDCode, Other.IDCode, 4 );
}


UBOOL FID3TagV1::RenderFields( UStreamTag* Tag ) const
{
	{
		guard(FID3TagV1::RenderFields);

		if ( !Tag ) return 0;
		FrameTypeList* List = UStreamInteraction::GetFrameTypes();
		check(List);

		// SongTitle
		if ( SongTitle[0] )
		{
			FID3Field* field = new(Tag->Fields) FID3Field;
			field->FieldID = FRAME_TITLE;

			for ( INT i = 0; i < ARRAY_COUNT(List->FrameTypes); i++ )
			{
				if ( List->FrameTypes[i].Type == field->FieldID )
				{
					field->FieldName = List->FrameTypes[i].Description;
					break;
				}
			}

			ByteToString( SongTitle, field->FieldValue, ARRAY_COUNT(SongTitle) );
		}

		// Artist
		if ( Artist[0] )
		{
			FID3Field* field = new(Tag->Fields) FID3Field;
			field->FieldID = FRAME_LEADARTIST;

			for ( INT i = 0; i < ARRAY_COUNT(List->FrameTypes); i++ )
			{
				if ( List->FrameTypes[i].Type == field->FieldID )
				{
					field->FieldName = List->FrameTypes[i].Description;
					break;
				}
			}

			ByteToString( SongTitle, field->FieldValue, ARRAY_COUNT(SongTitle) );
		}

		// Album
		if ( Album[0] )
		{
			FID3Field* field = new(Tag->Fields) FID3Field;
			field->FieldID = FRAME_ALBUM;
			for ( INT i = 0; i < ARRAY_COUNT(List->FrameTypes); i++ )
			{
				if ( List->FrameTypes[i].Type == field->FieldID )
				{
					field->FieldName = List->FrameTypes[i].Description;
					break;
				}
			}

			ByteToString( Album, field->FieldValue, ARRAY_COUNT(Album) );
		}

		// Year
		if ( Year[0] )
		{
			FID3Field* field = new(Tag->Fields) FID3Field;
			field->FieldID = FRAME_YEAR;
			for ( INT i = 0; i < ARRAY_COUNT(List->FrameTypes); i++ )
			{
				if ( List->FrameTypes[i].Type == field->FieldID )
				{
					field->FieldName = List->FrameTypes[i].Description;
					break;
				}
			}

			ByteToString( SongTitle, field->FieldValue, ARRAY_COUNT(Year) );
		}

		// TrackNum
		FID3Field* field = new(Tag->Fields) FID3Field;
		field->FieldID = FRAME_TRACKNUM;
		for ( INT i = 0; i < ARRAY_COUNT(List->FrameTypes); i++ )
		{
			if ( List->FrameTypes[i].Type == field->FieldID )
			{
				field->FieldName = List->FrameTypes[i].Description;
				break;
			}
		}

		field->FieldValue = appItoa( (INT)TrackNum );

		// Genre
		field = new(Tag->Fields) FID3Field;
		field->FieldID = FRAME_CONTENTTYPE;
		for ( INT i = 0; i < ARRAY_COUNT(List->FrameTypes); i++ )
		{
			if ( List->FrameTypes[i].Type == field->FieldID )
			{
				field->FieldName = List->FrameTypes[i].Description;
				break;
			}
		}

		field->FieldValue = appItoa((INT)Genre);
		return 1;
		unguard;
	}
}

void FID3TagV1::ByteToString( const BYTE* Text, FString& Str, INT Count ) const
{
	guard(FID3TagV1::ByteToString);

	TArray<TCHAR>& cArray = Str.GetCharArray();
	cArray.SetSize(Count+1);
	for( INT i=0; i<Count; i++ )
		cArray(i)=FromAnsi( (ANSICHAR)Text[i] );

	if( cArray.Num()==1 )
		Str.Empty();
	else cArray(Count) = 0;

	unguard;
}
