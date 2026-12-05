/*=============================================================================
	AFileLog.cpp: Unreal Tournament 2003 mod author logging
	Copyright 1997-2002 Epic Games, Inc. All Rights Reserved.

	Revision history:
		* Created by Joe Wilcox
		* Enhanced by Michiel Hendriks
=============================================================================*/

#include "EnginePrivate.h"

/*-----------------------------------------------------------------------------
	Stat Log Implementation.
-----------------------------------------------------------------------------*/

IMPLEMENT_CLASS(AFileLog);

// Bytes a server's script may write to user logs in a session, a new file counting as a small write.
static UBOOL SandboxMayWrite( INT Bytes )
{
	static FBudget Budget( 4.f*1024*1024, 0.f );
	return !GSandboxDepth || Budget.Take( Bytes );
}

void AFileLog::execOpenLog( FFrame& Stack, RESULT_DECL )
{
	FGuardExec Guard(TEXT("AFileLog::execOpenLog"), Stack);

	P_GET_STR(FName);
	P_GET_STR(FExt);
	P_GET_UBOOL(bOverwrite);
	P_FINISH;

	// close current file before opening
	if( LogAr )	FinishLog();
	if( !SandboxMayWrite(1024) )
		return;

	// Strip all pathing characters from the name

	for (INT i=0;i<appStrlen(*FName);i++)
	{
		if ( (*FName)[i]=='\\' || (*FName)[i]=='.' || (*FName)[i]==':' || (*FName)[i]=='/')
			( (TCHAR*) (*FName) )[i] = '_';
	}

	GFileManager->MakeDirectory( TEXT("..") PATH_SEPARATOR TEXT("UserLogs") );

	FString fileName;
	fileName = TEXT("..") PATH_SEPARATOR TEXT("UserLogs") PATH_SEPARATOR;
	fileName += FName;

	if (FExt != TEXT("log") && FExt != TEXT("txt") && FExt != TEXT("html") && FExt != TEXT("htm"))
		FExt = TEXT("log");

	LogFileName = fileName + TEXT(".") + FExt;
	// to prevent clashing on diffirent extentions but same basename
	TempFileName = LogFileName + TEXT(".tmp");

	debugf(TEXT("Opening user log %s"),*LogFileName);

	// remove unwanted tempfile
	if (GFileManager->FileSize(*TempFileName) > -1)
		GFileManager->Delete(*TempFileName);
	// bring back old file
	if (GFileManager->FileSize(*LogFileName) > -1)
	{
		if (bOverwrite) GFileManager->Delete(*LogFileName);
		else GFileManager->Move(*TempFileName, *LogFileName);
	}

	LogAr = (PTRINT) GFileManager->CreateFileWriter( *TempFileName, FILEWRITE_EvenIfReadOnly + FILEWRITE_Append );
	if (!LogAr)
		debugf(TEXT("Failed to open user log %s"),*LogFileName);
}

void AFileLog::execCloseLog( FFrame& Stack, RESULT_DECL )
{
	FGuardExec Guard(TEXT("AFileLog::execCloseLog"), Stack);
	P_FINISH;

	FinishLog();
}


void AFileLog::execLogf( FFrame& Stack, RESULT_DECL )
{
	FGuardExec Guard(TEXT("AFileLog::execLogf"), Stack);
	P_GET_STR(Data);
	P_FINISH;

	if (!LogAr)
		return;

	FString LogString = Data + TEXT("\r\n");
	if( !SandboxMayWrite(LogString.Len()) )
		return;

	TArray<ANSICHAR> AnsiStr( LogString.Len() );
	for( INT i=0; i<LogString.Len(); i++ )
		AnsiStr(i) = ToAnsi((*LogString)[i] );

	((FArchive*)LogAr)->Serialize( AnsiStr.GetTypedData(), AnsiStr.Num() );
}

void AFileLog::FinishLog()
{
	guard(AFileLog::FinishLog);
	if( LogAr )
	{
		delete (FArchive*)LogAr;
		// move temp file
		GFileManager->Move(*LogFileName, *TempFileName);
	}
	LogAr = 0;

	unguard;
}

void AFileLog::Destroy()
{
	guard(AFileLog::Destroy);
	FinishLog();
	Super::Destroy();
	unguard;
}

