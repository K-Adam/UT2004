#include "EnginePrivate.h"
#include "UnNet.h"

template<class T> static T* FirstParm( UFunction* Function, BYTE* Parms )
{
	TFieldIterator<UProperty> First( Function );
	return First && Cast<T>(*First) && First->Offset==0 ? (T*)*First : NULL;
}

// Retail rate limits these per player at best, or shares one chat budget among all players. Each costs the
// calling connection this much, a cost of zero the length of the message.
struct FCallCost
{
	const TCHAR* Name;
	FLOAT Cost;
};
static const FCallCost CallCosts[] =
{
	{ TEXT("ServerSay"), 0.f },
	{ TEXT("ServerTeamSay"), 0.f },
	{ TEXT("ChangeName"), 50.f },
	{ TEXT("ServerChangeTeam"), 50.f },
	{ TEXT("SendMapVote"), 50.f },
	{ TEXT("SendKickVote"), 50.f },
	{ TEXT("BecomeSpectator"), 50.f },
	{ TEXT("BecomeActivePlayer"), 50.f },
	{ TEXT("ServerSpectate"), 50.f },
	{ TEXT("ServerChatRestriction"), 10.f },
	{ TEXT("ServerRequestBanInfo"), 100.f },
	{ TEXT("ServerRequestRules"), 10.f },
	{ TEXT("ServerMutate"), 10.f },
};
#define CALL_BUDGET_MAX		400.f
#define CALL_BUDGET_RATE	70.f

static UBOOL CallAffordable( UNetConnection* Connection, UFunction* Function, BYTE* Parms )
{
	static FName Names[ARRAY_COUNT(CallCosts)];
	if( Names[0]==NAME_None )
		for( INT i=0; i<ARRAY_COUNT(CallCosts); i++ )
			Names[i] = FName( CallCosts[i].Name );

	for( INT i=0; i<ARRAY_COUNT(CallCosts); i++ )
	{
		if( Function->GetFName()!=Names[i] )
			continue;
		FLOAT Cost = CallCosts[i].Cost;
		if( Cost==0.f )
		{
			UStrProperty* Msg = FirstParm<UStrProperty>( Function, Parms );
			Cost = Max( Msg ? (FLOAT)((FString*)Parms)->Len() : 0.f, 16.f );
		}
		DOUBLE Now = Connection->Driver->Time;
		Connection->CallBudget = Min<FLOAT>( CALL_BUDGET_MAX, Connection->CallBudget + (Now-Connection->CallBudgetTime)*CALL_BUDGET_RATE );
		Connection->CallBudgetTime = Now;
		if( Connection->CallBudget<Cost )
			return 0;
		Connection->CallBudget -= Cost;
		return 1;
	}
	return 1;
}

