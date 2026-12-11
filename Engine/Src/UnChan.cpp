/*=============================================================================
	UnChan.cpp: Unreal datachannel implementation.
	Copyright 1997-2003 Epic Games, Inc. All Rights Reserved.

	Revision history:
		* Created by Tim Sweeney
=============================================================================*/

#include "EnginePrivate.h"
#include "UnNet.h"

// Out of order bunches a client may have waiting across all its channels. A real client has a few.
#define MAX_QUEUED_IN_BUNCHES 1024

static inline void SerializeCompVector( FArchive& Ar, FVector& V )
{
	INT X(appRound(V.X)), Y(appRound(V.Y)), Z(appRound(V.Z));
	DWORD Bits = Clamp<DWORD>( appCeilLogTwo(1+Max(Max(Abs(X),Abs(Y)),Abs(Z))), 1, 20 )-1;
	Ar.SerializeInt( Bits, 20 );
	INT   Bias = 1<<(Bits+1);
	DWORD Max  = 1<<(Bits+2);
	DWORD DX(X+Bias), DY(Y+Bias), DZ(Z+Bias);
	Ar.SerializeInt( DX, Max );
	Ar.SerializeInt( DY, Max );
	Ar.SerializeInt( DZ, Max );
	if( Ar.IsLoading() )
		V = FVector((INT)DX-Bias,(INT)DY-Bias,(INT)DZ-Bias);
}

static inline void SerializeCompRotator( FArchive& Ar, FRotator& R )
{
	BYTE Pitch(R.Pitch>>8), Yaw(R.Yaw>>8), Roll(R.Roll>>8), B;
	B = (Pitch!=0);
	Ar.SerializeBits( &B, 1 );
	if( B )
		Ar << Pitch;
	else
		Pitch = 0;
	B = (Yaw!=0);
	Ar.SerializeBits( &B, 1 );
	if( B )
		Ar << Yaw;
	else
		Yaw = 0;
	B = (Roll!=0);
	Ar.SerializeBits( &B, 1 );
	if( B )
		Ar << Roll;
	else
		Roll = 0;
	if( Ar.IsLoading() )
		R = FRotator(Pitch<<8,Yaw<<8,Roll<<8);
}

// passing NULL for UActorChannel will skip recent property update
static inline void SerializeCompressedInitial( FArchive& Bunch, FVector& Location, FRotator& Rotation, UBOOL bSerializeRotation, UActorChannel* Ch )
{
	guardSlow(SerializeCompressedInitial);

    // read/write compressed location
    SerializeCompVector( Bunch, Location );
    if( Ch && Ch->Recent.Num() )
        ((AActor*)Ch->Recent.GetTypedData())->Location = Location;

    // optionally read/write compressed rotation
    if( bSerializeRotation )
    {
        SerializeCompRotator( Bunch, Rotation );
	    if( Ch && Ch->Recent.Num() )
            ((AActor*)Ch->Recent.GetTypedData())->Rotation = Rotation;
    }
	unguardSlow;
}

/*-----------------------------------------------------------------------------
	UChannel implementation.
-----------------------------------------------------------------------------*/

//
// Initialize the base channel.
//
UChannel::UChannel()
{}
void UChannel::Init( UNetConnection* InConnection, INT InChIndex, INT InOpenedLocally )
{
	guard(UChannel::Init);
	Connection		= InConnection;
	ChIndex			= InChIndex;
	OpenedLocally	= InOpenedLocally;
	OpenPacketId	= INDEX_NONE;
	NegotiatedVer	= InConnection->NegotiatedVer;
	unguard;
}

//
// Route the UObject::Destroy.
//
INT UChannel::RouteDestroy()
{
	guard(UChannel::RouteDestroy);
	if( Connection && (Connection->GetFlags() & RF_Unreachable) )
	{
		ClearFlags( RF_Destroyed );
		if( Connection->ConditionalDestroy() )
			return 1;
		SetFlags( RF_Destroyed );
	}
	return 0;
	unguard;
}

//
// Set the closing flag.
//
void UChannel::SetClosingFlag()
{
	guard(UChannel::SetClosingFlag);
	Closing = 1;
	unguard;
}

//
// Close the base channel.
//
void UChannel::Close()
{
	guard(UChannel::Close);
	check(Connection->Channels[ChIndex]==this);
	if
	(	!Closing
	&&	(Connection->State==USOCK_Open || Connection->State==USOCK_Pending) )
	{
		// Send a close notify, and wait for ack.
		FOutBunch CloseBunch( this, 1 );
		check(!CloseBunch.IsError());
		check(CloseBunch.bClose);
		CloseBunch.bReliable = 1;
		SendBunch( &CloseBunch, 0 );
	}
	unguard;
}

//
// Base channel destructor.
//
void UChannel::Destroy()
{
	guard(UChannel::Destroy);
	check(Connection);
	check(Connection->Channels[ChIndex]==this);

	// remember sequence number of first non-acked outgoing reliable bunch for this slot
	if ( OutRec )
	{
		Connection->PendingOutRec[ChIndex] = OutRec->ChSequence;
	}

	// Free any pending incoming and outgoing bunches.
	for( FOutBunch* Out=OutRec, *NextOut; Out; Out=NextOut )
		{NextOut = Out->Next; delete Out;}
	for( FInBunch* In=InRec, *NextIn; In; In=NextIn )
		{NextIn = In->Next; delete In;}

	// Remove from connection's channel table.
	verify(Connection->OpenChannels.RemoveItem(this)==1);
	Connection->Channels[ChIndex] = NULL;
	Connection                    = NULL;

	Super::Destroy();
	unguard;
}

//
// Handle an acknowledgement on this channel.
//
void UChannel::ReceivedAcks()
{
	guard(UChannel::ReceivedAcks);
	check(Connection->Channels[ChIndex]==this);


	// Release all acknowledged outgoing queued bunches.
	UBOOL DoClose = 0;
	while( OutRec && OutRec->ReceivedAck )
	{
		DoClose |= OutRec->bClose;
		FOutBunch* Release = OutRec;
		OutRec = OutRec->Next;
		delete Release;
		NumOutRec--;
	}

	// If a close has been acknowledged in sequence, we're done.
	if( DoClose || (OpenTemporary && OpenAcked) )
	{
		check(!OutRec);
		delete this;
	}

	unguard;
}

//
// Return the maximum amount of data that can be sent in this bunch without overflow.
//
INT UChannel::MaxSendBytes()
{
	guard(UChannel::MaxSendBytes);
	INT ResultBits
	=	Connection->MaxPacket*8
	-	(Connection->Out.GetNumBits() ? 0 : MAX_PACKET_HEADER_BITS)
	-	Connection->Out.GetNumBits()
	-	MAX_PACKET_TRAILER_BITS
	-	MAX_BUNCH_HEADER_BITS;
	return Max( 0, ResultBits/8 );
	unguard;
}

//
// Handle time passing on this channel.
//
void UChannel::Tick()
{
	guard(UChannel::Tick);
	checkSlow(Connection->Channels[ChIndex]==this);
	if( ChIndex==0 && !OpenAcked )
	{
		INT Count = 0;
		for( FOutBunch* Out=OutRec; Out; Out=Out->Next )
			if( !Out->ReceivedAck )
				Count++;
		if ( Count > 8 )
			return;
		// Resend any pending packets if we didn't get the appropriate acks.
		for( FOutBunch* Out=OutRec; Out; Out=Out->Next )
		{
			if( !Out->ReceivedAck )
			{
				FLOAT Wait = Connection->Driver->Time-Out->Time;
				checkSlow(Wait>=0.f);
				if( Wait>1.f )
				{
					debugfSlow( NAME_DevNetTraffic, TEXT("Channel %i ack timeout; resending %i..."), ChIndex, Out->ChSequence );
					check(Out->bReliable);
					Connection->SendRawBunch( *Out, 0 );
				}
			}
		}
	}
	unguard;
}

//
// Make sure the incoming buffer is in sequence and there are no duplicates.
//
void UChannel::AssertInSequenced()
{
	guard(UChannel::AssertInSequenced);

	// Verify that buffer is in order with no duplicates.
	for( FInBunch* In=InRec; In && In->Next; In=In->Next )
		check(In->Next->ChSequence>In->ChSequence);

	unguard;
}

//
// Process a properly-sequenced bunch.
//
UBOOL UChannel::ReceivedSequencedBunch( FInBunch& Bunch )
{
	guard(UChannel::ReceivedSequencedBunch);

	// Note this bunch's retirement.
	if( Bunch.bReliable )
		Connection->InReliable[ChIndex] = Bunch.ChSequence;

	// Handle a regular bunch.

	if( !Closing )
		ReceivedBunch( Bunch );

	// We have fully received the bunch, so process it.
	if( Bunch.bClose )
	{
		// Handle a close-notify.
		if( InRec )
			appErrorfSlow( TEXT("Close Anomaly %i / %i"), Bunch.ChSequence, InRec->ChSequence );
		debugf( NAME_DevNetTraffic, TEXT("      Channel %i got close-notify"), ChIndex );
		delete this;
		return 1;
	}
	return 0;
	unguard;
}

