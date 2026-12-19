// Before the engine headers, whose macros break the standard ones
#pragma pack(push,8)
#include <filesystem>
#include <fstream>
#pragma pack(pop)

#include "TestEngine.h"
#include "UnNet.h"

#if __STATIC_LINK
#include "Editor.h"
#endif

static const TCHAR* DeathmatchURL = TEXT("DM-Rankin?game=XGame.xDeathMatch?MinPlayers=4?QuickStart=true");
static const TCHAR* OnslaughtURL = TEXT("ONS-RedPlanet?game=Onslaught.ONSOnslaughtGame?MinPlayers=8?QuickStart=true");

// The test owns the clock, so game time passes as fast as the machine ticks.
void RunGame( FLOAT Seconds )
{
	const FLOAT Step = 1.f/30.f;
	for( FLOAT Time=0.f; Time<Seconds; Time+=Step )
	{
		GStats.Clear();
		GCurrentTime += Step;
		GDeltaTime = Step;
		GTestEngine->Tick( Step );
	}
}

static void Travel( const TCHAR* URL )
{
	GTestEngine->Exec( *FString::Printf( TEXT("servertravel %s"), URL ) );
	// The switch waits out the net driver's ServerTravelPause.
	RunGame( 6.f );
	// By its age, as a reload of the same map can land on the old level's address.
	ASSERT_LT( GTestEngine->GLevel->GetLevelInfo()->TimeSeconds, 6.f ) << "no map change to " << TCHAR_TO_ANSI(URL);
}

static INT CountObjects()
{
	INT Count = 0;
	for( FObjectIterator It; It; ++It )
		Count++;
	return Count;
}

static void ExpectMatchInProgress()
{
	AGameInfo* Game = GTestEngine->GLevel->GetLevelInfo()->Game;
	ASSERT_TRUE( Game && Game->GetStateFrame() && Game->GetStateFrame()->StateNode );
	EXPECT_STREQ( "MatchInProgress", TCHAR_TO_ANSI( Game->GetStateFrame()->StateNode->GetName() ) );
}

TEST( Engine, NativesBound )
{
	INT Count = 0;
	for( TObjectIterator<UFunction> It; It; ++It )
	{
		if( It->FunctionFlags & FUNC_Native )
		{
			Count++;
			EXPECT_TRUE( It->Func && It->Func!=&UObject::execUndefined ) << TCHAR_TO_ANSI( It->GetFullName() );
		}
	}
	EXPECT_GT( Count, 0 );
}

TEST( Engine, LoadedIteratorsNeedFixedCall )
{
	INT Count = 0;
	for( TObjectIterator<UFunction> It; It; ++It )
		if( It->FunctionFlags & FUNC_Iterator )
		{
			Count++;
			EXPECT_TRUE( It->NeedsFixedCall ) << TCHAR_TO_ANSI( It->GetFullName() );
		}
	EXPECT_GT( Count, 0 );
}

TEST( Engine, CubemapFacesFitFaceZero )
{
	UCubemap* Cube = ConstructObject<UCubemap>( UCubemap::StaticClass() );
	Cube->USize = Cube->VSize = 16;
	Cube->Format = TEXF_RGBA8;
	UTexture* Faces[4];
	for( INT i=0; i<4; i++ )
	{
		Faces[i] = ConstructObject<UTexture>( UTexture::StaticClass() );
		Faces[i]->USize = Faces[i]->VSize = 16;
		Faces[i]->Format = TEXF_RGBA8;
	}
	Faces[1]->USize = 32;
	Faces[2]->Format = TEXF_DXT1;
	Faces[3]->Format = TEXF_P8;
	for( INT Face=0; Face<6; Face++ )
		Cube->Faces[Face] = Cube;
	for( INT i=0; i<4; i++ )
		Cube->Faces[i+1] = Faces[i];
	FCubemap* Interface = Cube->GetRenderInterface()->GetCubemapInterface();
	ASSERT_TRUE( Interface != NULL );
	EXPECT_EQ( NULL, Interface->GetFace(0) );
	EXPECT_EQ( Faces[0]->GetRenderInterface()->GetTextureInterface(), Interface->GetFace(1) );
	EXPECT_EQ( NULL, Interface->GetFace(2) );
	EXPECT_EQ( NULL, Interface->GetFace(3) );
	EXPECT_EQ( Faces[3]->GetRenderInterface()->GetTextureInterface(), Interface->GetFace(4) );
}

