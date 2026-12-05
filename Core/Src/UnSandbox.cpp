/*=============================================================================
	UnSandbox.cpp: Limits on script a server sent and on calls a server makes.
=============================================================================*/

#include "CorePrivate.h"

CORE_API INT GSandboxDepth = 0;
CORE_API FString GSandboxOrigin;

UPackage* GTopPackage( UObject* Object )
{
	while( Object->GetOuter() )
		Object = Object->GetOuter();
	return Cast<UPackage>( Object );
}

// One spelling for a path: absolute as the file manager finds it, without . and .., with one separator and one case.
static FString CanonicalPath( const FString& Path )
{
	TArray<FString> Parts;
	FString Part;
	for( const TCHAR* C=*Path; ; C++ )
	{
		if( *C && *C!='/' && *C!='\\' )
		{
			Part += FString::Chr( appToLower(*C) );
			continue;
		}
		if( Part==TEXT("..") )
		{
			if( Parts.Num() )
				Parts.Pop();
		}
		else if( Part.Len() && Part!=TEXT(".") )
			new(Parts)FString( Part );
		Part = TEXT("");
		if( !*C )
			break;
	}
	FString Result;
	for( INT i=0; i<Parts.Num(); i++ )
		Result += Parts(i) + TEXT("/");
	return Result;
}

UBOOL GDownloadedFile( const TCHAR* Filename )
{
	guard(GDownloadedFile);
	// Taken once, script could change the System paths in memory later. A relative folder may be in the game folder
	// or in the player's own, which gets it once something is written there, so every place counts.
	static TArray<FString> Dirs;
	if( !Dirs.Num() && GSys )
	{
		const TCHAR* Names[] = { *GSys->CachePath, *GSys->SavePath, TEXT("..") PATH_SEPARATOR TEXT("Saves") };
		for( INT i=0; i<ARRAY_COUNT(Names); i++ )
			if( *Names[i] )
			{
				new(Dirs)FString( CanonicalPath( GFileManager->ExpandPath(Names[i]) ) );
				new(Dirs)FString( CanonicalPath( GFileManager->FFileManager::ExpandPath(Names[i]) ) );
				if( *Names[i]!='/' && *Names[i]!='\\' && !appStrchr(Names[i],':') )
					new(Dirs)FString( CanonicalPath( FString(GFileManager->CalcHomeDir()) + Names[i] ) );
			}
	}
	FString File = CanonicalPath( GFileManager->ExpandPath(Filename) );
	for( INT i=0; i<Dirs.Num(); i++ )
		if( !appStrncmp( *File, *Dirs(i), Dirs(i).Len() ) )
			return 1;
	// Downloads go where the paths point now.
	const TCHAR* Live[] = { GSys ? *GSys->CachePath : TEXT(""), GSys ? *GSys->SavePath : TEXT("") };
	for( INT i=0; i<ARRAY_COUNT(Live); i++ )
		if( *Live[i] )
		{
			FString Dir = CanonicalPath( GFileManager->ExpandPath(Live[i]) );
			if( !appStrncmp( *File, *Dir, Dir.Len() ) )
				return 1;
		}
	return 0;
	unguard;
}

UBOOL FBudget::Take( FLOAT Cost )
{
	DOUBLE Now = appSeconds();
	if( Time!=0 )
		Left = Min( Max, Left + (FLOAT)(Now-Time)*Rate );
	Time = Now;
	if( Left<Cost )
		return 0;
	Left -= Cost;
	return 1;
}

CORE_API INT GTaintCount = 0;
static TMultiMap<UObject*,UProperty*> GTaints;
// Settings the player's own code wrote while a server's script had changed some, it may have copied what that script set.
static TArray<UObject*> GReloadOnLeave;

// Objects either list holds are forgotten as they are destroyed while this is above zero.
static void Recount()
{
	GTaintCount = GTaints.Num() + GReloadOnLeave.Num();
}