//
// Process a raw, possibly out-of-sequence bunch: either queue it or dispatch it.
// The bunch is sure not to be discarded.
//
void UChannel::ReceivedRawBunch( FInBunch& Bunch )
{
	guard(UChannel::ReceivedRawBunch);
	check(Connection->Channels[ChIndex]==this);
	if
	(	Bunch.bReliable
	&&	Bunch.ChSequence!=Connection->InReliable[ChIndex]+1 )
	{
		// If this bunch has a dependency on a previous unreceived bunch, buffer it.
		guard(QueueIt);
		checkSlow(!Bunch.bOpen);

		// Verify that UConnection::ReceivedPacket has passed us a valid bunch.
		check(Bunch.ChSequence>Connection->InReliable[ChIndex]);

		// Find the place for this item, sorted in sequence.
		debugfSlow( NAME_DevNetTraffic, TEXT("      Queuing bunch with unreceived dependency") );
		FInBunch** InPtr;
		for( InPtr=&InRec; *InPtr; InPtr=&(*InPtr)->Next )
		{
			if( Bunch.ChSequence==(*InPtr)->ChSequence )
			{
				// Already queued.
				return;
			}
			else if( Bunch.ChSequence<(*InPtr)->ChSequence )
			{
				// Stick before this one.
				break;
			}
		}
		if( NumInRec>=RELIABLE_BUFFER )
		{
			Connection->State = USOCK_Closed;
			return;
		}
		// The limit above is per channel, and a client can hold back one bunch on each of hundreds of actor channels.
		if( !Connection->Driver->ServerConnection )
		{
			INT Queued = 0;
			for( INT i=0; i<Connection->OpenChannels.Num(); i++ )
				Queued += Connection->OpenChannels(i)->NumInRec;
			if( Queued>=MAX_QUEUED_IN_BUNCHES )
			{
				Connection->State = USOCK_Closed;
				return;
			}
		}
		FInBunch* New = new(TEXT("FInBunch"))FInBunch(Bunch);
		New->Next     = *InPtr;
		*InPtr        = New;
		NumInRec++;
		checkSlow(NumInRec<=RELIABLE_BUFFER);
		unguard;
	}
	else
	{
		// Receive it in sequence.
		guard(Direct);
		UBOOL Deleted = ReceivedSequencedBunch( Bunch );
		if( Deleted )
			return;
		unguard;

		// Dispatch any waiting bunches.
		guard(ReleaseQueued);
		while( InRec && Connection->State!=USOCK_Closed )
		{
			if( InRec->ChSequence!=Connection->InReliable[ChIndex]+1 )
				break;
			debugfSlow( NAME_DevNetTraffic, TEXT("      Unleashing queued bunch") );
			FInBunch* Release = InRec;
			InRec = InRec->Next;
			NumInRec--;
			UBOOL Deleted = ReceivedSequencedBunch( *Release );
			delete Release;
			if( Deleted )
				return;
		}
		unguard;
	}
	unguard;
}

//
// Send a bunch if it's not overflowed, and queue it if it's reliable.
//
INT UChannel::SendBunch( FOutBunch* Bunch, UBOOL Merge )
{
	guard(UChannel::SendBunch);
	check(!Closing);
	check(Connection->Channels[ChIndex]==this);

	// A peer that stops acking fills the reliable buffer and overflows the next bunch.
	if( Bunch->IsError() )
	{
		debugf( NAME_DevNet, TEXT("Bunch overflowed on channel %i, closing connection %s"), ChIndex, *Connection->LowLevelGetRemoteAddress() );
		Connection->State = USOCK_Closed;
		return INDEX_NONE;
	}

	// Set bunch flags.
	if( OpenPacketId==INDEX_NONE && OpenedLocally )
	{
		Bunch->bOpen = 1;
		OpenTemporary = !Bunch->bReliable;
	}

	// If channel was opened temporarily, we are never allowed to send reliable packets on it.
	if( OpenTemporary )
		check(!Bunch->bReliable);

	// Contemplate merging.
	FOutBunch* OutBunch = NULL;
	if
	(	Merge
	&&	Connection->LastOut.ChIndex==Bunch->ChIndex
	&&	Connection->AllowMerge
	&&	Connection->LastEnd.GetNumBits()
	&&	Connection->LastEnd.GetNumBits()==Connection->Out.GetNumBits()
	&&	Connection->Out.GetNumBytes()+Bunch->GetNumBytes()+(MAX_BUNCH_HEADER_BITS+MAX_PACKET_TRAILER_BITS+7)/8<=Connection->MaxPacket )
	{
		// Merge.
		check(!Connection->LastOut.IsError());
		Connection->LastOut.SerializeBits( Bunch->GetData(), Bunch->GetNumBits() );
		Connection->LastOut.bReliable |= Bunch->bReliable;
		Connection->LastOut.bOpen     |= Bunch->bOpen;
		Connection->LastOut.bClose    |= Bunch->bClose;
		OutBunch                       = Connection->LastOutBunch;
		Bunch                          = &Connection->LastOut;
		check(!Bunch->IsError());
		Connection->LastStart.Pop( Connection->Out );
		Connection->OutBunAcc--;
	}
	else Merge=0;

	// Find outgoing bunch index.
	if( Bunch->bReliable )
	{
		// Find spot, which was guaranteed available by FOutBunch constructor.
		if( OutBunch==NULL )
		{
			check(NumOutRec<RELIABLE_BUFFER-1+Bunch->bClose);
			Bunch->Next	= NULL;
			Bunch->ChSequence = ++Connection->OutReliable[ChIndex];
			NumOutRec++;
			OutBunch = new(TEXT("FOutBunch"))FOutBunch(*Bunch);
			FOutBunch** OutLink;
			for( OutLink=&OutRec; *OutLink; OutLink=&(*OutLink)->Next );
			*OutLink = OutBunch;
		}
		else
		{
			Bunch->Next = OutBunch->Next;
			*OutBunch = *Bunch;
		}
		Connection->LastOutBunch = OutBunch;
	}
	else
	{
		OutBunch = Bunch;
		Connection->LastOutBunch = NULL;//warning: Complex code, don't mess with this!
	}

	// Send the raw bunch.
	OutBunch->ReceivedAck = 0;
	INT PacketId = Connection->SendRawBunch( *OutBunch, 1 );
	if( OpenPacketId==INDEX_NONE && OpenedLocally )
		OpenPacketId = PacketId;
	if( OutBunch->bClose )
		SetClosingFlag();

	// Update channel sequence count.
	Connection->LastOut = *OutBunch;
	Connection->LastEnd	= FBitWriterMark(Connection->Out);

	return PacketId;
	unguard;
}

//
// Describe the channel.
//
FString UChannel::Describe()
{
	guard(UChannel::Describe);
	return FString(TEXT("State=")) + (Closing ? TEXT("closing") : TEXT("open") );
	unguard;
}

//
// Return whether this channel is ready for sending.
//
INT UChannel::IsNetReady( UBOOL Saturate )
{
	guard(UChannel::IsNetReady);

	// If saturation allowed, ignore queued byte count.
	if( NumOutRec>=RELIABLE_BUFFER-1 )
		return 0;
	return Connection->IsNetReady( Saturate );

	unguard;
}

//
// Returns whether the specified channel type exists.
//
UBOOL UChannel::IsKnownChannelType( INT Type )
{
	guard(UChannel::IsKnownChannelType);
	return Type>=0 && Type<CHTYPE_MAX && ChannelClasses[Type];
	unguard;
}

//
// Negative acknowledgement processing.
//
void UChannel::ReceivedNak( INT NakPacketId )
{
	guard(UChannel::ReceivedNak);
	for( FOutBunch* Out=OutRec; Out; Out=Out->Next )
	{
		// Retransmit reliable bunches in the lost packet.
		if( Out->PacketId==NakPacketId && !Out->ReceivedAck )
		{
			check(Out->bReliable);
			debugfSlow( NAME_DevNetTraffic, TEXT("      Channel %i nak; resending %i..."), Out->ChIndex, Out->ChSequence );
			Connection->SendRawBunch( *Out, 0 );
		}
	}
	unguard;
}

// UChannel statics.
UClass* UChannel::ChannelClasses[CHTYPE_MAX]={0,0,0,0,0,0,0,0};
IMPLEMENT_CLASS(UChannel)

/*-----------------------------------------------------------------------------
	UControlChannel implementation.
-----------------------------------------------------------------------------*/

//
// Initialize the text channel.
//
UControlChannel::UControlChannel()
{}
void UControlChannel::Init( UNetConnection* InConnection, INT InChannelIndex, INT InOpenedLocally )
{
	guard(UControlChannel::UControlChannel);
	Super::Init( InConnection, InChannelIndex, InOpenedLocally );
	unguard;
}

//
// UControlChannel destructor. 
//
void UControlChannel::Destroy()
{
	guard(UControlChannel::Destroy);
	check(Connection);
	if( RouteDestroy() )
		return;
	check(Connection->Channels[ChIndex]==this);

	Super::Destroy();
	unguard;
}

