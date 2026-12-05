/*=============================================================================
	AGameStats.cpp: Unreal Tournament 2003 Stats control
	Copyright 1997-2002 Epic Games, Inc. All Rights Reserved.

	Revision history:
		* Created by Joe Wilcox
=============================================================================*/

#include "EnginePrivate.h"
#include "UnNet.h"

IMPLEMENT_CLASS(AGameStats);

// Retail packages call these two on actors of other classes. They use nothing a GameStats adds.
static BYTE MapFileNameForActors = GRegisterNative( INDEX_NONE, (Native)&AGameStats::execGetMapFileName, &AActor::StaticClass );
static BYTE StatsIdentifierForActors = GRegisterNative( INDEX_NONE, (Native)&AGameStats::execGetStatsIdentifier, &AActor::StaticClass );

void AGameStats::execGetMapFileName( FFrame& Stack, RESULT_DECL )
{
	FGuardExec Guard(TEXT("AGameStats::execGetMapFileName"), Stack);
	P_FINISH;

	*(FString*)Result = XLevel->URL.Map;
}

void AGameStats::execGetStatsIdentifier( FFrame& Stack, RESULT_DECL )
{
	FGuardExec Guard(TEXT("AGameStats::GetStatsIdentifier"), Stack);
	P_GET_OBJECT( AController, Controller );
	P_FINISH;
  
	APlayerController* P;
	if( (P=Cast<APlayerController>(Controller))!=NULL )
	{
		// remote player
		UNetConnection* Conn;
		if( (Conn=Cast<UNetConnection>(P->Player))!=NULL )
		{
			*(FString*)Result = FString::Printf(TEXT("%s\t%s\t%s"), *Conn->CDKeyHash, *Conn->EncStatsUsername, *Conn->EncStatsPassword );
			return;
		}

		// local player on listen server
		if( Cast<UViewport>(P->Player)!=NULL )
		{
			// A server's script would send the player's stats login away.
			if( GSandboxDepth )
				*(FString*)Result = FString::Printf(TEXT("%s\t\t"), *GetCDKeyHash() );
			else
				*(FString*)Result = FString::Printf(TEXT("%s\t%s\t%s"), *GetCDKeyHash(), *P->StatsUsername, *EncryptWithCDKeyHash( *P->StatsPassword, TEXT("STATS") ) );
			return;
		}
	}

	*(FString*)Result = TEXT("\t\t");
}