// Calls a retail client only makes in a state the server can check, and calls whose arguments only a modified
// client gets wrong.
static UBOOL CallAllowed( AActor* Actor, UFunction* Function, BYTE* Parms )
{
	static FName NAME_ServerClearPowerLinks( TEXT("ServerClearPowerLinks") );
	static FName NAME_BecomeActivePlayer( TEXT("BecomeActivePlayer") );
	static FName NAME_BecomeSpectator( TEXT("BecomeSpectator") );
	static FName NAME_ServerSpectate( TEXT("ServerSpectate") );
	static FName NAME_ServerViewNextPlayer( TEXT("ServerViewNextPlayer") );
	static FName NAME_SendVoiceMessage( TEXT("SendVoiceMessage") );
	static FName NAME_ServerGetWeaponStats( TEXT("ServerGetWeaponStats") );
	static FName NAME_ServerUpdateStats( TEXT("ServerUpdateStats") );
	static FName NAME_ServerUpdateStatArrays( TEXT("ServerUpdateStatArrays") );
	static FName NAME_ServerGetNextWeaponStats( TEXT("ServerGetNextWeaponStats") );
	static FName NAME_ServerGetNextVehicleStats( TEXT("ServerGetNextVehicleStats") );

	FName Name = Function->GetFName();
	APlayerController* PC = Cast<APlayerController>( Actor );
	APlayerReplicationInfo* PRI = PC ? PC->PlayerReplicationInfo : NULL;

	// It loops until every link is gone, but only removes links for an admin.
	if( Name==NAME_ServerClearPowerLinks )
	{
		APlayerReplicationInfo* Self = Cast<APlayerReplicationInfo>( Actor );
		return Self && Self->bAdmin;
	}
	// Both move a player between the player and spectator counts without checking which one it is in.
	if( Name==NAME_BecomeActivePlayer )
		return PRI && PRI->bOnlySpectator;
	if( Name==NAME_BecomeSpectator )
		return PRI && !PRI->bOnlySpectator;
	if( Name==NAME_ServerSpectate )
		return PRI && (PRI->bOnlySpectator || PRI->bOutOfLives);
	// The view target decides what the server sends, a player in the game would see what an enemy sees.
	if( Name==NAME_ServerViewNextPlayer )
		return PC && !PC->Pawn;
	// The sender is whoever the client names.
	if( Name==NAME_SendVoiceMessage )
	{
		if( !PRI || !FirstParm<UObjectProperty>( Function, Parms ) )
			return 0;
		*(APlayerReplicationInfo**)Parms = PRI;
		return 1;
	}
	// A debug call that logs every time.
	if( Name==NAME_ServerGetWeaponStats )
		return 0;
	// Each line of these warns when given None.
	if( Name==NAME_ServerUpdateStats || Name==NAME_ServerUpdateStatArrays || Name==NAME_ServerGetNextWeaponStats || Name==NAME_ServerGetNextVehicleStats )
		return FirstParm<UObjectProperty>( Function, Parms ) && *(UObject**)Parms;
	return 1;
}

// ServerAcknowledgePossession and ServerShortTimeout both reset the speed check, which only a newly possessed pawn or
// the first timeout may do. AcknowledgedPawn can't tell, a client sets it to anything first.
void ProcessClientCall( UNetConnection* Connection, AActor* Actor, UFunction* Function, BYTE* Parms )
{
	guard(ProcessClientCall);

	static FName NAME_ServerAcknowledgePossession( TEXT("ServerAcknowledgePossession") );
	static FName NAME_ServerShortTimeout( TEXT("ServerShortTimeout") );

	if( !CallAllowed( Actor, Function, Parms ) || !CallAffordable( Connection, Function, Parms ) )
		return;

	APlayerController* PC = Cast<APlayerController>( Actor );
	UBOOL KeepMargin = 0;
	if( PC && Function->GetFName()==NAME_ServerAcknowledgePossession )
	{
		APawn* P = *(APawn**)Parms;
		KeepMargin = !P || P!=PC->Pawn || P==Connection->MarginPawn;
		if( !KeepMargin )
			Connection->MarginPawn = P;
	}
	else if( PC && Function->GetFName()==NAME_ServerShortTimeout )
		KeepMargin = PC->bShortConnectTimeOut;

	FLOAT TimeMargin = PC ? PC->TimeMargin : 0.f, MaxTimeMargin = PC ? PC->MaxTimeMargin : 0.f;
	Actor->ProcessEvent( Function, Parms );
	if( KeepMargin )
	{
		PC->TimeMargin = TimeMargin;
		PC->MaxTimeMargin = MaxTimeMargin;
	}

	unguard;
}

// The address is for admins, the chat manager only needs the hash.
void FilterRemoteCall( APlayerController* Receiver, UFunction* Function, BYTE* Parms )
{
	guard(FilterRemoteCall);

	static FName NAME_ClientReceiveBan( TEXT("ClientReceiveBan") );

	if( Function->GetFName()!=NAME_ClientReceiveBan )
		return;
	TFieldIterator<UProperty> First( Function );
	if( !First || !Cast<UStrProperty>(*First) || First->Offset!=0 )
		return;
	if( Receiver && Receiver->PlayerReplicationInfo && Receiver->PlayerReplicationInfo->bAdmin )
		return;

	FString& Info = *(FString*)Parms;
	const TCHAR Separator[] = { 27, 0 };
	INT Last = Info.InStr( Separator, 1 );
	if( Last!=INDEX_NONE && Last!=Info.InStr( Separator ) )
		Info = Info.Left( Last+1 ) + TEXT("0");

	unguard;
}