//
// Handle an incoming bunch.
//
void UControlChannel::ReceivedBunch( FInBunch& Bunch )
{
	guard(UControlChannel::ReceivedBunch);
	check(!Closing);

	clockScope(GStats.DWORDStats(GEngineStats.STATS_Net_ControlTime));

	// A refused login closes the connection, what follows it in the bunch must not run.
	while( Connection->State!=USOCK_Closed )
	{
		FString Text;
		Bunch << Text;
		if( Bunch.IsError() )
			break;
		Connection->Driver->Notify->NotifyReceivedText( Connection, *Text );
	}
	unguard;
}

//
// Text channel FArchive interface.
//
void UControlChannel::Serialize( const TCHAR* Data, EName MsgType )
{
	guard(UControlChannel::Serialize);

	// Delivery is not guaranteed because NewBunch may fail.
	FOutBunch Bunch( this, 0 );
	Bunch.bReliable = 1;
	FString Text=Data;
	Bunch << Text;
	if( !Bunch.IsError() )
	{
		SendBunch( &Bunch, 1 );
	}
	else
	{
		debugf( NAME_DevNetTraffic, TEXT("Control channel bunch overflowed") );
		//!!should signal error somehow
	}
	unguard;
}

//
// Describe the text channel.
//
FString UControlChannel::Describe()
{
	guard(UControlChannel::Describe);
	return FString(TEXT("Text ")) + UChannel::Describe();
	unguard;
}

IMPLEMENT_CLASS(UControlChannel);

/*-----------------------------------------------------------------------------
	UActorChannel.
-----------------------------------------------------------------------------*/

//
// Initialize this actor channel.
//
UActorChannel::UActorChannel()
{}
void UActorChannel::Init( UNetConnection* InConnection, INT InChannelIndex, INT InOpenedLocally )
{
	guard(UActorChannel::UActorChannel);
	Super::Init( InConnection, InChannelIndex, InOpenedLocally );
	Level			= Connection->Driver->Notify->NotifyGetLevel();
	RelevantTime	= Connection->Driver->Time;
	LastUpdateTime	= Connection->Driver->Time - Connection->Driver->SpawnPrioritySeconds;
	LastFullUpdateTime = -1.f;
	ActorDirty = false;
	bActorMustStayDirty = false;
	bActorStillInitial = false;
	unguard;
}

//
// Set the closing flag.
//
void UActorChannel::SetClosingFlag()
{
	guard(UActorChannel::SetClosingFlag);
	if( Actor )
		Connection->ActorChannels.Remove( Actor );
	UChannel::SetClosingFlag();
	unguard;
}

//
// Close it.
//
void UActorChannel::Close()
{
	guard(UActorChannel::Close);
	UChannel::Close();
	Actor = NULL;
	unguard;
}

//
// Time passes...
//
void UActorChannel::Tick()
{
	guard(UActorChannel::Tick);
	UChannel::Tick();
	unguard;
}

//
// Actor channel destructor.
//
void UActorChannel::Destroy()
{
	guard(UActorChannel::Destroy);
	check(Connection);
	if( RouteDestroy() )
		return;
	check(Connection->Channels[ChIndex]==this);

	// Remove from hash and stuff.
	SetClosingFlag();

	// Destroy Recent properties.
	if( Recent.Num() )
	{
		check(ActorClass);
		UObject::ExitProperties( Recent.GetTypedData(), ActorClass );
	}

	// If we're the client, destroy this actor.
	guard(DestroyChannelActor);
	if( Connection->Driver->ServerConnection )
	{
		check(!Actor || Actor->IsValid());
		checkSlow(Level);
		checkSlow(Level->IsValid());
		checkSlow(Connection);
		checkSlow(Connection->IsValid());
		checkSlow(Connection->Driver);
		checkSlow(Connection->Driver->IsValid());
		if( Actor )
		{
			if( Actor->bTearOff )
			{
				Actor->Role = ROLE_Authority;
				Actor->RemoteRole = ROLE_None;
			}
			else if( !Actor->bNetTemporary )
				Actor->GetLevel()->DestroyActor( Actor, 1 );
		}
	}
	else if( Actor && !OpenAcked )
	{
		// Resend temporary actors if nak'd.
		Connection->SentTemporaries.RemoveItem( Actor );
	}
	unguard;

	Super::Destroy();
	unguard;
}

//
// Negative acknowledgements.
//
void UActorChannel::ReceivedNak( INT NakPacketId )
{
	guard(UActorChannel::ReceivedNak);
	UChannel::ReceivedNak(NakPacketId);
	if( ActorClass )
		for( INT i=Retirement.Num()-1; i>=0; i-- )
			if( Retirement(i).OutPacketId==NakPacketId && !Retirement(i).Reliable )
				Dirty.AddUniqueItem(i);
    ActorDirty = true; 
	unguard;
}

//
// Allocate replication tables for the actor channel.
//
void UActorChannel::SetChannelActor( AActor* InActor )
{
	guard(UActorChannel::SetChannelActor);
	check(!Closing);
	check(Actor==NULL);

	// Set stuff.
	Actor                      = InActor;
	ActorClass                 = Actor->GetClass();
	FClassNetCache* ClassCache = Connection->PackageMap->GetClassNetCache( ActorClass );

	if ( Connection->PendingOutRec[ChIndex] > 0 )
	{
		// send empty reliable bunches to synchronize both sides
		INT RealOutReliable = Connection->OutReliable[ChIndex];
		Connection->OutReliable[ChIndex] = Connection->PendingOutRec[ChIndex] - 1;
		while ( Connection->PendingOutRec[ChIndex] <= RealOutReliable )
		{
			FOutBunch Bunch( this, 0 );
			Bunch.bReliable = true;
			if( SendBunch( &Bunch, 0 )==INDEX_NONE )
				break;
			Connection->PendingOutRec[ChIndex]++;
		}

		Connection->OutReliable[ChIndex] = RealOutReliable;
		Connection->PendingOutRec[ChIndex] = 0;
	}


	// Add to map.
	Connection->ActorChannels.Set( Actor, this );

	// Allocate replication condition evaluation cache.
	RepEval.AddZeroed( ClassCache->GetRepConditionCount() );

	// Init recent properties.
	if( !InActor->bNetTemporary )
	{
		// Allocate recent property list.
		INT Size = ActorClass->Defaults.Num();
		Recent.Add( Size );
		UObject::InitProperties( Recent.GetTypedData(), Size, ActorClass, NULL, 0, NULL, NULL, 0 ); /* Last param - don't instance subobjects */

		// Init config properties, to force replicate them.
		for( UProperty* It=ActorClass->ConfigLink; It; It=It->ConfigLinkNext )
		{
			if( It->PropertyFlags & CPF_NeedCtorLink )
				It->DestroyValue( &Recent(It->Offset) );
            UBoolProperty* BoolProperty = FlagCast<UBoolProperty,CLASS_IsAUBoolProperty>(It);
			if( !BoolProperty )
				appMemzero( &Recent(It->Offset), It->GetSize() );
			else
				*(DWORD*)&Recent(It->Offset) &= ~BoolProperty->BitMask;
		}
	}

	// Allocate retirement list.
	Retirement.Empty( ActorClass->ClassReps.Num() );
	while( Retirement.Num()<ActorClass->ClassReps.Num() )
		new(Retirement)FPropertyRetirement;

	unguard;
}