#if __STATIC_LINK
// Only the static build has every module's C++ classes in reach of one executable.
TEST( Engine, ClassSizes )
{
	#undef VERIFY_CLASS_SIZE_NODIE
	#define VERIFY_CLASS_SIZE_NODIE(ClassName) \
		EXPECT_TRUE( ClassName::StaticClass()->GetLinker()!=NULL ) << #ClassName " has no script class loaded"; \
		EXPECT_EQ( sizeof(ClassName), (size_t)ClassName::StaticClass()->GetPropertiesSize() ) << #ClassName;
	#define VERIFY_CLASS_SIZES
	#define NAMES_ONLY
	#define AUTOGENERATE_NAME(name)
	#define AUTOGENERATE_FUNCTION(cls,idx,name)
	#include "XGameClasses.h"
	#include "OnslaughtClasses.h"
	#include "XInterfaceClasses.h"
	#include "EditorClasses.h"
	#undef AUTOGENERATE_FUNCTION
	#undef AUTOGENERATE_NAME
	#undef NAMES_ONLY
	#undef VERIFY_CLASS_SIZES
}
#endif

TEST( Engine, DeathmatchRuns )
{
	RunGame( 60.f );
	ExpectMatchInProgress();

	INT Bots = 0, Alive = 0;
	ULevel* Level = GTestEngine->GLevel;
	for( INT i=0; i<Level->Actors.Num(); i++ )
	{
		AController* Controller = Cast<AController>( Level->Actors(i) );
		if( Controller && Controller->bIsPlayer )
		{
			Bots++;
			if( Controller->Pawn )
				Alive++;
		}
	}
	EXPECT_EQ( 4, Bots );
	EXPECT_GT( Alive, 0 );
}

TEST( Engine, OnslaughtRuns )
{
	Travel( OnslaughtURL );
	RunGame( 60.f );
	ExpectMatchInProgress();

	INT Vehicles = 0;
	ULevel* Level = GTestEngine->GLevel;
	for( INT i=0; i<Level->Actors.Num(); i++ )
	{
		AActor* Actor = Level->Actors(i);
		if( !Actor )
			continue;
		UBOOL IsVehicle = Actor->IsA( AVehicle::StaticClass() );
		Vehicles += IsVehicle;
		if( IsVehicle || Actor->Physics==PHYS_Karma || Actor->Physics==PHYS_KarmaRagDoll )
		{
			EXPECT_TRUE( std::isfinite(Actor->Location.X) && std::isfinite(Actor->Location.Y) && std::isfinite(Actor->Location.Z) )
				<< TCHAR_TO_ANSI( Actor->GetFullName() );
		}
	}
	EXPECT_GT( Vehicles, 0 );
}

static void CallScript( UObject* Object, const TCHAR* Name, BYTE FirstParm=0 )
{
	UFunction* Function = Object->FindFunctionChecked( FName(Name) );
	TArray<BYTE> Parms( Function->ParmsSize + 1 );
	appMemzero( Parms.GetData(), Parms.Num() );
	Parms(0) = FirstParm;
	Object->ProcessEvent( Function, Parms.GetData() );
}

// A bot that was dead when the core fell destroys itself in the reset once a join made it surplus. Read as None, it
// ended the reset's walk of the controller list, and the players after it kept the turned off pawn of a round end.
TEST( Engine, OnslaughtResetSurvivesARemovedBot )
{
	Travel( OnslaughtURL );
	RunGame( 5.f );
	AGameInfo* Game = GTestEngine->GLevel->GetLevelInfo()->Game;
	ASSERT_TRUE( Game );
	INT& MinPlayers = *(INT*)( (BYTE*)Game + FindField<UIntProperty>( Game->GetClass(), TEXT("MinPlayers") )->Offset );
	struct FRestore { INT& Value; INT Old; ~FRestore() { Value = Old; } } Restore{ MinPlayers, MinPlayers };

	FString Error;
	MinPlayers++;
	APlayerController* PC = Game->eventLogin( TEXT(""), TEXT("?Name=Late"), Error );
	ASSERT_TRUE( PC ) << TCHAR_TO_ANSI(*Error);
	// A bot that joins now waits to spawn, and comes before the player in the list
	MinPlayers++;
	CallScript( Game, TEXT("AddBot") );
	ASSERT_NE( PC, GTestEngine->GLevel->GetLevelInfo()->ControllerList );
	CallScript( Game, TEXT("MainCoreDestroyed"), 0 );
	MinPlayers--;

	RunGame( 15.f );
	ASSERT_TRUE( PC->Pawn ) << "the player was not respawned";
	EXPECT_FALSE( PC->Pawn->bNoWeaponFiring ) << "the player respawned with the pawn of the round end";
	EXPECT_NE( PHYS_None, PC->Pawn->Physics );
}

