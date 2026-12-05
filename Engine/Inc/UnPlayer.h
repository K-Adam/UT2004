/*=============================================================================
	UnPlayer.h: Unreal player class.
	Copyright 1997-1999 Epic Games, Inc. All Rights Reserved.

	Revision history:
		* Created by Tim Sweeney
=============================================================================*/

#pragma pack(push,4)

/*-----------------------------------------------------------------------------
	UPlayer.
-----------------------------------------------------------------------------*/

//
// A player, the base class of UViewport (local players) and UNetConnection (remote players).
//
class ENGINE_API UPlayer : public UObject, public FOutputDevice, public FExec
{
	DECLARE_ABSTRACT_CLASS(UPlayer,UObject,CLASS_Transient|CLASS_Config,Engine)

	// Objects.
	APlayerController*	Actor;
	APlayerController*	OldActor;		// for debugging
	UInteraction*		Console;
	
	BITFIELD		bWindowsMouseAvailable:1;
	BITFIELD		bShowWindowsMouse:1;
	FLOAT			WindowsMouseX;
	FLOAT			WindowsMouseY;
	INT				CurrentVoiceBandwidth, CurrentNetSpeed, ConfiguredInternetSpeed, ConfiguredLanSpeed;
	BYTE			SelectedCursor;

	class UInteractionMaster*	InteractionMaster;
    TArrayNoInit<class UInteraction*> LocalInteractions;
	
	class UBaseGUIController* GUIController;

	// Constructor.
	UPlayer();

	// UObject interface.
	void Serialize( FArchive& Ar );
	void Destroy();

	// FExec interface.
	UBOOL Exec( const TCHAR* Cmd, FOutputDevice& Ar );

	// The exec functions of the player's script objects, in the order Exec tries them, without the engine's commands.
	UBOOL ScriptExec( const TCHAR* Cmd, FOutputDevice& Ar );
private:
	UBOOL ActorExec( const TCHAR* Cmd, FOutputDevice& Ar );
	UBOOL InteractionExec( const TCHAR* Cmd, FOutputDevice& Ar );
public:

	// UPlayer interface.
	virtual void ReadInput( FLOAT DeltaSeconds )=0;
};

#pragma pack(pop)


/*-----------------------------------------------------------------------------
	The End.
-----------------------------------------------------------------------------*/