//
// Handle receiving a bunch of data on this actor channel.
//
void UActorChannel::ReceivedBunch( FInBunch& Bunch )
{
	TGuard Guard(TEXT("UActorChannel::ReceivedBunch"), [&]{ return FString::Printf( TEXT("(Actor %s)"), Actor ? Actor->GetName() : TEXT("None") ); });
	check(!Closing);
	if ( Broken || bTornOff )
		return;

	// Initialize client if first time through.
	INT bJustSpawned = 0;
	FClassNetCache* ClassCache = NULL;
	if( Actor==NULL )
	{
		guard(InitialClientActor);
		if( !Bunch.bOpen )
		{
			debugf(NAME_DevNetTraffic, TEXT("New actor channel received non-open packet: %i/%i/%i"),Bunch.bOpen,Bunch.bClose,Bunch.bReliable);
			return;
		}

		// Read class.
		UObject* Object;
		Bunch << Object;
		AActor* InActor = Cast<AActor>( Object );
		if( InActor==NULL )
		{
			// Transient actor.
			UClass* ActorClass = Cast<UClass>( Object );
			if (!ActorClass || !ActorClass->IsChildOf(AActor::StaticClass()) || !Connection->PackageMap->GetClassNetCache(ActorClass))
			{
				// We are unsynchronized. Instead of crashing, let's try to recover.
				GWarn->Logf(TEXT("Received invalid actor class '%s'"), Object ? Object->GetName() : TEXT(""));
				Broken = 1;
				return;
			}
			check(ActorClass);
			check(ActorClass->IsChildOf(AActor::StaticClass()));

            FVector Location;
            FRotator Rotation(0,0,0);
            SerializeCompressedInitial( Bunch, Location, Rotation, ActorClass->GetDefaultActor()->bNetInitialRotation, NULL );

			InActor = Level->SpawnActor( ActorClass, NAME_None, Location, Rotation, NULL, 1, 1, NULL, NULL, 1 ); 
			if( !InActor )
			{
				// The server sent a class that can't be spawned, such as an abstract or static one.
				Broken = 1;
				return;
			}
			bJustSpawned = 1;
			if ( InActor->bDeleteMe )
				debugf(TEXT("Client received and deleted instantly %s"),InActor->GetName());
		}
		// A second channel for a dynamic actor would keep a stale pointer once the first one destroys it.
		if( !InActor->bStatic && !InActor->bNoDelete && Connection->ActorChannels.FindRef(InActor) )
		{
			GWarn->Logf( TEXT("Received second channel for actor '%s'"), InActor->GetName() );
			Broken = 1;
			return;
		}
		if( !Connection->PackageMap->GetClassNetCache(InActor->GetClass()) )
		{
			GWarn->Logf( TEXT("Received actor '%s' of an unmapped class"), InActor->GetName() );
			Broken = 1;
			return;
		}
		if( !FName::SafeSuppressed(NAME_DevNetTraffic) )
			debugf( NAME_DevNetTraffic, TEXT("      Spawn %s:"), InActor->GetFullName() );
		SetChannelActor( InActor );
		unguard;
	}
	else if( !FName::SafeSuppressed(NAME_DevNetTraffic) )
	{
		debugf( NAME_DevNetTraffic, TEXT("      Actor %s:"), Actor->GetFullName() );
	}
	ClassCache = Connection->PackageMap->GetClassNetCache(ActorClass);

	// Owned by connection's player?
	guard(SetNetMode);
	Actor->bNetOwner = 0;
	APlayerController* Top = Actor->GetTopPlayerController();
	UPlayer* Player = Top ? Top->Player : NULL;
	// Set quickie replication variables.
	if( Connection->Driver->ServerConnection )
	{
		// We are the client.
		if( Player && Player->IsA( UViewport::StaticClass() ) )
			Actor->bNetOwner = 1;
	}
	else
	{
		// We are the server.
		if( Player==Connection )
			Actor->bNetOwner = 1;
	}
	unguard;

	// Handle the data stream.
	guard(HandleStream);
	INT             RepIndex   = Bunch.ReadInt( ClassCache->GetMaxIndex() );
	FFieldNetCache* FieldCache = Bunch.IsError() ? NULL : ClassCache->GetFromIndex( RepIndex );
	while( FieldCache || bJustSpawned )
	{
		// Save current properties.
		UBOOL bHasFieldCache = (FieldCache != NULL);
		if ( bHasFieldCache && (Actor->Role != ROLE_Authority) )
			Actor->PreNetReceive();

		// Receive properties from the net.
		guard(Properties);
		UProperty* It;
		while( FieldCache && (It=FlagCast<UProperty,CLASS_IsAUProperty>(FieldCache->Field))!=NULL )
		{
			// Receive array index.
			BYTE Element=0;
			if( It->ArrayDim != 1 )
				Bunch << Element;
			if( Element>=It->ArrayDim )
			{
				Bunch.SetOverflowed();
				FieldCache = NULL;
				break;
			}

			// Pointer to destination.
			BYTE* DestActor  = (BYTE*)Actor;
			BYTE* DestRecent = Recent.Num() ? Recent.GetTypedData() : NULL;

			// Server, shouldn't receive properties.
			if( !Connection->Driver->ServerConnection )
			{
				guard(EvalPropertyCondition);
				debugfSlow( TEXT("Server received unwanted property value %s in %s"), It->GetName(), Actor->GetFullName() );
				DestActor  = NULL;
				DestRecent = NULL;
				unguard;
			}

			// Check property ordering.
			FPropertyRetirement& Retire = Retirement( It->RepIndex + Element );
			if( Bunch.PacketId>=Retire.InPacketId ) //!! problem with reliable pkts containing dynamic references, being retransmitted, and overriding newer versions. Want "OriginalPacketId" for retransmissions?
			{
				// Receive this new property.
				Retire.InPacketId = Bunch.PacketId;
			}
			else
			{
				// Skip this property, because it's out-of-date.
				debugfSlow( NAME_DevNetTraffic, TEXT("Received out-of-date %s"), It->GetName() );
				DestActor  = NULL;
				DestRecent = NULL;
			}

			// Receive property.
			guard(ReceiveProperty);
			FMemMark Mark(GMem);
			INT   Offset = It->Offset + Element*It->ElementSize;
			BYTE* Data   = DestActor ? (DestActor + Offset) : NewZeroed<BYTE>(GMem,It->GetSize());
			It->NetSerializeItem( Bunch, Connection->PackageMap, Data );
			if( DestRecent )
				It->CopySingleValue( DestRecent + Offset, Data );
			// A discarded value lives in GMem, sized for every element because DestroyValue walks them all, and its strings own heap memory.
			if( !DestActor && (It->PropertyFlags & CPF_NeedCtorLink) )
				It->DestroyValue( Data );
			Mark.Pop();
			unguard;

			// Successfully received it.
			debugf( NAME_DevNetTraffic, TEXT("         %s"), It->GetName() );

			// Get next.
			RepIndex   = Bunch.ReadInt( ClassCache->GetMaxIndex() );
			FieldCache = Bunch.IsError() ? NULL : ClassCache->GetFromIndex( RepIndex );
		}
		unguard;

		// Process important changed properties.
		if ( Actor->Role != ROLE_Authority )
		{
			if ( bHasFieldCache )
				Actor->PostNetReceive();
			if ( bJustSpawned )
			{
				bJustSpawned = 0;
				Actor->eventPostNetBeginPlay();
			}
		}

		// Handle function calls.
		if( FieldCache && FlagCast<UFunction,CLASS_IsAUFunction>(FieldCache->Field) )
		{
			guard(RemoteCall);
			FName Message = FieldCache->Field->GetFName();
			UFunction* Function = Actor->FindFunction( Message );

			// See if UnrealScript replication condition is met.
			UBOOL Ignore=0;
			// A function of a refused package is no longer found by name. Its arguments are still in the bunch.
			if( !Function )
			{
				Function = (UFunction*)FieldCache->Field;
				Ignore = 1;
			}
			else if( !Connection->Driver->ServerConnection )
			{
				// Checked on every call, because bNetOwner depends on the actor and the calling connection.
				guard(EvalRPCCondition);
				UFunction* Test;
				for( Test=Function; Test->GetSuperFunction(); Test=Test->GetSuperFunction() );
				Exchange(Actor->Role,Actor->RemoteRole);
				DWORD Val=0;
				FFrame( Actor, Test->GetOwnerClass(), Test->RepOffset, NULL ).Step( Actor, &Val );
				Exchange(Actor->Role,Actor->RemoteRole);
				if( !Val || !Actor->bNetOwner )
				{
					debugf( NAME_DevNetTraffic, TEXT("Received unwanted function %s in %s"), *Message, Actor->GetFullName() );
					Ignore = 1;
				}
				unguard;
			}
			debugf( NAME_DevNetTraffic, TEXT("      Received RPC: %s"), *Message );

			// Get the parameters.
			FMemMark Mark(GMem);
			BYTE* Parms = new(GMem,MEM_Zeroed,Function->ParmsSize)BYTE;
			for( TFieldFlagIterator<UProperty,CLASS_IsAUProperty> It(Function); It && (It->PropertyFlags & (CPF_Parm|CPF_ReturnParm))==CPF_Parm; ++It )
				if( Connection->PackageMap->ObjectToIndex(*It)!=INDEX_NONE )
					if( FlagCast<UBoolProperty,CLASS_IsAUBoolProperty>(*It) || Bunch.ReadBit() ) // sjs
						It->NetSerializeItem(Bunch,Connection->PackageMap,Parms+It->Offset);

			// Call the function.
			if( !Ignore )
			{
				// The bClientDemoNetFunc flag gets cleared in ProcessDemoRecFunction
				Actor->bClientDemoNetFunc = 1;
				if( Connection->Driver->ServerConnection )
				{
					// The server chose the call and its arguments.
					FSandboxScope Sandbox( 1 );
					Actor->ProcessEvent( Function, Parms );
				}
				else
					ProcessClientCall( Connection, Actor, Function, Parms );
			}

			// Destroy the parameters.
			//warning: highly dependent on UObject::ProcessEvent freeing of parms!
			{for( UProperty* Destruct=Function->ConstructorLink; Destruct; Destruct=Destruct->ConstructorLinkNext )
				if( Destruct->Offset < Function->ParmsSize )
					Destruct->DestroyValue( Parms + Destruct->Offset );}
			Mark.Pop();

			// Next.
			RepIndex   = Bunch.ReadInt( ClassCache->GetMaxIndex() );
			FieldCache = Bunch.IsError() ? NULL : ClassCache->GetFromIndex( RepIndex );
			if ( !Actor )
			{
				// actor was destroyed when replicated function was called
				return;
			}
			unguard;
		}
		else if( FieldCache )
		{
			appErrorfSlow( TEXT("Invalid replicated field %i in %s"), RepIndex, Actor->GetFullName() );
			return;
		}
	}
	unguard;

	// Tear off an actor on the client-side
	if ( Actor->bTearOff && (Actor->Level->NetMode == NM_Client) )
	{
		Actor->Role = ROLE_Authority;
		Actor->RemoteRole = ROLE_None;
		bTornOff = true;
		Connection->ActorChannels.Remove( Actor );
		Actor->eventTornOff();
		Actor = NULL;
		return;
	}

	// If this is the player's channel and the connection was pending, mark it open.
	if
	(	Connection->Driver
	&&	Connection == Connection->Driver->ServerConnection
	&&	Connection->State==USOCK_Pending
	&&	Actor->bNetOwner
	&&	Actor->GetAPlayerController() )
	{
		Connection->HandleClientPlayer( (APlayerController*)(Actor) ); 
	}
}