TEST( Engine, MaxPlayersAboveRetailLimit )
{
	Travel( TEXT("DM-Rankin?game=XGame.xDeathMatch?MaxPlayers=255") );
	AGameInfo* Game = GTestEngine->GLevel->GetLevelInfo()->Game;
	ASSERT_TRUE( Game );
	EXPECT_EQ( 255, Game->MaxPlayers );
	APlayerController* Last = NULL;
	for( INT i=0; i<33; i++ )
	{
		FString Error;
		Last = Game->eventLogin( TEXT(""), FString::Printf( TEXT("?Name=Player%i"), i ), Error );
		ASSERT_TRUE( Last ) << "player " << i+1 << ": " << TCHAR_TO_ANSI(*Error);
	}
	// Voice IDs run out at 32.
	EXPECT_EQ( 255, Last->PlayerReplicationInfo->VoiceID );
	INT ZeroIDs = 0;
	TArray<APlayerReplicationInfo*>& PRIs = Game->GameReplicationInfo->PRIArray;
	for( INT i=0; i<PRIs.Num(); i++ )
		ZeroIDs += PRIs(i)->VoiceID==0;
	EXPECT_EQ( 1, ZeroIDs );
}

TEST( Engine, BehindViewAimsAtTheCrosshair )
{
	Travel( DeathmatchURL );
	AGameInfo* Game = GTestEngine->GLevel->GetLevelInfo()->Game;
	ASSERT_TRUE( Game );
	FString Error;
	APlayerController* PC = Game->eventLogin( TEXT(""), TEXT("?Name=Viewer"), Error );
	ASSERT_TRUE( PC ) << TCHAR_TO_ANSI(*Error);
	Game->ProcessEvent( Game->FindFunctionChecked( FName(TEXT("RestartPlayer")) ), &PC );
	APawn* Pawn = PC->Pawn;
	ASSERT_TRUE( Pawn );

	PC->bBehindView = 1;
	PC->Rotation = FRotator( 65536-1500, 12000, 0 );
	AActor* ViewActor = NULL;
	FVector Camera = PC->Location;
	FRotator CameraRotation = PC->Rotation;
	PC->eventPlayerCalcView( ViewActor, Camera, CameraRotation );

	FVector Eye = Pawn->Location + FVector(0.f,0.f,Pawn->EyeHeight);
	FVector Aim = PC->Rotation.Vector(), View = CameraRotation.Vector();
	FVector Normal = (Aim ^ View).SafeNormal();
	EXPECT_LT( Abs((Camera - Eye) | Normal), 1.f ) << "the crosshair is off the aim line";
	FVector ToPawn = Eye - Camera;
	EXPECT_GT( (ToPawn - (ToPawn | View) * View).Size(), Pawn->CollisionRadius ) << "the pawn covers the crosshair";

	FRotator ViewRotation;
	PC->ProcessEvent( PC->FindFunctionChecked( FName(TEXT("GetViewRotation")) ), &ViewRotation );
	EXPECT_EQ( PC->Rotation.Pitch, ViewRotation.Pitch );
}

// The move marks the connection as heard from, which bounds what the server skips after a stall. A server reads it in
// the next tick's dispatch, when its driver clock is a tick ahead of the level time the move is stamped with.
static void ServerMove( APlayerController* PC, FLOAT TimeStamp, FVector Accel )
{
	UNetConnection* Connection = CastChecked<UNetConnection>( PC->Player );
	Connection->LastReceiveTime = Connection->Driver->Time + GDeltaTime;
	UFunction* Function = PC->FindFunctionChecked( FName(TEXT("ServerMove")) );
	TArray<BYTE> Buffer( Function->ParmsSize );
	BYTE* Parms = &Buffer(0);
	appMemzero( Parms, Buffer.Num() );
	*(FLOAT*)( Parms + FindField<UFloatProperty>( Function, TEXT("TimeStamp") )->Offset ) = TimeStamp;
	*(FVector*)( Parms + FindField<UStructProperty>( Function, TEXT("InAccel") )->Offset ) = Accel * 10.f;
	*(INT*)( Parms + FindField<UIntProperty>( Function, TEXT("View") )->Offset ) = (PC->Rotation.Yaw & 65535) / 2;
	PC->ProcessEvent( Function, Parms );
}