static UBOOL Commandlike( UProperty* Property )
{
	UArrayProperty* Array = Cast<UArrayProperty>( Property );
	return Property->IsA(UStrProperty::StaticClass()) || Property->IsA(UDelegateProperty::StaticClass())
		|| (Array && Array->Inner->IsA(UStrProperty::StaticClass()));
}

// What a setting is kept on: the object of a per object section, else the class whose section holds it.
static UObject* SettingKey( UObject* Object, UProperty* Property )
{
	UClass* Class = Object->GetClass();
	if( (Class->ClassFlags & CLASS_PerObjectConfig) && Object->GetIndex()!=INDEX_NONE )
		return Object;
	return (Property->PropertyFlags & CPF_GlobalConfig) ? Property->GetOwnerClass() : Class;
}

static UObject* TaintKey( UObject* Object, UProperty* Property )
{
	if( !(Property->PropertyFlags & CPF_Config) )
		return Commandlike(Property) ? Object : NULL;
	// A class from a server keeps its whole section in the origin's folder already.
	UObject* Key = SettingKey( Object, Property );
	return GDownloaded( Key->IsA(UClass::StaticClass()) ? Key : Key->GetClass() ) ? NULL : Key;
}

void GTaint( UObject* Object, UProperty* Property )
{
	if( UObject* Key = TaintKey( Object, Property ) )
	{
		GTaints.AddUnique( Key, Property );
		Recount();
	}
}

// Empty text and an unset delegate can become no command or call.
static UBOOL Cleared( UObject* Object, UProperty* Property )
{
	BYTE* Data = (BYTE*)Object + Property->Offset;
	for( INT i=0; i<Property->ArrayDim; i++, Data+=Property->ElementSize )
		if( Property->IsA(UStrProperty::StaticClass()) ? ((FString*)Data)->Len()
			: Property->IsA(UDelegateProperty::StaticClass()) ? ((FScriptDelegate*)Data)->FunctionName!=NAME_None
			: ((FArray*)Data)->Num() )
			return 0;
	return 1;
}

void GTaintWriteSlow( UObject* Object, UProperty* Property )
{
	guard(GTaintWriteSlow);
	UObject* Key = TaintKey( Object, Property );
	if( !Key )
		return;
	// A setting the player's own code writes is theirs again, text and delegates once their own code empties them.
	UBOOL Empty = !(Property->PropertyFlags & CPF_Config) && Cleared( Object, Property );
	if( GSandboxDepth && !Empty )
		GTaints.AddUnique( Key, Property );
	else if( !GSandboxDepth && (Empty || (Property->PropertyFlags & CPF_Config)) )
	{
		GTaints.RemovePair( Key, Property );
		if( Property->PropertyFlags & CPF_Config )
			GReloadOnLeave.AddUniqueItem( Key );
	}
	Recount();
	unguard;
}

UBOOL GTainted( UObject* Object, UProperty* Property )
{
	if( !GTaintCount || !Object || !Property )
		return 0;
	UObject* Key = TaintKey( Object, Property );
	return Key && GTaints.FindPair( Key, Property );
}

void GTaintForget( UObject* Object )
{
	GReloadOnLeave.RemoveItem( Object );
	GTaints.Remove( Object );
	Recount();
}

static const INT MaxOriginIni = 256*1024;
static FString GOriginDir;
static UBOOL GOriginSaves = 0;
static TArray<FString> GOriginFiles;

// A host as a folder name, empty when it cannot be one.
static FString HostFolder( const TCHAR* Host )
{
	FString Folder;
	for( const TCHAR* C=Host; *C; C++ )
	{
		TCHAR Ch = appToLower( *C );
		if( appIsAlnum(Ch) || Ch=='.' || Ch=='-' )
			Folder += FString::Chr( Ch );
		else if( Ch==':' )
			Folder += TEXT("_");
		else
			return FString();
	}
	return Folder.Len()<=64 ? Folder : FString();
}