//
// Replicate this channel's actor differences.
//
void UActorChannel::ReplicateActor()
{
	{ TGuard Guard(TEXT("UActorChannel::ReplicateActor"), [&]{ return FString::Printf( TEXT("(Actor %s)"), Actor ? Actor->GetName() : TEXT("None") ); });
	checkSlow(Actor);
	checkSlow(!Closing);

	// Create an outgoing bunch, and skip this actor if the channel is saturated.
	FOutBunch Bunch( this, 0 );
	if( Bunch.IsError() )
		return;

	// Send initial stuff.
	guard(SetupInitial);
	if( OpenPacketId!=INDEX_NONE )
	{
		Actor->bNetInitial = 0;
		if( !SpawnAcked && OpenAcked )
		{
			// After receiving ack to the spawn, force refresh of all subsequent unreliable packets, which could
			// have been lost due to ordering problems. Note: We could avoid this by doing it in FActorChannel::ReceivedAck,
			// and avoid dirtying properties whose acks were received *after* the spawn-ack (tricky ordering issues though).
			SpawnAcked = 1;
			for( INT i=Retirement.Num()-1; i>=0; i-- )
				if( Retirement(i).OutPacketId!=INDEX_NONE && !Retirement(i).Reliable )
					Dirty.AddUniqueItem(i);
		}
	}
	else
	{
		Actor->bNetInitial = 1;
		Bunch.bClose    =  Actor->bNetTemporary;
		Bunch.bReliable = !Actor->bNetTemporary;
	}
	unguard;

	// Get class network info cache.
	FClassNetCache* ClassCache = Connection->PackageMap->GetClassNetCache(Actor->GetClass());
	check(ClassCache);

	// Owned by connection's player?
	Actor->bNetOwner = 0;
    APlayerController* Top = Actor->GetTopPlayerController();
	UPlayer* Player = Top ? Top->Player : NULL;
	UBOOL bRecordingDemo = Connection->Driver->IsDemoDriver();
	UBOOL bClientDemo = bRecordingDemo && Actor->Level->NetMode == NM_Client;

	// Set quickie replication variables.
	UBOOL bDemoOwner = 0;
	if( bRecordingDemo )
	{
		Actor->bNetOwner = 1;
		bDemoOwner = bClientDemo ? (Player && Cast<UViewport>(Player)!=NULL) : Actor->bDemoOwner;
	}
	else	
	{
		Actor->bNetOwner = Connection->Driver->ServerConnection ? Cast<UViewport>(Player)!=NULL : Player==Connection;
		bDemoOwner = 0;
	}
	Actor->bRepClientDemo = Actor->bNetOwner && Top && Top->bClientDemo; 

	// If initial, send init data.
	if( Actor->bNetInitial && OpenedLocally )
	{
		guard(SendInitialActorData);
		if( Actor->bStatic || Actor->bNoDelete )
		{
			// Persistent actor.
			Bunch << Actor;
		}
		else
		{
			// Transient actor.
            Bunch << ActorClass;
            SerializeCompressedInitial( Bunch, Actor->Location, Actor->Rotation, Actor->bNetInitialRotation, this );
		}
		unguard;
	}

	// Save out the actor's RemoteRole, and downgrade it if necessary.
	BYTE ActualRemoteRole=Actor->RemoteRole;
	if( Actor->RemoteRole==ROLE_AutonomousProxy && ((Actor->Instigator && !Actor->Instigator->bNetOwner && !Actor->bNetOwner) || (bRecordingDemo && !bDemoOwner)) )
		Actor->RemoteRole=ROLE_SimulatedProxy;

	Actor->bNetDirty = ActorDirty || Actor->bNetInitial || Actor->bDemoRecording;
	Actor->bNetInitial = Actor->bNetInitial || bActorStillInitial; // for replication purposes, bNetInitial stays true until all properties sent
	bActorMustStayDirty = false;
	bActorStillInitial = false;
	// Get memory for retirement list.
	FMemMark Mark(GMem);
	appMemzero( RepEval.GetTypedData(), RepEval.Num() );
	INT* Reps = New<INT>( GMem, Retirement.Num() ), *LastRep;
	UBOOL		FilledUp = 0;

	// Figure out which properties to replicate.
	guard(FigureOutWhatNeedsReplicating);
	BYTE*   CompareBin = Recent.Num() ? Recent.GetTypedData() : ActorClass->Defaults.GetTypedData();
	INT     iCount     = ClassCache->RepProperties.Num();
	LastRep            = Actor->GetOptimizedRepList( CompareBin, Retirement.GetTypedData(), Reps, Connection->PackageMap,this );
	if( Actor->bNetDirty )
	{
		if ( Actor->DelayScriptReplication(LastFullUpdateTime) )
			bActorMustStayDirty = true;
		else
		{
			for( INT iField=0; iField<iCount; iField++  )
			{
				FFieldNetCache* FieldCache = ClassCache->RepProperties(iField);
				UProperty* It = (UProperty*)(FieldCache->Field); 
				BYTE& Eval = RepEval(FieldCache->ConditionIndex);
				if( Eval!=2 )
				{
					UObjectProperty* Op = FlagCast<UObjectProperty,CLASS_IsAUObjectProperty>(It);
					for( INT Index=0; Index<It->ArrayDim; Index++ )
					{
						// Evaluate need to send the property.
						INT Offset = It->Offset + Index*It->ElementSize;
						BYTE* Src = (BYTE*)Actor + Offset;
						if( Op && !Connection->PackageMap->CanSerializeObject(*(UObject**)Src) )
						{
							bActorMustStayDirty = true;
							Src = NULL;
						}
						if( !It->Identical(CompareBin+Offset,Src) )
						{
							if( !(Eval & 2) )
							{
								DWORD Val=0;
								FFrame( Actor, It->RepOwner->GetOwnerClass(), It->RepOwner->RepOffset, NULL ).Step( Actor, &Val );
								Eval = Val | 2;
							}
							if( Eval & 1 )
								*LastRep++ = It->RepIndex+Index;
						}
					}
				}
			}
		}
	}
	check(!Bunch.IsError());
	unguard;

	// Add dirty properties to list.
	guard(AddDirtyProperties);
	for( INT i=Dirty.Num()-1; i>=0; i-- )
	{
		INT D=Dirty(i);
		INT* R;
		for( R=Reps; R<LastRep; R++ )
			if( *R==D )
				break;
		if( R==LastRep )
			*LastRep++=D;
	}
	unguard;

	TArray<INT>  StillDirty;

	// Replicate those properties.
	guard(ReplicateThem);
	for( INT* iPtr=Reps; iPtr<LastRep; iPtr++ )
	{
		// Get info.
		FRepRecord* Rep    = &ActorClass->ClassReps(*iPtr);
		UProperty*	It     = Rep->Property;
		INT         Index  = Rep->Index;
		INT         Offset = It->Offset + Index*It->ElementSize;

		// Figure out field to replicate.
		FFieldNetCache* FieldCache
		=	It->GetFName()==NAME_Role
		?	ClassCache->GetFromField(Connection->Driver->RemoteRoleProperty)
		:	It->GetFName()==NAME_RemoteRole
		?	ClassCache->GetFromField(Connection->Driver->RoleProperty)
		:	ClassCache->GetFromField(It);
		// Native replication can name a property newer than the generation the client has.
		if( !FieldCache )
			continue;

		// Send property name and optional array index.
		FBitWriterMark Mark( Bunch );
		Bunch.WriteInt( FieldCache->FieldNetIndex, ClassCache->GetMaxIndex() );
		if( It->ArrayDim != 1 )
		{
			BYTE Element = Index;
			Bunch << Element;
		}

		// Send property.
		UBOOL Mapped = It->NetSerializeItem( Bunch, Connection->PackageMap, (BYTE*)Actor + Offset );
		if( !Bunch.IsError() )
		{
			// Update recent value.
			if( Recent.Num() )
			{
				if( Mapped )
					It->CopySingleValue( &Recent(Offset), (BYTE*)Actor + Offset );
				else
					StillDirty.AddUniqueItem(*iPtr);
			}
			GStats.DWORDStats(GEngineStats.STATS_Net_NumReps)++;
		}
		else
		{
			// Stop the changes because we overflowed.
			Mark.Pop( Bunch );
			LastRep  = iPtr;
			FilledUp = 1;
			break;
		}
	}
	unguard;

	// If not empty, send and mark as updated.
	if( Bunch.GetNumBits() )
	{
		guard(DoSendBunch);
		INT PacketId = SendBunch( &Bunch, 1 );
		for( INT* Rep=Reps; Rep<LastRep; Rep++ )
		{
			Dirty.RemoveItem(*Rep);
			FPropertyRetirement& Retire = Retirement(*Rep);
			Retire.OutPacketId = PacketId;
			Retire.Reliable    = Bunch.bReliable;
		}
		if( Actor->bNetTemporary )
		{
			Connection->SentTemporaries.AddItem( Actor );
		}
		unguard;
	}
	for ( INT i=0; i<StillDirty.Num(); i++ )
		Dirty.AddUniqueItem(StillDirty(i));

	// If we evaluated everything, mark LastUpdateTime, even if nothing changed.
	if ( FilledUp )
	{
		debugfSlow(NAME_DevNetTraffic,TEXT("Filled packet up before finishing %s still initial %d"),Actor->GetName(),bActorStillInitial);
	}
	else
	{
		LastUpdateTime = Connection->Driver->Time;
	}

	bActorStillInitial = Actor->bNetInitial && (FilledUp || (!Actor->bNetTemporary && bActorMustStayDirty));
	ActorDirty = bActorMustStayDirty || FilledUp;

	// Reset temporary net info.
	Actor->bNetOwner  = 0;
	Actor->RemoteRole = ActualRemoteRole;
	Actor->bNetDirty = 0;

	Mark.Pop();
	};
}