// A phone's WiFi holds moves back and delivers them in a burst. The server moves the pawn on its own during the gap,
// and running the late moves as well put it ahead of the client, which then snapped forward. A client that froze
// instead comes back with its clock behind, and its moves must still be taken.
TEST( Engine, LateMovesAreNotSimulatedTwice )
{
	Travel( DeathmatchURL );
	AGameInfo* Game = GTestEngine->GLevel->GetLevelInfo()->Game;
	ASSERT_TRUE( Game );
	FString Error;
	APlayerController* PC = Game->eventLogin( TEXT(""), TEXT("?Name=Walker"), Error );
	ASSERT_TRUE( PC ) << TCHAR_TO_ANSI(*Error);
	Game->ProcessEvent( Game->FindFunctionChecked( FName(TEXT("RestartPlayer")) ), &PC );
	APawn* Pawn = PC->Pawn;
	ASSERT_TRUE( Pawn );
	PC->RemoteRole = Pawn->RemoteRole = ROLE_AutonomousProxy;
	PC->AcknowledgedPawn = Pawn;
	// Its package map is empty, so every call to the client is dropped
	UNetDriver* Driver = GTestEngine->GLevel->NetDriver;
	UNetConnection* Connection = new UDemoRecConnection( Driver, FURL() );
	PC->Player = Connection;
	struct FRemove { APlayerController* PC; UNetConnection* Connection; ~FRemove()
	{
		PC->Player = NULL;
		Connection->Driver->ClientConnections.AddItem( Connection );
		delete Connection;
	} } Remove{ PC, Connection };

	// Walk where the way is clear for longer than the test walks
	FLOAT BestFree = 0.f;
	for( INT Yaw=0; Yaw<65536; Yaw+=4096 )
	{
		FVector End = Pawn->Location + FRotator(0,Yaw,0).Vector() * 1000.f;
		FCheckResult Hit(1.f);
		GTestEngine->GLevel->SingleLineCheck( Hit, Pawn, End, Pawn->Location, TRACE_World, FVector(Pawn->CollisionRadius,Pawn->CollisionRadius,Pawn->CollisionHeight) );
		if( Hit.Time > BestFree )
		{
			BestFree = Hit.Time;
			PC->Rotation = FRotator(0,Yaw,0);
		}
	}
	ASSERT_GT( BestFree * 1000.f, 600.f ) << "no room to walk";
	const FVector Accel = PC->Rotation.Vector() * 2000.f;

	const FLOAT Step = 1.f/30.f;
	FLOAT ClientTime = PC->Level->TimeSeconds;
	auto Walk = [&]( INT Moves, FVector MoveAccel )
	{
		for( INT i=0; i<Moves; i++ )
		{
			RunGame( Step );
			ClientTime += Step;
			ServerMove( PC, ClientTime, MoveAccel );
		}
	};
	Walk( 30, FVector(0,0,0) );
	ASSERT_EQ( PHYS_Walking, Pawn->Physics );
	Walk( 10, Accel );
	const FVector Start = Pawn->Location;
	const FLOAT StartTime = ClientTime;

	// The held moves arrive together after the server's forced update
	const INT Held = 12;
	RunGame( Held * Step );
	for( INT i=0; i<Held; i++ )
	{
		ClientTime += Step;
		ServerMove( PC, ClientTime, Accel );
	}
	Walk( 6, Accel );
	EXPECT_NEAR( Pawn->GroundSpeed * (ClientTime - StartTime), (Pawn->Location - Start).Size2D(), 5.f );

	// A frozen client's clock moves at most 0.4 s in its next frame
	RunGame( 1.5f );
	ClientTime += 0.4f;
	Walk( 20, FVector(0,0,0) );
	EXPECT_EQ( ClientTime, PC->CurrentTimeStamp ) << "the server drops the client's moves";
}