void GSandboxEnter( const TCHAR* Host, UBOOL Joined )
{
	guard(GSandboxEnter);
	FString Origin = FString(Host).Locs();
	// The player's own join of an address allows its folder for the session. A redirect alone may not create one.
	static TArray<FString> Reached;
	if( Joined && Origin.Len() && Reached.FindItemIndex(Origin)==INDEX_NONE )
		new(Reached)FString( Origin );
	FString Folder = HostFolder( *Origin );
	FString Dir = FString(TEXT("..")) * TEXT("Sandbox") * (Folder.Len() ? FString(TEXT("h-")) + Folder : FString(TEXT("none"))) + PATH_SEPARATOR;
	TArray<FString> Files = GFileManager->FindFiles( *(Dir + TEXT("*.ini")), 1, 0 );
	UBOOL Saves = Folder.Len() && (Reached.FindItemIndex(Origin)!=INDEX_NONE || Files.Num());
	if( Origin==GSandboxOrigin && Dir==GOriginDir && Saves==GOriginSaves )
		return;
	// The game's settings a server's script changed go back to the player's own. Text and delegates it set stay marked
	// as long as they hold what it put there.
	TArray<UObject*> Reload = GReloadOnLeave;
	GReloadOnLeave.Empty();
	TMultiMap<UObject*,UProperty*> Kept, Restore;
	for( TMultiMap<UObject*,UProperty*>::TIterator It(GTaints); It; ++It )
		if( It.Value()->PropertyFlags & CPF_Config )
		{
			Reload.AddUniqueItem( It.Key() );
			Restore.Add( It.Key(), It.Value() );
		}
		else
			Kept.Add( It.Key(), It.Value() );
	GTaints = Kept;
	Recount();
	// What an origin that saves nothing wrote lives only as long as the session there.
	for( INT i=0; i<GOriginFiles.Num() && !GOriginSaves; i++ )
		GConfig->UnloadFile( *GOriginFiles(i) );
	GOriginFiles.Empty();
	GSandboxOrigin = Origin;
	GOriginDir = Dir;
	GOriginSaves = Saves;
	// Classes from a server that stay loaded read the settings of the server the client is on now.
	for( TObjectIterator<UClass> It; It; ++It )
		if( GDownloaded(*It) && (It->ClassFlags & CLASS_Config) && !(It->ClassFlags & CLASS_PerObjectConfig) )
			It->GetDefaultObject()->LoadConfig( 0, NULL, NULL, 1 );
	// Then the game's settings this server's script changed before come back.
	for( INT i=0; i<Files.Num(); i++ )
	{
		TArray<FString> Sections;
		GConfig->GetSectionNames( Sections, *GSandboxIni( *Files(i).LeftChop(4) ) );
		for( INT j=0; j<Sections.Num(); j++ )
		{
			UClass* Class = FindObject<UClass>( NULL, *Sections(j), 1 );
			if( Class && (Class->ClassFlags & CLASS_Config) && !GDownloaded(Class) )
				Reload.AddUniqueItem( Class );
		}
	}
	for( INT i=0; i<Reload.Num(); i++ )
		if( UClass* Class = Cast<UClass>( Reload(i) ) )
			Class->GetDefaultObject()->LoadConfig( 0, NULL, NULL, 0, 1, 1 );
		else
			Reload(i)->LoadConfig();
	// A key the player's ini lacks gets the package's default back, not what the server's script left. Each object
	// loads on its own, a load that iterates would give subclasses the defaults of their globalconfig keys.
	for( TMultiMap<UObject*,UProperty*>::TIterator It(Restore); It; ++It )
	{
		UClass* Class = Cast<UClass>( It.Key() );
		if( !Class )
		{
			It.Key()->LoadConfig( 0, NULL, NULL, 1, 0, 0, It.Value() );
			continue;
		}
		for( TObjectIterator<UClass> Sub; Sub; ++Sub )
			if( Sub->IsChildOf(Class) )
				Sub->GetDefaultObject()->LoadConfig( 0, NULL, NULL, 1, 0, 0, It.Value() );
		for( TObjectIterator<UObject> Obj; Obj; ++Obj )
			if( Obj->IsA(Class) )
				Obj->LoadConfig( 0, NULL, NULL, 1, 0, 0, It.Value() );
	}
	unguard;
}