//
// Describe the actor channel.
//
FString UActorChannel::Describe()
{
	guard(UActorChannel::Describe);
	if( Closing || !Actor )
		return FString(TEXT("Actor=None ")) + UChannel::Describe();
	else
		return FString::Printf(TEXT("Actor=%s (Role=%i RemoteRole=%i) "), Actor->GetFullName(), Actor->Role, Actor->RemoteRole) + UChannel::Describe();
	unguard;
}

IMPLEMENT_CLASS(UActorChannel);

/*-----------------------------------------------------------------------------
	UFileChannel implementation.
-----------------------------------------------------------------------------*/

UFileChannel::UFileChannel()
{
	Download = NULL;
}
void UFileChannel::Init( UNetConnection* InConnection, INT InChannelIndex, INT InOpenedLocally )
{
	guard(UFileChannel::UFileChannel);
	Super::Init( InConnection, InChannelIndex, InOpenedLocally );
	unguard;
}
void UFileChannel::ReceivedBunch( FInBunch& Bunch )
{
	guard(UFileChannel::ReceivedBunch);
	check(!Closing);
	if( OpenedLocally )
	{
		// Receiving a file sent from the other side.  If Bunch.GetNumBytes()==0, it means the server refused to send the file.
		if( Download )
			Download->ReceiveData( Bunch.GetData(), Bunch.GetNumBytes() );
	}
	else
	{
		if( !Connection->Driver->AllowDownloads )
		{
			// Refuse the download by sending a 0 bunch.
			debugf( NAME_DevNet, LocalizeError(TEXT("NetInvalid"),TEXT("Engine")) );
			FOutBunch Bunch( this, 1 );
			SendBunch( &Bunch, 0 );
			return;
		}
		if( SendFileAr )
		{
			FString Cmd;
			Bunch << Cmd;
			if( !Bunch.IsError() && Cmd==TEXT("SKIP") )
			{
				// User cancelled optional file download.
				// Remove it from the package map
				debugf( TEXT("User skipped download of '%s'"), SrcFilename );
				// Same rule as the control channel SKIP, and another SKIP may already have shifted the list.
				if( !Connection->Actor && PackageIndex<Connection->PackageMap->List.Num() && (Connection->PackageMap->List(PackageIndex).PackageFlags & PKG_ClientOptional) )
					Connection->PackageMap->List.Remove( PackageIndex );
				delete SendFileAr;
				SendFileAr = NULL;
				return;
			}
		}
		else
		{
			// Request to send a file.
			FGuid Guid;
			Bunch << Guid;
			if( !Bunch.IsError() )
			{
				for( INT i=0; i<Connection->PackageMap->List.Num(); i++ )
				{
					FPackageInfo& Info = Connection->PackageMap->List(i);
					if( Info.Guid==Guid && Info.URL!=TEXT("") )
					{
						if( Connection->Driver->MaxDownloadSize>0 &&
							GFileManager->FileSize(*Info.URL)>Connection->Driver->MaxDownloadSize )
							break;							
						appStrncpy( SrcFilename, *Info.URL, ARRAY_COUNT(SrcFilename) );
						if( Connection->Driver->Notify->NotifySendingFile( Connection, Guid ) )
						{
							check(Info.Linker);
							SendFileAr = GFileManager->CreateFileReader( SrcFilename );
							if( SendFileAr )
							{
								// Accepted! Now initiate file sending.
								debugf( NAME_DevNet, LocalizeProgress(TEXT("NetSend"),TEXT("Engine")), SrcFilename );
								PackageIndex = i;
								return;
							}
						}
					}
				}
			}
		}

		// Illegal request; refuse it by closing the channel.
		debugf( NAME_DevNet, LocalizeError(TEXT("NetInvalid"),TEXT("Engine")) );
		delete SendFileAr;
		SendFileAr = NULL;
		FOutBunch Bunch( this, 1 );
		SendBunch( &Bunch, 0 );
	}
	unguard;
}
void UFileChannel::Tick()
{
	guard(UFileChannel::Tick);
	UChannel::Tick();
	Connection->TimeSensitive = 1;
	INT Size;
	//TIM: IsNetReady(1) causes the client's bandwidth to be saturated. Good for clients, very bad
	// for bandwidth-limited servers. IsNetReady(0) caps the clients bandwidth.
	static UBOOL LanPlay = ParseParam(appCmdLine(),TEXT("lanplay"));
	while( !OpenedLocally && !Closing && SendFileAr && IsNetReady(LanPlay) && (Size=MaxSendBytes())!=0 )
	{
		// A SKIP from the client can remove PackageIndex from the map, so the size comes from the file.
		INT Remaining = SendFileAr->TotalSize()-SentData;
		FOutBunch Bunch( this, Size>=Remaining );
		Size = Min( Size, Remaining );
		BYTE* Buffer = (BYTE*)appAlloca( Size );
		SendFileAr->Serialize( Buffer, Size );
		if( SendFileAr->IsError() )
		{
			//!!
		}
		SentData += Size;
		Bunch.Serialize( Buffer, Size );
		Bunch.bReliable = 1;
		check(!Bunch.IsError());
		SendBunch( &Bunch, 0 );
		Connection->FlushNet();
		if( Bunch.bClose )
		{
			// Finished.
			delete SendFileAr;
			SendFileAr = NULL;
		}
	}
	unguard;
}
void UFileChannel::Destroy()
{
	guard(UFileChannel::~UFileChannel);
	check(Connection);
	if( RouteDestroy() )
		return;
	check(Connection->Channels[ChIndex]==this);

	// Close the file.
	if( SendFileAr )
	{
		delete SendFileAr;
		SendFileAr = NULL;
	}

	// Notify that the receive succeeded or failed.
	if( OpenedLocally && Download )
	{
		Download->DownloadDone();
		delete Download;
	}
	Super::Destroy();
	unguard;
}
FString UFileChannel::Describe()
{
	guard(UFileChannel::Describe);
	TArray<FPackageInfo>& List = Connection->PackageMap->List;
	return FString::Printf
	(
		TEXT("File='%s', %s=%i/%i "),
		OpenedLocally ? (Download?Download->TempFilename:TEXT("")): SrcFilename,
		OpenedLocally ? TEXT("Received") : TEXT("Sent"),
		OpenedLocally ? (Download?Download->Transfered:0): SentData,
		List.IsValidIndex(PackageIndex) ? List(PackageIndex).FileSize : 0
	) + UChannel::Describe();
	unguard;
}
IMPLEMENT_CLASS(UFileChannel)

/*-----------------------------------------------------------------------------
	UVoiceChannel implementation.
-----------------------------------------------------------------------------*/

FArchive &operator<<( FArchive& Ar, FVoiceInfo& V )
{
	INT TempVoiceCodec = V.VoiceCodec;
	Ar << TempVoiceCodec << V.PlayerID << V.PacketSize << V.ServerOptions << V.VoiceIndex;
	V.VoiceCodec = (EVoiceCodec) TempVoiceCodec;
	return Ar;
}

//
// UVoiceChannel::Init
//
void UVoiceChannel::Init( UNetConnection* InConnection, INT InChannelIndex, INT InOpenedLocally )
{
	guard(UVoiceChannel::UVoiceChannel);
	Super::Init( InConnection, InChannelIndex, InOpenedLocally );
	VoiceIndex = VOICEPACKET_Max;
	unguard;
}