TEST( Engine, MapChangesDoNotLeak )
{
	const INT Changes = 10;
	INT Objects[Changes], Pointers[Changes];
	for( INT i=0; i<Changes; i++ )
	{
		Travel( (i&1) ? OnslaughtURL : DeathmatchURL );
		Objects[i] = CountObjects();
		#if SERIAL_POINTER_INDEX
			Pointers[i] = GTotalSerializedPointers;
		#else
			Pointers[i] = 0;
		#endif
		printf( "map change %i: %i objects, %i serialized pointers\n", i+1, Objects[i], Pointers[i] );
	}
	// The maps alternate, so each count is compared with an earlier visit of the same map. The pointer table's high
	// mark moves by a few slots with what is alive at the switch, a leak adds hundreds per change.
	for( INT i=Changes-2; i<Changes; i++ )
	{
		EXPECT_LE( Objects[i], Objects[i-6] + Objects[i-6]/20 );
		EXPECT_LE( Pointers[i], Pointers[i-6] + 64 );
	}
}

TEST( Core, Timing )
{
	DOUBLE Seconds = appSeconds();
	DWORD Cycles = appCycles();
	appSleep( 0.1f );
	DOUBLE Elapsed = appSeconds() - Seconds;
	DOUBLE CycleSeconds = (DWORD)(appCycles() - Cycles) * GSecondsPerCycle;
	EXPECT_GE( Elapsed, 0.099 );
	EXPECT_LT( Elapsed, 1.0 );
	EXPECT_NEAR( Elapsed, CycleSeconds, 0.02 );

	// The format demo files carry, 9 stands for a digit
	const TCHAR* Pattern = TEXT("99/99/99 99:99:99");
	FString Stamp = appTimestamp();
	ASSERT_EQ( appStrlen(Pattern), Stamp.Len() );
	for( INT i=0; Pattern[i]; i++ )
		EXPECT_TRUE( Pattern[i]=='9' ? appIsDigit((*Stamp)[i]) : (*Stamp)[i]==Pattern[i] ) << i;
}

// The history is taken once per run, so this is its only test.
TEST( Core, GuardHistory )
{
	TCHAR SavedHist[ARRAY_COUNT(GErrorHist)];
	appStrcpy( SavedHist, GErrorHist );
	UBOOL SavedCriticalError = GIsCriticalError;
	GErrorHist[0] = 0;

	// An error string that gets caught is not a crash.
	try
	{
		FGuard Thrower( TEXT("Thrower") );
		throw (const TCHAR*)TEXT("Caught");
	}
	catch( const TCHAR* )
	{}
	EXPECT_TRUE( GErrorHist[0]==0 );
	EXPECT_EQ( GIsCriticalError, SavedCriticalError );

	{
		FGuardObj Outer( TEXT("Outer"), UObject::StaticClass() );
		INT Count = 1;
		TGuard Inner( TEXT("Inner"), [&]{ return FString::Printf( TEXT("(Count %i)"), Count ); } );
		Count = 7;
		appGuardHistory();
	}
	FString History = GErrorHist;
	appStrcpy( GErrorHist, SavedHist );
	GIsCriticalError = SavedCriticalError;
#if UT_GUARDS
	EXPECT_NE( History.InStr( TEXT("Inner <- (Count 7) <- Outer <- (Class Core.Object)") ), -1 ) << TCHAR_TO_ANSI(*History);
#endif
}

TEST( Core, ClockScope )
{
	DWORD Timer = 0;
	{
		TClock Clock( Timer );
		appSleep( 0.001f );
	}
	EXPECT_GT( Timer, 0u );
}

TEST( Core, SharedSystemCommands )
{
	FStringOutputDevice Out;
	EXPECT_TRUE( GSys->Exec( TEXT("DIR Core.int"), Out ) );
	EXPECT_NE( -1, Out.InStr( TEXT("Core.int") ) ) << TCHAR_TO_ANSI(*Out);
	EXPECT_TRUE( GSys->Exec( TEXT("MEMSTAT"), Out ) );
	EXPECT_FALSE( GSys->Exec( TEXT("NOSUCHSYSTEMCOMMAND"), Out ) );
}