// Beside the origins' folders, where no config file of a script can be.
static const TCHAR* AllowedIni = TEXT("..") PATH_SEPARATOR TEXT("Sandbox") PATH_SEPARATOR TEXT("Allowed.ini");

UBOOL GSandboxRemembered( const TCHAR* Key )
{
	guard(GSandboxRemembered);
	FString Folder = HostFolder( *GSandboxOrigin );
	TMultiMap<FString,FString>* Sec = Folder.Len() ? GConfig->GetSectionPrivate( *Folder, 0, 1, AllowedIni ) : NULL;
	return Sec && Sec->FindPair( TEXT("Allow"), Key );
	unguard;
}

void GSandboxRemember( const TCHAR* Key )
{
	guard(GSandboxRemember);
	FString Folder = HostFolder( *GSandboxOrigin );
	if( !GOriginSaves || !Folder.Len() )
		return;
	TMultiMap<FString,FString>* Sec = GConfig->GetSectionPrivate( *Folder, 1, 0, AllowedIni );
	if( Sec && Sec->Num()<256 )
	{
		Sec->AddUnique( TEXT("Allow"), Key );
		GConfig->Flush( 0, AllowedIni );
	}
	unguard;
}

// The name a config file has in an origin's folder, from a name as script or the engine gave it.
static FString NoIni( const FString& Name )
{
	return Name.Right(4).Caps()==TEXT(".INI") ? Name.LeftChop(4) : Name;
}

static FString IniName( const TCHAR* Filename )
{
	FString Name = NoIni( Filename && *Filename ? Filename : TEXT("System") );
	if( Name==NoIni(GIni) )
		return TEXT("System");
	if( Name==NoIni(GUserIni) )
		return TEXT("User");
	INT Slash = Max( Name.InStr(TEXT("\\"),1), Name.InStr(TEXT("/"),1) );
	if( Slash>=0 )
		Name = Name.Mid( Slash+1 );
	return appIsBareFileName(*Name) ? Name : FString(TEXT("_"));
}

FString GSandboxIni( const TCHAR* Filename )
{
	guard(GSandboxIni);
	if( !GOriginDir.Len() )
		GSandboxEnter( TEXT(""), 0 );
	FString Path = GOriginDir + IniName( Filename ) + TEXT(".ini");
	if( GOriginFiles.FindItemIndex(Path)==INDEX_NONE )
	{
		new(GOriginFiles)FString( Path );
		if( !GOriginSaves || GOriginFiles.Num()>32 || GFileManager->FileSize(*Path)>MaxOriginIni )
			GConfig->Detach( *Path );
	}
	return Path;
	unguard;
}

void GSandboxIniWritten( const TCHAR* Path )
{
	guard(GSandboxIniWritten);
	TArray<FString> Sections;
	GConfig->GetSectionNames( Sections, Path );
	INT Size = 0;
	for( INT i=0; i<Sections.Num(); i++ )
	{
		Size += Sections(i).Len() + 4;
		if( TMultiMap<FString,FString>* Sec = GConfig->GetSectionPrivate( *Sections(i), 0, 1, Path ) )
			for( TMultiMap<FString,FString>::TIterator It(*Sec); It; ++It )
				Size += It.Key().Len() + It.Value().Len() + 3;
	}
	// Script still reads back what it wrote, the file just stays as it was.
	if( Size>MaxOriginIni )
		GConfig->Detach( Path );
	unguard;
}