// Opus frames are only exchanged between our builds: Seq, Flags, length, Opus bytes, then the Speex copy if Flags has 1.
static UBOOL ReadVoiceFrame( FInBunch& Bunch, FVoiceInfo* VoiceInfo )
{
	if( VoiceInfo->VoiceCodec != CODEC_OPUS )
	{
		Bunch.Serialize( VoiceInfo->PacketData, VoiceInfo->PacketSize );
		return !Bunch.IsError();
	}
	BYTE Flags = 0, OpusLen = 0;
	Bunch << VoiceInfo->Seq << Flags << OpusLen;
	if( Bunch.IsError() || !OpusLen || OpusLen>VoiceInfo->PacketSize )
		return 0;
	VoiceInfo->OpusLen = OpusLen;
	Bunch.Serialize( VoiceInfo->PacketData, OpusLen );
	VoiceInfo->HasLegacy = Flags & 1;
	if( VoiceInfo->HasLegacy )
		Bunch.Serialize( VoiceInfo->LegacyData, sizeof(VoiceInfo->LegacyData) );
	return !Bunch.IsError();
}

//
// SendVoicePacket.
//
void UVoiceChannel::SendVoicePacket( FVoiceInfo* VoiceInfo )
{
	guard(UVoiceChannel::SendVoicePacket);

	// Delivery is not guaranteed because NewBunch may fail.
	FOutBunch Bunch( this, 0 );
	Bunch.bReliable = 0;

	BYTE PacketType = VoiceInfo->VoiceIndex;

	Bunch << PacketType;
	if( VoiceInfo->VoiceCodec == CODEC_OPUS )
	{
		// The Speex copy only goes up to the server.
		BYTE Flags = VoiceInfo->HasLegacy && Connection->Driver->ServerConnection;
		BYTE OpusLen = VoiceInfo->OpusLen;
		Bunch << VoiceInfo->Seq << Flags << OpusLen;
		Bunch.Serialize( VoiceInfo->PacketData, OpusLen );
		if( Flags )
			Bunch.Serialize( VoiceInfo->LegacyData, sizeof(VoiceInfo->LegacyData) );
	}
	else
		Bunch.Serialize( VoiceInfo->PacketData, VoiceInfo->PacketSize );

	SendBunch( &Bunch, 1 );

	unguard;
}

//
// RecipientVoiceInfo.
//
FVoiceInfo* UVoiceChannel::RecipientVoiceInfo( FVoiceInfo* VoiceInfo, FVoiceInfo& Legacy ) const
{
	// Original clients crash on a codec they don't know, so they only ever see an Opus chatter's Speex copy.
	FVoiceInfo* Own = Connection->Driver->VoiceInfos[VoiceIndex];
	if( VoiceInfo->VoiceCodec!=CODEC_OPUS || (Own && Own->VoiceCodec==CODEC_OPUS) )
		return VoiceInfo;
	Legacy					= *VoiceInfo;
	Legacy.VoiceCodec		= CODEC_96WB;
	Legacy.PacketSize		= sizeof(Legacy.LegacyData);
	Legacy.ServerOptions	&= ~VOICE_SendLegacy;
	Legacy.PacketData		= VoiceInfo->HasLegacy ? VoiceInfo->LegacyData : NULL;
	return &Legacy;
}

//
//	UVoiceChannel::SendStatusPacket
//
void UVoiceChannel::SendStatusPacket( FVoiceInfo* InVoiceInfo, EVoicePacketType PacketType )
{
	guard(UVoiceChannel::SendStatusPacket);

	check( PacketType >= VOICE_MAX_CHATTERS );

	// Delivery is not guaranteed because NewBunch may fail.
	FOutBunch Bunch( this, 0 );
	Bunch.bReliable = 1;

	BYTE BytePacketType = PacketType;
	
	Bunch << BytePacketType;
	Bunch << *InVoiceInfo;

	SendBunch( &Bunch, 0 );	// Don't merge status packets so error handling code can safely skip the received bunch without major repercussions in cases of error.

	if( !Connection->Driver->ServerConnection )
	{
		// Server.

		if( PacketType == VOICEPACKET_Initialize )
		{
			check( Connection->VoiceChannel == NULL );
			Connection->VoiceChannel = this;
		}
		else
		if( PacketType == VOICEPACKET_AddChatter )
		{
			check( Connection->Driver->VoiceAckMap[InVoiceInfo->VoiceIndex][VoiceIndex] == USOCK_Closed );
			Connection->Driver->VoiceAckMap[InVoiceInfo->VoiceIndex][VoiceIndex] = USOCK_Pending;
		}
		else
		if( PacketType == VOICEPACKET_RemoveChatter )
		{
			check( Connection->Driver->VoiceAckMap[InVoiceInfo->VoiceIndex][VoiceIndex] != USOCK_Closed );
			Connection->Driver->VoiceAckMap[InVoiceInfo->VoiceIndex][VoiceIndex] = USOCK_Closed;
		}
	}

	unguard;
}

//
//	UVoiceChannel::ReceivedStatusPacket
//
void UVoiceChannel::ReceivedStatusPacket( FVoiceInfo* InVoiceInfo, EVoicePacketType PacketType )
{
	guard(UVoiceChannel::ReceivedStatusPacket);

	// The server sends Initialize, AddChatter and RemoveChatter, the client only AckChatter.
	UBOOL IsServer = Connection->Driver->ServerConnection == NULL;
	if( InVoiceInfo->VoiceIndex>=VOICE_MAX_CHATTERS || IsServer!=(PacketType==VOICEPACKET_AckChatter) )
		return;
	FVoiceInfo*& VoiceInfo = Connection->Driver->VoiceInfos[ InVoiceInfo->VoiceIndex ];
	if( PacketType == VOICEPACKET_Duplex )
	{
		// Client. Our server tells whether original clients listen and need the Speex copy.
		if( VoiceInfo && InVoiceInfo->VoiceIndex==VoiceIndex )
			VoiceInfo->ServerOptions = (VoiceInfo->ServerOptions & ~VOICE_SendLegacy) | (InVoiceInfo->ServerOptions & VOICE_SendLegacy);
		return;
	}
	if( !IsServer && PacketType!=VOICEPACKET_RemoveChatter )
	{
		// An Opus frame only needs to fit, so the size can change without breaking older builds of ours.
		EVoiceCodec Codec = InVoiceInfo->VoiceCodec;
		INT PacketSize = InVoiceInfo->PacketSize;
		UBOOL Valid = Codec==CODEC_OPUS
			? PacketSize>0 && PacketSize<=UAudioSubsystem::CodecPacketSize[CODEC_TO_INDEX(CODEC_OPUS)]
			: (Codec==CODEC_48NB || Codec==CODEC_96WB) && PacketSize==UAudioSubsystem::CodecPacketSize[CODEC_TO_INDEX(Codec)];
		if( VoiceInfo || !Valid )
			return;
	}

	if( PacketType == VOICEPACKET_Initialize )
	{
		// Client.
		if( Connection->VoiceChannel )
			return;
		VoiceIndex = InVoiceInfo->VoiceIndex;
		Connection->VoiceChannel = this;

		VoiceInfo = new FVoiceInfo;
	
		VoiceInfo->VoiceSound		= NULL;
		VoiceInfo->VoiceCodec		= InVoiceInfo->VoiceCodec;
		VoiceInfo->PlayerID			= InVoiceInfo->PlayerID;
		VoiceInfo->PacketSize		= InVoiceInfo->PacketSize;
		VoiceInfo->ServerOptions	= InVoiceInfo->ServerOptions;
		VoiceInfo->PacketData		= new BYTE[VoiceInfo->PacketSize];
		VoiceInfo->VoiceIndex		= InVoiceInfo->VoiceIndex;
	}
	else
	if( PacketType == VOICEPACKET_AddChatter )
	{
		// Client.
		VoiceInfo = new FVoiceInfo;
	
		VoiceInfo->VoiceSound		= NULL;
		VoiceInfo->VoiceCodec		= InVoiceInfo->VoiceCodec;
		VoiceInfo->PlayerID			= InVoiceInfo->PlayerID;
		VoiceInfo->PacketSize		= InVoiceInfo->PacketSize;
		VoiceInfo->ServerOptions	= InVoiceInfo->ServerOptions;
		VoiceInfo->PacketData		= new BYTE[VoiceInfo->PacketSize];
		VoiceInfo->VoiceIndex		= InVoiceInfo->VoiceIndex;

		SendStatusPacket( VoiceInfo, VOICEPACKET_AckChatter );
	}
	else
	if( PacketType == VOICEPACKET_RemoveChatter )
	{
		// Client.
		if( !VoiceInfo )
			return;

		delete [] VoiceInfo->PacketData;
		VoiceInfo->PacketData = NULL;

		if( UTexture::__Client && UTexture::__Client->Engine->Audio && VoiceInfo->VoiceSound )
			UTexture::__Client->Engine->Audio->PlayVoicePacket( VoiceInfo );

		delete VoiceInfo;
		VoiceInfo = NULL;
	}
	else
	if( PacketType == VOICEPACKET_AckChatter )
	{
		// Server. A late ack for the slot's previous chatter must not open the pair.
		if( VoiceIndex<VOICE_MAX_CHATTERS && VoiceInfo && VoiceInfo->PlayerID==InVoiceInfo->PlayerID && Connection->Driver->VoiceAckMap[InVoiceInfo->VoiceIndex][VoiceIndex] == USOCK_Pending )
			Connection->Driver->VoiceAckMap[InVoiceInfo->VoiceIndex][VoiceIndex] = USOCK_Open;
	}

	unguard;
}