TEST( Core, CachePurgesOldFiles )
{
	// A folder of its own, the cleanup would take the player's real downloads too
	FString CachePath = GSys->CachePath;
	INT Days = GSys->PurgeCacheDays;
	GSys->CachePath = TEXT("PurgeTestCache");
	GFileManager->MakeDirectory( *GSys->CachePath );
	GSys->PurgeCacheDays = 30;
	FString Old = GSys->CachePath * (FString(TEXT("old")) + GSys->CacheExt), New = GSys->CachePath * (FString(TEXT("new")) + GSys->CacheExt);
	ASSERT_TRUE( appSaveStringToFile( TEXT("x"), *Old, GFileManager ) );
	ASSERT_TRUE( appSaveStringToFile( TEXT("x"), *New, GFileManager ) );
	std::filesystem::path Real = std::filesystem::u8path( appToUtf8( *GFileManager->ExpandPath( *Old ) ).GetTypedData() );
	std::filesystem::last_write_time( Real, std::filesystem::last_write_time( Real ) - std::chrono::hours( 24*40 ) );
	appCleanFileCache();
	EXPECT_LT( GFileManager->FileSize( *Old ), 0 );
	EXPECT_GE( GFileManager->FileSize( *New ), 0 );
	GFileManager->DeleteDirectory( *GSys->CachePath, 0, 1 );
	GSys->CachePath = CachePath;
	GSys->PurgeCacheDays = Days;
}

#ifdef _WIN32
// A stale game folder cache file must not be found or copied empty into the player's cache, and an empty file there is no package.
TEST( Core, CacheIsOnlyInThePlayersFolder )
{
	const wchar_t* Env = _wgetenv( L"LOCALAPPDATA" );
	std::wstring Saved = Env ? Env : L"";
	std::filesystem::path Local = std::filesystem::absolute( "CacheTestLocal" );
	_wputenv_s( L"LOCALAPPDATA", Local.c_str() );
	FGuid Guid( 1, 2, 3, 4 );
	FString Name = FString( Guid.String() ) + TEXT("-1") + GSys->CacheExt;
	std::filesystem::path Game = std::filesystem::path( *GSys->CachePath ) / *Name;
	std::filesystem::path Player = Local / L"UT2004" / L"Cache" / *Name;
	std::filesystem::create_directories( Game.parent_path() );
	std::ofstream( Game ) << "xxxx";
	TCHAR Out[256];
	EXPECT_FALSE( appFindPackageFile( TEXT("CacheTest"), &Guid, Out, 1 ) );
	EXPECT_FALSE( std::filesystem::exists( Player ) );
	std::filesystem::create_directories( Player.parent_path() );
	std::ofstream{ Player };
	EXPECT_FALSE( appFindPackageFile( TEXT("CacheTest"), &Guid, Out, 1 ) );
	std::error_code Ec;
	std::filesystem::remove( Game, Ec );
	std::filesystem::remove( Game.parent_path(), Ec );
	std::filesystem::remove_all( Local, Ec );
	_wputenv_s( L"LOCALAPPDATA", Saved.c_str() );
}
#endif

// The launcher passes the arguments after the executable and appInit keeps all of them. The engine test starts with the map.
TEST( Core, CommandLineStartsWithTheFirstArgument )
{
	EXPECT_EQ( 0, appStrncmp( appCmdLine(), TEXT("DM-Rankin"), 9 ) ) << TCHAR_TO_ANSI(appCmdLine());
}

// Run alone with --gtest_also_run_disabled_tests --gtest_filter=Engine.DISABLED_TickBenchmark to time the game tick.
TEST( Engine, DISABLED_TickBenchmark )
{
	const TCHAR* URLs[] = { DeathmatchURL, OnslaughtURL };
	for( INT u=0; u<ARRAY_COUNT(URLs); u++ )
	{
		// The engine starts on the first map.
		if( u )
			Travel( URLs[u] );
		appRandInit( 0 );
		DOUBLE Start = appSeconds();
		RunGame( 120.f );
		DOUBLE Seconds = appSeconds() - Start;

		// Equal across runs only when both simulated the same game.
		DOUBLE Sum = 0;
		ULevel* Level = GTestEngine->GLevel;
		for( INT i=0; i<Level->Actors.Num(); i++ )
		{
			APawn* Pawn = Cast<APawn>( Level->Actors(i) );
			if( Pawn )
				Sum += Pawn->Location.X + Pawn->Location.Y + Pawn->Location.Z;
			AController* Controller = Cast<AController>( Level->Actors(i) );
			if( Controller && Controller->PlayerReplicationInfo )
				Sum += Controller->PlayerReplicationInfo->Score;
		}
		printf( "TickBenchmark %s seconds=%.3f actors=%i checksum=%.3f\n", TCHAR_TO_ANSI(URLs[u]), Seconds, Level->Actors.Num(), Sum );
	}
}