//
// UVoiceChannel::Destroy
//
void UVoiceChannel::Destroy()
{
	guard(UVoiceChannel::Destroy);	
	
	if( RouteDestroy() )
		return;

	check(Connection);
	check(Connection->Driver);

	// Remove chatter. A channel the server refused never got a voice slot.
	if( Connection->VoiceChannel==this )
		Connection->VoiceChannel = NULL;
	if( !Connection->Driver->ServerConnection && VoiceIndex<VOICE_MAX_CHATTERS && Connection->Driver->VoiceInfos[VoiceIndex] )
	{
		// Server.
		FVoiceInfo*& VoiceInfo = Connection->Driver->VoiceInfos[VoiceIndex];

		// Whoever takes the slot next must not inherit this chatter's codec and packet size on the clients.
		for( INT i=0; i<Connection->Driver->ClientConnections.Num(); i++ )
		{
			UVoiceChannel* VoiceChannel = Connection->Driver->ClientConnections(i)->VoiceChannel;
			FVoiceInfo Legacy;
			if( VoiceChannel && !VoiceChannel->Closing && VoiceChannel->VoiceIndex<VOICE_MAX_CHATTERS
			&&	Connection->Driver->VoiceAckMap[VoiceIndex][VoiceChannel->VoiceIndex] != USOCK_Closed )
				VoiceChannel->SendStatusPacket( VoiceChannel->RecipientVoiceInfo(VoiceInfo, Legacy), VOICEPACKET_RemoveChatter );
		}

		// [Sender][Recipient]
		for( INT i=0; i<VOICE_MAX_CHATTERS; i++ )
			Connection->Driver->VoiceAckMap[VoiceIndex][i] = Connection->Driver->VoiceAckMap[i][VoiceIndex] = USOCK_Closed;

		delete [] VoiceInfo->PacketData;
		VoiceInfo->PacketData	= NULL;
		delete VoiceInfo;
		VoiceInfo				= NULL;
		VoiceIndex				= 255;
	}

	check(Connection->Channels[ChIndex]==this);

	Super::Destroy();
	unguard;
}

//
//	UVoiceChannel::Serialize
// 
void UVoiceChannel::Serialize(FArchive& Ar)
{
	guard(UVoiceChannel::Serialize);
	Super::Serialize(Ar);
	if( !Ar.IsLoading() && !Ar.IsSaving() )
	{
		FVoiceInfo* VoiceInfo = VoiceIndex<VOICE_MAX_CHATTERS ? Connection->Driver->VoiceInfos[VoiceIndex] : NULL;
		if( VoiceInfo )
			Ar << VoiceInfo->VoiceSound;
	}
	unguard;
}

//
// UVoiceChannel::ReceivedBunch
//
void UVoiceChannel::ReceivedBunch( FInBunch& Bunch )
{
	guard(UVoiceChannel::ReceivedBunch);
	check(!Closing);

	GStats.DWORDStats(GEngineStats.STATS_Net_NumVoiceBunches)++;

	clockScope(GStats.DWORDStats(GEngineStats.STATS_Net_VoiceTime));
	for( ; ; )
	{
		BYTE PacketType;
		Bunch << PacketType;
		if( Bunch.IsError() )
			break;

		if( PacketType >= VOICE_MAX_CHATTERS )
		{
			// Status message (client & server).

			FVoiceInfo VoiceInfo;
			Bunch << VoiceInfo;
			if( Bunch.IsError() )
				break;

			ReceivedStatusPacket( &VoiceInfo, (EVoicePacketType) PacketType );
		}
		else
		if( !Connection->Driver->ServerConnection )
		{
			// Server. A client may only send its own voice.
			if( PacketType!=VoiceIndex )
				break;
			FVoiceInfo* VoiceInfo = Connection->Driver->VoiceInfos[PacketType];
			if( !VoiceInfo || !ReadVoiceFrame(Bunch, VoiceInfo) )
				break;

			// We must have either an active room or be a logged in admin to transmit.
			if( !Connection->Actor || (!Connection->Actor->ActiveRoom && !Connection->Actor->AdminManager) )
			{
				return;
			}

			// Iterate over clients.
			UBOOL AnyLegacy = 0;
			for( INT i=Connection->Driver->ClientConnections.Num()-1; i>=0; i-- )
			{
				UNetConnection* ClientConnection	= Connection->Driver->ClientConnections(i);
				UVoiceChannel*&	VoiceChannel		= ClientConnection->VoiceChannel;

				// Only send if the other player is in our ActiveRoom or if we are logged in as admin
				if( AllowVoiceTransmission(ClientConnection->Actor, *VoiceInfo) )
				{
					if( VoiceChannel && !VoiceChannel->Closing )
					{
						// Don't send data till connection has been established by the other end as packet size is variable.
						check( VoiceInfo->VoiceIndex == VoiceIndex );
						FVoiceInfo Legacy;
						FVoiceInfo* Info = VoiceChannel->RecipientVoiceInfo( VoiceInfo, Legacy );
						AnyLegacy |= Info != VoiceInfo;
						if( Connection->Driver->VoiceAckMap[VoiceInfo->VoiceIndex][VoiceChannel->VoiceIndex] == USOCK_Open && Info->PacketData )
							VoiceChannel->SendVoicePacket( Info );
						else
						if( Connection->Driver->VoiceAckMap[VoiceInfo->VoiceIndex][VoiceChannel->VoiceIndex] == USOCK_Closed )
							VoiceChannel->SendStatusPacket( Info, VOICEPACKET_AddChatter );
					}
				}
			}

			// Decided here rather than on joins and leaves, where the reliable buffer may be full or the channel closing.
			// A full buffer retries on the next frame.
			if( AnyLegacy != ((VoiceInfo->ServerOptions & VOICE_SendLegacy) != 0) && NumOutRec < RELIABLE_BUFFER/2 )
			{
				VoiceInfo->ServerOptions ^= VOICE_SendLegacy;
				SendStatusPacket( VoiceInfo, VOICEPACKET_Duplex );
				debugf( NAME_DevNet, TEXT("Voice slot %i sends Speex: %i"), VoiceIndex, AnyLegacy );
			}
		}
		else
		{
			// Client.
			FVoiceInfo* VoiceInfo = Connection->Driver->VoiceInfos[PacketType];
			if( !VoiceInfo || !ReadVoiceFrame(Bunch, VoiceInfo) )
				break;

			if( UTexture::__Client && UTexture::__Client->Engine->Audio )
			{
				if( !VoiceInfo->VoiceSound )
				{
					VoiceInfo->VoiceSound = new USound( SF_Voice | SF_No3D );
					VoiceInfo->VoiceSound->VoiceCodec = VoiceInfo->VoiceCodec;
				}

				UTexture::__Client->Engine->Audio->PlayVoicePacket( VoiceInfo );
	
				if( Connection->Actor && Connection->Actor->myHUD && (Connection->Actor->myHUD->LastPlayerIDTalking==0 || Connection->Actor->myHUD->LastPlayerIDTalking==VoiceInfo->PlayerID) )
				{
					Connection->Actor->myHUD->LastPlayerIDTalking		= VoiceInfo->PlayerID;
					Connection->Actor->myHUD->LastPlayerIDTalkingTime	= Connection->Actor->Level->TimeSeconds;
				}
			}
		}
	}

	unguard;
}

UBOOL UVoiceChannel::AllowVoiceTransmission( APlayerController* Dest, FVoiceInfo& VoiceInfo ) const
{
	guard(UVoiceChannel::AllowVoiceTransmission);

	// Clear spatialization flag
	VoiceInfo.ServerOptions &= ~VOICE_AllowSpatialization;
	if ( !Connection->Actor || !Dest || Connection->Actor == Dest )
		return 0;

	if ( !Connection->Actor->PlayerReplicationInfo || !Dest->PlayerReplicationInfo )
		return 0;

	if ( Connection->Actor->AdminManager )
		return 1;

	if ( Dest->ChatManager && !Dest->ChatManager->eventAcceptVoice(Connection->Actor->PlayerReplicationInfo) )
		return 0;

	if ( !Connection->Actor->ActiveRoom->eventIsMember(Dest->PlayerReplicationInfo,0) )
		return 0;

	if ( Connection->Actor->ActiveRoom->bLocal )
	{
		if ( Connection->Actor->Pawn && Dest->Pawn )
		{
			FVector Distance = Connection->Actor->Pawn->Location - Dest->Pawn->Location;

			// Could do a fast line trace to determine if there are any walls between us.
			if ( Distance.Size() > Connection->Actor->VoiceReplicationInfo->LocalBroadcastRange )
				return 0;

			VoiceInfo.ServerOptions |= VOICE_AllowSpatialization;
		}
		else return 0;
	}

	return 1;
	unguard;
}

IMPLEMENT_CLASS(UVoiceChannel);

/*-----------------------------------------------------------------------------
	The End.
-----------------------------------------------------------------------------*/

