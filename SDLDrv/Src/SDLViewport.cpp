/*=============================================================================
	SDLViewport.cpp: USDLViewport code.
	Copyright 2002 Epic Games, Inc. All Rights Reserved.

        SDL website: http://www.libsdl.org/
=============================================================================*/

#include <stdlib.h>
#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#endif
#include <errno.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <fcntl.h>
#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#include <emscripten/html5.h>
#endif

#include "GamepadMotion.hpp"
#include "SDLDrv.h"

// Duplicated here for convenience.
enum EEditorMode
{
	EM_None 				= 0,	// Gameplay, editor disabled.
	EM_ViewportMove			= 1,	// Move viewport normally.
	EM_ViewportZoom			= 2,	// Move viewport with acceleration.
	EM_ActorRotate			= 5,	// Rotate actor.
	EM_ActorScale			= 8,	// Scale actor.
	EM_TexturePan			= 11,	// Pan textures.
	EM_TextureRotate		= 13,	// Rotate textures.
	EM_TextureScale			= 14,	// Scale textures.
	EM_ActorSnapScale		= 18,	// Actor snap-scale.
	EM_TexView				= 19,	// Viewing textures.
	EM_TexBrowser			= 20,	// Browsing textures.
	EM_StaticMeshBrowser	= 21,	// Browsing static meshes.
	EM_MeshView				= 22,	// Viewing mesh.
	EM_MeshBrowser			= 23,	// Browsing mesh.
	EM_BrushClip			= 24,	// Brush Clipping.
	EM_VertexEdit			= 25,	// Multiple Vertex Editing.
	EM_FaceDrag				= 26,	// Face Dragging.
	EM_Polygon				= 27,	// Free hand polygon drawing
	EM_TerrainEdit			= 28,	// Terrain editing.
	EM_PrefabBrowser		= 29,	// Browsing prefabs.
	EM_Matinee				= 30,	// Movie editing.
	EM_EyeDropper			= 31,	// Eyedropper
	EM_Animation			= 32,	// Viewing Animation
	EM_FindActor			= 33,	// Find Actor
	EM_MaterialEditor		= 34,	// Material editor
	EM_Geometry				= 35,	// Geometry editing mode
	EM_NewCameraMove		= 50,
};

/*-----------------------------------------------------------------------------
	Gamepad aim shaping.
-----------------------------------------------------------------------------*/

// Scaled radial dead zone and response curve on the stick vector. A per axis dead zone or curve would
// pull diagonals toward the axes. Input is -1 to 1, output -0.5 to 0.5 as the ini binds expect.
// Returns the deflection past the dead zone, before the curve.
static FLOAT ShapeStick( FLOAT& X, FLOAT& Y, FLOAT DeadZone, FLOAT Exponent )
{
	FLOAT Length = appSqrt( X*X + Y*Y );
	FLOAT Deflection = Length > DeadZone ? Min( (Length - DeadZone) / (1.f - DeadZone), 1.f ) : 0.f;
	FLOAT Scale = Deflection > 0.f ? 0.5f * appPow( Deflection, Exponent ) / Length : 0.f;
	X *= Scale;
	Y *= Scale;
	return Deflection;
}

// Gyro aim after GyroWiki: GamepadMotionHelpers calibrates the bias and finds gravity for player space yaw,
// soft tiered smoothing removes hand jitter below SmoothThreshold without lagging real turns.
static GamepadMotion Motion;
static SDL_JoystickID GyroPad;
static Uint64 GyroTime;
static FLOAT GyroAccel[3];
static FLOAT GyroYaw, GyroPitch;
static FLOAT SmoothX, SmoothY;

static void SmoothGyro( FLOAT& X, FLOAT& Y, FLOAT DeltaTime )
{
	const FLOAT SmoothThreshold = 5.f, SmoothTime = 0.03f;
	FLOAT Direct = Clamp<FLOAT>( (appSqrt( X*X + Y*Y ) - 0.5f * SmoothThreshold) / (0.5f * SmoothThreshold), 0.f, 1.f );
	FLOAT Blend = 1.f - appExp( -DeltaTime / SmoothTime );
	SmoothX += (X * (1.f - Direct) - SmoothX) * Blend;
	SmoothY += (Y * (1.f - Direct) - SmoothY) * Blend;
	X = X * Direct + SmoothX;
	Y = Y * Direct + SmoothY;
}

// Collects the turn in degrees until UpdateInput sends it. Every sample counts, pads report up to 1000 per second.
// Source is the pad, or 0 for the device's own sensors.
static void ProcessGyro( SDL_JoystickID Source, SDL_SensorType Type, Uint64 SensorTime, Uint64 EventTime, const float* Data )
{
	Uint64 Time = SensorTime ? SensorTime : EventTime;
	if( Source != GyroPad )
	{
		GyroPad = Source;
		GyroTime = 0;
		GyroAccel[0] = GyroAccel[1] = GyroAccel[2] = 0.f;
		Motion.Reset();
		Motion.ResetContinuousCalibration();
		Motion.SetCalibrationMode( GamepadMotionHelpers::Stillness );
	}
	if( Type == SDL_SENSOR_ACCEL )
	{
		for( INT i=0; i<3; i++ )
			GyroAccel[i] = Data[i] / SDL_STANDARD_GRAVITY;
		return;
	}
	if( Type != SDL_SENSOR_GYRO )
		return;
	FLOAT DeltaTime = GyroTime ? (FLOAT)(Time - GyroTime) * 1e-9f : 0.f;
	// SDL's Android sensor thread stamps all samples of one wakeup alike, each still is one 60 Hz period.
	if( !Source && Time == GyroTime )
		DeltaTime = 1.f / 60.f;
	GyroTime = Time;
	// The first sample, and the first after the sensor was off, has no interval.
	if( DeltaTime <= 0.f || DeltaTime > 0.1f || (!GyroAccel[0] && !GyroAccel[1] && !GyroAccel[2]) )
		return;
	const FLOAT ToDegrees = 180.f / PI;
	Motion.ProcessMotion( Data[0] * ToDegrees, Data[1] * ToDegrees, Data[2] * ToDegrees, GyroAccel[0], GyroAccel[1], GyroAccel[2], DeltaTime );
	FLOAT Pitch, Yaw;
	Motion.GetPlayerSpaceGyro( Pitch, Yaw, 2.f );
	SmoothGyro( Yaw, Pitch, DeltaTime );
	// SDL rotations are counterclockwise, Unreal yaw turns right.
	GyroYaw -= Yaw * DeltaTime;
	GyroPitch += Pitch * DeltaTime;
}

// Device sensors report in the screen's natural orientation, pads in the landscape one they are held in.
static void ProcessDeviceGyro( const SDL_SensorEvent& Event, SDL_Window* Window )
{
	// Counterclockwise quarter turns from portrait, indexed by SDL_DisplayOrientation.
	static const INT Turns[] = { 0, 1, 3, 0, 2 };
	SDL_DisplayID Display = SDL_GetDisplayForWindow( Window );
	INT Turn = (Turns[SDL_GetCurrentDisplayOrientation( Display )] - Turns[SDL_GetNaturalDisplayOrientation( Display )]) & 3;
	float Data[3] = { Event.data[0], Event.data[1], Event.data[2] };
	for( INT i=0; i<Turn; i++ )
	{
		float X = Data[0];
		Data[0] = -Data[1];
		Data[1] = X;
	}
	ProcessGyro( 0, SDL_GetSensorTypeForID( Event.which ), Event.sensor_timestamp, Event.timestamp, Data );
}


/*-----------------------------------------------------------------------------
	Class implementation.
-----------------------------------------------------------------------------*/

IMPLEMENT_CLASS(USDLViewport);

//
// EInputKey mirrors Windows virtual keys. Printable keys follow the layout like VK codes do,
// the rest follow their physical position.
//
static EInputKey KeyFromSDL( SDL_Keycode Key, SDL_Scancode Scancode )
{
	if( Key >= SDLK_A && Key <= SDLK_Z )
		return (EInputKey)(IK_A + Key - SDLK_A);
	if( Key >= SDLK_0 && Key <= SDLK_9 )
		return (EInputKey)(IK_0 + Key - SDLK_0);
	switch( Key )
	{
		case SDLK_SPACE:		return IK_Space;
		case SDLK_GRAVE:		return IK_Tilde;
		case SDLK_APOSTROPHE:	return IK_SingleQuote;
		case SDLK_SEMICOLON:	return IK_Semicolon;
		case SDLK_COMMA:		return IK_Comma;
		case SDLK_PERIOD:		return IK_Period;
		case SDLK_SLASH:		return IK_Slash;
		case SDLK_BACKSLASH:	return IK_Backslash;
		case SDLK_LEFTBRACKET:	return IK_LeftBracket;
		case SDLK_RIGHTBRACKET:	return IK_RightBracket;
		case SDLK_MINUS:		return IK_Minus;
		case SDLK_EQUALS:		return IK_Equals;
	}
	if( Scancode >= SDL_SCANCODE_F1 && Scancode <= SDL_SCANCODE_F12 )
		return (EInputKey)(IK_F1 + Scancode - SDL_SCANCODE_F1);
	if( Scancode >= SDL_SCANCODE_F13 && Scancode <= SDL_SCANCODE_F24 )
		return (EInputKey)(IK_F13 + Scancode - SDL_SCANCODE_F13);
	if( Scancode >= SDL_SCANCODE_KP_1 && Scancode <= SDL_SCANCODE_KP_9 )
		return (EInputKey)(IK_NumPad1 + Scancode - SDL_SCANCODE_KP_1);
	switch( Scancode )
	{
		case SDL_SCANCODE_BACKSPACE:	return IK_Backspace;
		case SDL_SCANCODE_TAB:			return IK_Tab;
		case SDL_SCANCODE_RETURN:
		case SDL_SCANCODE_KP_ENTER:		return IK_Enter;
		case SDL_SCANCODE_PAUSE:		return IK_Pause;
		case SDL_SCANCODE_ESCAPE:
		case SDL_SCANCODE_AC_BACK:		return IK_Escape;
		case SDL_SCANCODE_DELETE:		return IK_Delete;
		case SDL_SCANCODE_INSERT:		return IK_Insert;
		case SDL_SCANCODE_PRINTSCREEN:	return IK_PrintScrn;
		case SDL_SCANCODE_LSHIFT:
		case SDL_SCANCODE_RSHIFT:		return IK_Shift;
		case SDL_SCANCODE_LCTRL:
		case SDL_SCANCODE_RCTRL:		return IK_Ctrl;
		case SDL_SCANCODE_LALT:
		case SDL_SCANCODE_RALT:			return IK_Alt;
		case SDL_SCANCODE_LGUI:
		case SDL_SCANCODE_RGUI:			return IK_F24;
		// The console key on layouts where it does not type a backquote.
		case SDL_SCANCODE_GRAVE:		return IK_Tilde;
		// Punctuation positions on layouts where they type other characters, like VK_OEM keys.
		case SDL_SCANCODE_APOSTROPHE:	return IK_SingleQuote;
		case SDL_SCANCODE_SEMICOLON:	return IK_Semicolon;
		case SDL_SCANCODE_COMMA:		return IK_Comma;
		case SDL_SCANCODE_PERIOD:		return IK_Period;
		case SDL_SCANCODE_SLASH:		return IK_Slash;
		case SDL_SCANCODE_BACKSLASH:	return IK_Backslash;
		case SDL_SCANCODE_LEFTBRACKET:	return IK_LeftBracket;
		case SDL_SCANCODE_RIGHTBRACKET:	return IK_RightBracket;
		case SDL_SCANCODE_MINUS:		return IK_Minus;
		case SDL_SCANCODE_EQUALS:		return IK_Equals;
		case SDL_SCANCODE_NONUSBACKSLASH:	return IK_UnknownE2;
		case SDL_SCANCODE_HOME:			return IK_Home;
		case SDL_SCANCODE_END:			return IK_End;
		case SDL_SCANCODE_PAGEUP:		return IK_PageUp;
		case SDL_SCANCODE_PAGEDOWN:		return IK_PageDown;
		case SDL_SCANCODE_LEFT:			return IK_Left;
		case SDL_SCANCODE_RIGHT:		return IK_Right;
		case SDL_SCANCODE_UP:			return IK_Up;
		case SDL_SCANCODE_DOWN:			return IK_Down;
		case SDL_SCANCODE_KP_0:			return IK_NumPad0;
		case SDL_SCANCODE_KP_MULTIPLY:	return IK_GreyStar;
		case SDL_SCANCODE_KP_PLUS:		return IK_GreyPlus;
		case SDL_SCANCODE_KP_EQUALS:	return IK_Separator;
		case SDL_SCANCODE_KP_MINUS:		return IK_GreyMinus;
		case SDL_SCANCODE_KP_PERIOD:	return IK_NumPadPeriod;
		case SDL_SCANCODE_KP_DIVIDE:	return IK_GreySlash;
		case SDL_SCANCODE_NUMLOCKCLEAR:	return IK_NumLock;
		case SDL_SCANCODE_CAPSLOCK:		return IK_CapsLock;
		case SDL_SCANCODE_SCROLLLOCK:	return IK_ScrollLock;
		default:						return IK_None;
	}
}

/*-----------------------------------------------------------------------------
	USDLViewport Init/Exit.
-----------------------------------------------------------------------------*/

//
// Constructor.
//
USDLViewport::USDLViewport()
:	UViewport()
{
	guard(USDLViewport::USDLViewport);

	FullscreenOnly = 0;
	TextToSpeechObject = -1;
	ColorBytes = 4;
	debugf( TEXT("Created and initialized a new SDL viewport.") );

	unguard;
}

// Drivers don't link XInterface, so its fields are looked up by name.
static UBOOL BoolField( UObject* Object, const TCHAR* Name )
{
	UBoolProperty* Prop = FindField<UBoolProperty>( Object->GetClass(), Name );
	return Prop && (*(BITFIELD*)((BYTE*)Object + Prop->Offset) & Prop->BitMask);
}

static UObject* ObjectField( UObject* Object, const TCHAR* Name )
{
	UObjectProperty* Prop = Object ? FindField<UObjectProperty>( Object->GetClass(), Name ) : NULL;
	return Prop ? *(UObject**)((BYTE*)Object + Prop->Offset) : NULL;
}

// The GUI's focused control when it is an editable GUIEditBox.
static UObject* FocusedEditBox( UObject* GUIController )
{
	static UClass* EditBox = FindObject<UClass>( ANY_PACKAGE, TEXT("GUIEditBox") );
	UObject* Control = ObjectField( GUIController, TEXT("FocusedControl") );
	return EditBox && Control && Control->IsA(EditBox) && !BoolField( Control, TEXT("bReadOnly") ) ? Control : NULL;
}

#if __SWITCH__
bool SwitchKeyboard( const char* Text, bool Masked, char* Out, size_t OutSize );
#endif

//
// The Switch types into the focused edit box in the system keyboard. SDL's text input shows the inline
// keyboard there, which keeps the controllers after it closes.
//
UBOOL USDLViewport::EditInKeyboard( UBOOL Tapped )
{
#if __SWITCH__
	UObject* Box = FocusedEditBox( GUIController );
	// A tap beside the box leaves it focused.
	if( Tapped && ObjectField( GUIController, TEXT("ActiveControl") ) != Box )
		return 0;
	UStrProperty* TextProp = Box ? FindField<UStrProperty>( Box->GetClass(), TEXT("TextStr") ) : NULL;
	UFunction* SetText = Box ? Box->FindFunction( FName( TEXT("SetText") ) ) : NULL;
	if( !TextProp || !SetText )
		return 0;
	char Text[2048];
	if( SwitchKeyboard( appToUtf8( **(FString*)((BYTE*)Box + TextProp->Offset) ).GetTypedData(), BoolField( Box, TEXT("bMaskText") ), Text, sizeof(Text) ) )
	{
		// Typed rather than set, so the box filters it as it would keys.
		FString Empty;
		Box->ProcessEvent( SetText, &Empty );
		TypeText( Text );
		// The keyboard's OK is the Enter that sends chat lines.
		CauseInputEvent( IK_Enter, IST_Press );
		CauseInputEvent( IK_Enter, IST_Release );
	}
	return 1;
#else
	return 0;
#endif
}

//
// The seat count of the vehicle the player is in, 0 on foot, and in Seat the one the player holds.
// Onslaught isn't linked either. Clients fill WeaponPawns in replication order, so a passenger's seat
// comes from the bone its gun sits on, which follows the server's PassengerWeapons numbering.
//
INT USDLViewport::VehicleSeats( INT& Seat )
{
	Seat = 1;
	APawn* Pawn = Actor ? Actor->Pawn : NULL;
	if( !Pawn || !Pawn->IsA(AVehicle::StaticClass()) )
		return 0;
	UObjectProperty* BaseProp = FindField<UObjectProperty>( Pawn->GetClass(), TEXT("VehicleBase") );
	UObject* Base = BaseProp ? *(UObject**)((BYTE*)Pawn + BaseProp->Offset) : NULL;
	UObject* Vehicle = Base ? Base : Pawn;
	UArrayProperty* Seats = FindField<UArrayProperty>( Vehicle->GetClass(), TEXT("PassengerWeapons") );
	UStructProperty* Inner = Seats ? Cast<UStructProperty>( Seats->Inner ) : NULL;
	if( !Inner )
		return 1;
	FArray* Array = (FArray*)((BYTE*)Vehicle + Seats->Offset);
	UObjectProperty* GunProp = Base ? FindField<UObjectProperty>( Pawn->GetClass(), TEXT("Gun") ) : NULL;
	AActor* Gun = GunProp ? Cast<AActor>( *(UObject**)((BYTE*)Pawn + GunProp->Offset) ) : NULL;
	UNameProperty* Bone = FindField<UNameProperty>( Inner->Struct, TEXT("WeaponBone") );
	if( Gun && Bone )
		for( INT i=0; i<Array->Num(); i++ )
			if( *(FName*)((BYTE*)Array->GetData() + i * Inner->ElementSize + Bone->Offset) == Gun->AttachmentBone )
				Seat = i + 2;
	return Array->Num() + 1;
}

/*-----------------------------------------------------------------------------
	Voice channel hold.
-----------------------------------------------------------------------------*/

static FString VoiceRoomTitle( AVoiceChatRoom* Room )
{
	struct { FString ReturnValue; } Parms;
	if( Room )
		Room->ProcessEvent( Room->FindFunctionChecked( FName(TEXT("GetTitle")) ), &Parms );
	return Parms.ReturnValue;
}

FString USDLViewport::VoiceChannel()
{
	FString Active = VoiceRoomTitle( Actor->ActiveRoom );
	if( VoiceAskedTime > 0.0 && appSeconds() - VoiceAskedTime < 3.0 && Active != VoiceAsked )
		return VoiceAsked;
	VoiceAskedTime = 0.0;
	return Active;
}

// Speak toggles, so Result is what the server's active channel becomes.
void USDLViewport::VoiceSpeak( const FString& Title, const FString& Result )
{
	Exec( *FString::Printf( TEXT("Speak %s"), *Title ), *GLog );
	VoiceAsked = Result;
	VoiceAskedTime = appSeconds();
}

// The level clock starts over on a new map, where a new controller may reuse the old one's address.
UBOOL USDLViewport::VoiceSameGame()
{
	return Actor && Actor == VoicePC && Actor->Level && Actor->Level->TimeSeconds >= VoiceLevelTime;
}

// The hold ends whenever bVoiceTalk drops, also when a menu or the console resets input before the key's release.
void USDLViewport::UpdateVoice()
{
	if( !VoiceHolding || (VoiceSameGame() && Actor->bVoiceTalk) )
		return;
	VoiceHolding = 0;
	if( !VoiceSameGame() )
		return;
	FString Current = VoiceChannel();
	if( VoicePrev.Len() && Current != VoicePrev )
		VoiceSpeak( VoicePrev, VoicePrev );
	else if( !VoicePrev.Len() && Current.Len() )
		VoiceSpeak( Current, TEXT("") );
}

/*-----------------------------------------------------------------------------
	Weapon wheel.
-----------------------------------------------------------------------------*/

static const INT WheelMaxWeapons = 32;
static const FLOAT WheelHoldTime = 0.25f;
static const FLOAT WheelOpenTime = 0.12f;
static const FLOAT WheelPickTime = 0.08f;

static INT WheelOrder( AWeapon* W )
{
	return (W->InventoryGroup ? W->InventoryGroup : 10) * 256 + W->GroupOffset;
}

//
// The weapons the wheel offers, in the HUD weapon bar's order with group 0 last.
//
static INT CollectWheelWeapons( APlayerController* PC, AWeapon** List )
{
	APawn* Pawn = PC ? PC->Pawn : NULL;
	if( !Pawn )
		return 0;
	INT Count = 0, Guard = 0;
	for( AInventory* Inv = Pawn->Inventory; Inv && Count < WheelMaxWeapons && Guard < 1000; Inv = Inv->Inventory, Guard++ )
	{
		AWeapon* W = Cast<AWeapon>( Inv );
		if( !W || !W->IconMaterial )
			continue;
		INT j = Count++;
		for( ; j > 0 && WheelOrder( List[j-1] ) > WheelOrder( W ); j-- )
			List[j] = List[j-1];
		List[j] = W;
	}
	return Count;
}

static UBOOL WeaponHasAmmo( AWeapon* W )
{
	UFunction* F = W->FindFunction( FName(TEXT("HasAmmo")) );
	struct { UBOOL ReturnValue; } Parms = { 1 };
	if( F )
		W->ProcessEvent( F, &Parms );
	return Parms.ReturnValue;
}

void USDLViewport::UpdateWeaponWheel( SDL_Gamepad* Pad, UBOOL InMenu, FLOAT DeltaSeconds )
{
	guard(USDLViewport::UpdateWeaponWheel);
	if( WeaponWheel == WW_None )
		return;
	if( InMenu || !Actor || Actor->Pawn != WeaponWheelPawn )
	{
		WeaponWheel = WW_None;
		return;
	}
	WeaponWheelTime += DeltaSeconds;
	WeaponWheelPickTime += DeltaSeconds;
	if( WeaponWheel == WW_Held && WeaponWheelTime >= WheelHoldTime )
	{
		WeaponWheel = WW_Open;
		WeaponWheelTime = 0.f;
		// A finger on Weapon may already point at a weapon and hold still.
		VJWrite();
	}
	if( WeaponWheel != WW_Open )
		return;

	// The pick stays where the stick last pointed, so the stick can spring back before the release.
	AWeapon* Weapons[WheelMaxWeapons];
	INT Count = CollectWheelWeapons( Actor, Weapons );
	FLOAT X = SDL_GetGamepadAxis( Pad, SDL_GAMEPAD_AXIS_RIGHTX ) / 32767.f;
	FLOAT Y = SDL_GetGamepadAxis( Pad, SDL_GAMEPAD_AXIS_RIGHTY ) / 32767.f;
	if( Count && X*X + Y*Y > 0.25f )
	{
		FLOAT Angle = appAtan2( X, -Y );
		if( Angle < 0.f )
			Angle += 2.f * PI;
		AWeapon* W = Weapons[appFloor( Angle / (2.f * PI / Count) + 0.5f ) % Count];
		if( W != WeaponWheelPick && WeaponHasAmmo( W ) )
		{
			WeaponWheelPick = W;
			WeaponWheelPickTime = 0.f;
		}
	}
	unguard;
}

//
// The right shoulder let go. A short press is the tap its binding expects, after an open wheel the pick is wielded.
//
void USDLViewport::ReleaseWeaponWheel()
{
	guard(USDLViewport::ReleaseWeaponWheel);
	if( WeaponWheel == WW_Held )
	{
		CauseInputEvent( IK_Joy11, IST_Press );
		CauseInputEvent( IK_Joy11, IST_Release );
	}
	else if( WeaponWheel == WW_Open && WeaponWheelPick )
	{
		AWeapon* Weapons[WheelMaxWeapons];
		INT Count = CollectWheelWeapons( Actor, Weapons );
		INT i = 0;
		while( i < Count && Weapons[i] != WeaponWheelPick )
			i++;
		if( i < Count )
			Exec( *FString::Printf( TEXT("GETWEAPON %s"), WeaponWheelPick->GetClass()->GetPathName() ), *GLog );
	}
	WeaponWheel = WW_None;
	unguard;
}

// Phones and tablets, which type on a keyboard on the screen.
static UBOOL IsTouchDevice()
{
	return SDL_HasScreenKeyboardSupport();
}

// Console commands, names and addresses, which an on-screen keyboard would capitalize and correct.
static void StartTextInput( SDL_Window* Window )
{
	SDL_PropertiesID Props = SDL_CreateProperties();
	SDL_SetNumberProperty( Props, SDL_PROP_TEXTINPUT_CAPITALIZATION_NUMBER, SDL_CAPITALIZE_NONE );
	SDL_SetBooleanProperty( Props, SDL_PROP_TEXTINPUT_AUTOCORRECT_BOOLEAN, false );
	SDL_StartTextInputWithProperties( Window, Props );
	SDL_DestroyProperties( Props );
}

//
// Text made for a screen DesignHeight pixels high grows with the height past it, as far as the system's
// display scale, so a screen left at 100% keeps the retail sizes.
//
static FLOAT LayoutTextScale( SDL_Window* Window, INT SizeY, FLOAT DesignHeight )
{
	return Window ? Clamp( SizeY / DesignHeight, 1.f, Max( SDL_GetWindowDisplayScale( Window ), 1.f ) ) : 1.f;
}

//
// Retail layouts grow with the screen, its fonts stop at 1600x1200.
//
FLOAT USDLViewport::HUDFontScale()
{
	return LayoutTextScale( GetOuterUSDLClient()->Window, SizeY, 1200.f );
}

//
// Phone and tablet screens are dense, the menu fonts grow towards their size on a 2000 point wide screen.
// Retail rows hold their text up to about 1.5 times its size.
//
FLOAT USDLViewport::GUIFontScale( FLOAT DesignHeight )
{
	SDL_Window* Window = GetOuterUSDLClient()->Window;
	if( !Window || !IsTouchDevice() )
		return LayoutTextScale( Window, SizeY, DesignHeight );
	// The window's scale, as iOS puts its Retina factor in the pixel density and Android in the content scale.
	FLOAT Points = SizeX / Max( SDL_GetWindowDisplayScale( Window ), 1.f );
	return Clamp( 2000.f / Points, 1.f, 1.5f );
}

//
// The menus grow with the screen height, so only the larger text of a phone needs taller controls.
//
FLOAT USDLViewport::GUIControlScale()
{
	return IsTouchDevice() ? GUIFontScale() : 1.f;
}

//
// Destroy.
//
void USDLViewport::Destroy()
{
	guard(USDLViewport::Destroy);
	Super::Destroy();

	if( BlitFlags & BLIT_Temporary )
		appFree( ScreenPointer );

    if (TextToSpeechObject != -1)
    {
        close(TextToSpeechObject);
        TextToSpeechObject = -1;
    }

	unguard;
}

//
// Error shutdown.
//
void USDLViewport::ShutdownAfterError()
{
	SDL_Quit();
	Super::ShutdownAfterError();
}


//
// Fullscreen and grabbed windows read raw relative motion, unless a windowed menu shows the OS cursor
// or the cursor works the on-screen controls.
//
void USDLViewport::UpdateMouseGrabState()
{
	SDL_Window* Window = GetOuterUSDLClient()->Window;
	UBOOL WasGrabbed = MouseIsGrabbed;
	SDL_SetWindowRelativeMouseMode( Window, (IsFullscreen() || WantGrab) && !WindowsMouseShown && !VJShown && !VJEditing );
	MouseIsGrabbed = SDL_GetWindowRelativeMouseMode( Window );
#if __APPLE__
	// macOS reports the cursor's jump to the window centre as the first relative motion, which would spin the view.
	if( MouseIsGrabbed && !WasGrabbed )
		SkipGrabWarp = 1;
#endif
}


/*-----------------------------------------------------------------------------
	Command line.
-----------------------------------------------------------------------------*/

//
// Command line.
//
UBOOL USDLViewport::Exec( const TCHAR* Cmd, FOutputDevice& Ar )
{
	guard(USDLViewport::Exec);
	if( UViewport::Exec( Cmd, Ar ) )
	{
		return 1;
	}
	else if( ParseCommand(&Cmd,TEXT("ENDFULLSCREEN")) )
	{
		if( BlitFlags & BLIT_Fullscreen )
			EndFullscreen();
		return 1;
	}
	else if( ParseCommand(&Cmd,TEXT("TOGGLEFULLSCREEN")) )
	{
		ToggleFullscreen();
		return 1;
	}
	else if( ParseCommand(&Cmd,TEXT("NEXTSEAT")) )
	{
		// Like the number keys in a vehicle. A taken seat refuses, so the next press moves on past it.
		INT Seat, Seats = VehicleSeats( Seat );
		if( Seats > 1 )
		{
			if( Actor->Pawn != LastSeatPawn )
			{
				LastSeatPawn = Actor->Pawn;
				LastSeat = Seat;
			}
			LastSeat = LastSeat % Seats + 1;
			if( LastSeat == Seat )
				LastSeat = LastSeat % Seats + 1;
			Exec( *FString::Printf( TEXT("SwitchWeapon %d"), LastSeat ), Ar );
		}
		return 1;
	}
	// Speak on a channel while bVoiceTalk is held, then back on the previous one. Retail's Speak turns an active channel off.
	else if( ParseCommand(&Cmd,TEXT("VOICEON")) )
	{
		FString Title;
		AVoiceChatReplicationInfo* VRI = Actor ? Actor->VoiceReplicationInfo : NULL;
		APlayerReplicationInfo* PRI = Actor ? Actor->PlayerReplicationInfo : NULL;
		INT TeamIndex = PRI && PRI->Team ? PRI->Team->TeamIndex : 0;
		// The server refuses spectators in team and public channels.
		if( ParseToken( Cmd, Title, 0 ) && VRI && VRI->bEnableVoiceChat && PRI && !PRI->bOnlySpectator && VRI->eventGetChannelIndex( Title, TeamIndex ) >= 0 )
		{
			if( !VoiceSameGame() )
			{
				VoiceHolding = 0;
				VoiceAskedTime = 0.0;
				VoicePC = Actor;
			}
			VoiceLevelTime = Actor->Level->TimeSeconds;
			FString Current = VoiceChannel();
			if( !VoiceHolding )
				VoicePrev = Current;
			VoiceHolding = 1;
			if( Current != Title )
				VoiceSpeak( Title, Title );
		}
		return 1;
	}
	// The layout editor of the on-screen controls, or the default layout back.
	else if( ParseCommand(&Cmd,TEXT("TOUCHLAYOUT")) )
	{
		if( ParseCommand(&Cmd,TEXT("RESET")) )
		{
			GetOuterUSDLClient()->VirtualJoystickLayout = TEXT("");
			GetOuterUSDLClient()->SaveConfig();
		}
		else if( !VJEditing )
			VJEditOpen();
		return 1;
	}
	else if( ParseCommand(&Cmd,TEXT("GETCURRENTRES")) )
	{
		Ar.Logf( TEXT("%ix%i"), SizeX, SizeY );
		return 1;
	}
	else if( ParseCommand(&Cmd,TEXT("GETCURRENTRENDERDEVICE")) )
	{
		Ar.Log( RenDev->GetClass()->GetPathName() );
		return 1;
	}
	else if( ParseCommand(&Cmd,TEXT("SETRES")) )
	{
		SetResolution( Cmd, 1 );
		return 1;
	}
	else if( ParseCommand(&Cmd,TEXT("TEMPSETRES")) )
	{
		SetResolution( Cmd, 0 );
		return 1;
	}

	else if( ParseCommand(&Cmd,TEXT("SETMOUSE")) )
	{
	    const TCHAR* CmdTemp = Cmd;
		INT X, Y;
		
		X = appAtoi(CmdTemp);
		
		while( appIsDigit( *CmdTemp) )
		    CmdTemp++;

		while( appIsSpace( *CmdTemp) )
		    CmdTemp++;
		    
		Y = appAtoi(CmdTemp);
		
        // Pixels, the warp takes window units.
        FLOAT Density = Max( SDL_GetWindowPixelDensity( GetOuterUSDLClient()->Window ), 1.f );
        SDL_WarpMouseInWindow( GetOuterUSDLClient()->Window, X / Density, Y / Density );
        return 1;
	}

	else if( ParseCommand(&Cmd,TEXT("TTS")) )
	{
		if( appStrcmp(Cmd,TEXT("")) != 0 )
			TextToSpeech( FString(Cmd), 1.f );
		return 1;
	}

#ifdef __ANDROID__
	// The launcher unpacks the APK's files again without the first stamp and asks for the content again without the second.
	else if( ParseCommand(&Cmd,TEXT("GAMEFILES")) )
	{
		if( ParseCommand(&Cmd,TEXT("REPAIR")) )
			GFileManager->Delete( TEXT("../../assets.stamp") );
		else if( ParseCommand(&Cmd,TEXT("CONTENT")) )
			GFileManager->Delete( TEXT("../../content.stamp") );
		else if( ParseCommand(&Cmd,TEXT("IMPORT")) )
			appSaveStringToFile( TEXT("import"), TEXT("../../import.stamp") );
		Ar.Log( TEXT("ANDROID") );
		return 1;
	}
#elif defined(__EMSCRIPTEN__)
	// The page acts once the game has exited, so the inis are saved first.
	else if( ParseCommand(&Cmd,TEXT("GAMEFILES")) )
	{
		if( ParseCommand(&Cmd,TEXT("CONTENT")) )
			EM_ASM( Module.forget = true; );
		else if( ParseCommand(&Cmd,TEXT("IMPORT")) )
			EM_ASM( Module.importing = true; );
		Ar.Log( TEXT("WEB") );
		return 1;
	}
#endif

        // vi style quit commands.
    else if ((ParseCommand(&Cmd,TEXT(":wq"))) || (ParseCommand(&Cmd,TEXT(":q!"))))
    {
        GIsRequestingExit = 1;
        return 1;
    }

	else return 0;
	unguard;
}

/*-----------------------------------------------------------------------------
	Window openining and closing.
-----------------------------------------------------------------------------*/

//
// Open this viewport's window.
//
void USDLViewport::OpenWindow( PTRINT InParentWindow, UBOOL IsTemporary, INT NewX, INT NewY, INT OpenX, INT OpenY )
{
	guard(USDLViewport::OpenWindow);

	check(Actor);
	UBOOL DoRepaint=0, DoSetActive=0;
	USDLClient* C = GetOuterUSDLClient();

    if (TextToSpeechObject == -1)
    {
        // Only the player's ini picks the file, script can change the property and keep it from the ini.
        FString TextToSpeechFile;
        GConfig->GetString( TEXT("SDLDrv.SDLClient"), TEXT("TextToSpeechFile"), TextToSpeechFile );
        if (TextToSpeechFile.Len() == 0)
            debugf(TEXT("TTS: No output filename specified."));
        else
        {
            // Please note we don't create this file...
#ifdef _WIN32
            TextToSpeechObject = _wopen(*TextToSpeechFile, O_WRONLY);
#else
            TextToSpeechObject = open(appUnixPath(*TextToSpeechFile), O_WRONLY);
#endif
            if (TextToSpeechObject != -1)
                debugf(TEXT("TTS: Opened file \"%s\" for text-to-speech output."), *TextToSpeechFile);
            else
            {
                int err = errno;
                debugf(TEXT("TTS: Couldn't open TTS file \"%s\""), *TextToSpeechFile);
                debugf(TEXT("TTS: System error is \"%s\" (%d)."), appFromAnsi(strerror(err)), err);
                if (err == ENOENT)
                {
                    debugf(TEXT("TTS: (We intentionally don't create this file if it doesn't exist!)"));
                    debugf(TEXT("TTS: Disabling Text-to-speech support..."));
                }
            }
        }
    }

	if( NewX!=INDEX_NONE )
		NewX = Align( NewX, 2 );

	// Create frame buffer.
	if( IsTemporary )
	{
		// Create in-memory data.
		BlitFlags     = BLIT_Temporary;
		ColorBytes    = 2;
		SizeX         = NewX;
		SizeY         = NewY;
		ScreenPointer = (BYTE*)appMalloc( 2 * NewX * NewY, TEXT("TemporaryViewportData") );	
		debugf( NAME_Log, TEXT("Opened temporary viewport") );
   	}

	// Create rendering device.
	if( !RenDev && !appStrcmp( GetName(), TEXT("VisibiltyViewport") ) )
		TryRenderDevice( TEXT("Editor.VisibilityRenderDevice"), NewX, NewY, 0 );
	if( !RenDev && (BlitFlags & BLIT_Temporary) )
		TryRenderDevice( TEXT("NullDrv.NullRenderDevice"), NewX, NewY, 0 );
	if( !RenDev && !GIsEditor && ParseParam(appCmdLine(),TEXT("windowed")) )
		TryRenderDevice( TEXT("ini:Engine.Engine.RenderDevice"), NewX, NewY, 0 );
	if( !RenDev )
		TryRenderDevice( TEXT("ini:Engine.Engine.RenderDevice"), NewX, NewY, GIsEditor ? 0 : C->StartupFullscreen );

	check(RenDev);
	UpdateWindowFrame();

	unguard;
}

//
// Close a viewport window.  Assumes that the viewport has been opened with
// OpenViewportWindow.  Does not affect the viewport's object, only the
// platform-specific information associated with it.
//
void USDLViewport::CloseWindow()
{
	guard(USDLViewport::CloseWindow);
    /* no-op. */
	unguard;
}

/*-----------------------------------------------------------------------------
	USDLViewport operations.
-----------------------------------------------------------------------------*/

//
// Set window position according to menu's on-top setting:
//
void USDLViewport::SetTopness()
{
	guard(USDLViewport::SetTopness);
    /* no-op. */
	unguard;
}

//
// Repaint the viewport.
//
void USDLViewport::Repaint( UBOOL Blit )
{
	guard(USDLViewport::Repaint);
	GetOuterUSDLClient()->Engine->Draw( this, Blit );
	unguard;
}

//
// Return whether fullscreen.
//
UBOOL USDLViewport::IsFullscreen()
{
	guard(USDLViewport::IsFullscreen);
	return (BlitFlags & BLIT_Fullscreen)!=0;
	unguard;
}

void USDLViewport::SetModeCursor()
{
}


void USDLViewport::SetTitleBar()
{
    TCHAR WindowName[80];
	appSnprintf( WindowName, ARRAY_COUNT(WindowName), TEXT("%s"), LocalizeGeneral("Product",appPackage()) );

	SDL_SetWindowTitle( GetOuterUSDLClient()->Window, appToAnsi(WindowName) );
}


//
// Update user viewport interface.
//
void USDLViewport::UpdateWindowFrame()
{
	guard(USDLViewport::UpdateWindowFrame);

	// If not a window, exit.
	if( !GetOuterUSDLClient()->Window || (BlitFlags&BLIT_Fullscreen) || (BlitFlags&BLIT_Temporary) || !Actor)
		return;

    SetTitleBar();

	unguard;
}

//
// The GUI reads the window cursor position when it shows the OS mouse.
//
void USDLViewport::UpdateMousePosition()
{
	// SDL reports the cursor in window units, the GUI works in viewport pixels.
	float X, Y;
	int W, H;
	SDL_GetMouseState( &X, &Y );
	if( !SDL_GetWindowSize( GetOuterUSDLClient()->Window, &W, &H ) || W <= 0 || H <= 0 )
		return;
	WindowsMouseX = X * SizeX / W;
	WindowsMouseY = Y * SizeY / H;
}

/*-----------------------------------------------------------------------------
	On-screen controls.
-----------------------------------------------------------------------------*/

// Buttons with a command run it as their default key would, held while the finger stays.
const FVJKind GVJKinds[VJK_Count] =
{
	{ TEXT("Move"),    TEXT("MOVE"),    FColor(255,255,255,0), -1, NULL, 0 },
	{ TEXT("Fire"),    TEXT("FIRE"),    FColor(230,70,60,0),    5, NULL, 1 },
	{ TEXT("Alt"),     TEXT("ALT"),     FColor(240,160,40,0),   4, NULL, 1 },
	{ TEXT("Jump"),    TEXT("JUMP"),    FColor(80,200,90,0),    0, NULL, 1 },
	// The pad's east button is bound to Duck, the west one to Use like E.
	{ TEXT("Crouch"),  TEXT("CROUCH"),  FColor(60,190,190,0),   1, NULL, 1 },
	{ TEXT("Use"),     TEXT("USE"),     FColor(70,140,230,0),   2, NULL, 0 },
	// The right shoulder and its weapon wheel.
	{ TEXT("Weapon"),  TEXT("WEAPON"),  FColor(220,200,80,0),   3, NULL, 0 },
	{ TEXT("Dodge"),   TEXT("DODGE"),   FColor(230,110,170,0), -1, NULL, 1 },
	{ TEXT("Menu"),    TEXT("MENU"),    FColor(150,150,165,0), -1, TEXT("ShowMenu"), 0 },
	{ TEXT("Chat"),    TEXT("CHAT"),    FColor(90,170,240,0),  -1, TEXT("InGameChat"), 0 },
	{ TEXT("Console"), TEXT("CONSOLE"), FColor(120,125,135,0), -1, TEXT("ConsoleToggle"), 0 },
	{ TEXT("Scores"),  TEXT("SCORES"),  FColor(200,170,90,0),  -1, TEXT("ShowScores"), 0 },
	{ TEXT("Stats"),   TEXT("STATS"),   FColor(170,130,210,0), -1, TEXT("ShowStats"), 0 },
	// Talk in that channel while held, then back to the previous one.
	{ TEXT("TeamTalk"), TEXT("TEAM TALK"), FColor(90,210,150,0), -1, TEXT("VoiceOn Team|Button bVoiceTalk"), 0 },
	{ TEXT("AllTalk"), TEXT("ALL TALK"), FColor(60,170,120,0),  -1, TEXT("VoiceOn Public|Button bVoiceTalk"), 0 },
	{ TEXT("View"),    TEXT("VIEW"),    FColor(140,180,200,0), -1, TEXT("ToggleBehindView"), 0 },
};

// The move stick bottom left, the buttons in reach of the right thumb and a second Fire for the left one.
// iOS has no back button to bring up the menu, so it gets one top left.
static const TCHAR* VJDefaultLayout = TEXT("Move 68 68 44,Fire -140 142 46,Alt -48 156 34,Jump -140 50 35,Crouch -48 80 31,Use -230 218 31,Weapon -230 128 34,Fire 130 180 32,Dodge -230 40 31")
#if UT_IOS
	TEXT(",Menu 26 298 28")
#endif
	;

//
// Reads a layout, which a server's SET can write too. Names outside GVJKinds are skipped,
// Move comes first and once, Weapon at most once, so the wheel has one finger to follow.
//
void VJParseLayout( const TCHAR* Text, TArray<FVJButton>& Buttons )
{
	Buttons.Empty();
	if( !*Text )
		Text = VJDefaultLayout;
	const TCHAR* Start = Text;
	FVJButton Move = {};
	Move.Kind = VJK_Move;
	new(Buttons) FVJButton( Move );
	UBOOL HasMove = 0, HasWeapon = 0;
	for( ;; )
	{
		while( *Text == ' ' || *Text == ',' )
			Text++;
		if( !*Text || Buttons.Num() >= VJMaxButtons )
			break;
		TCHAR Name[16];
		INT n = 0;
		for( ; *Text && *Text != ' ' && *Text != ','; Text++ )
			if( n < ARRAY_COUNT(Name) - 1 )
				Name[n++] = *Text;
		Name[n] = 0;
		FLOAT V[3];
		for( INT i=0; i<3; i++ )
		{
			while( *Text == ' ' )
				Text++;
			V[i] = appAtof( Text );
			while( *Text && *Text != ' ' && *Text != ',' )
				Text++;
		}
		while( *Text && *Text != ',' )
			Text++;
		INT Kind = 0;
		while( Kind < VJK_Count && appStricmp( Name, GVJKinds[Kind].Name ) )
			Kind++;
		if( Kind == VJK_Count || (Kind == VJK_Move && HasMove) || (Kind == VJK_Weapon && HasWeapon) )
			continue;
		FVJButton B = {};
		B.Kind = Kind;
		B.X = Clamp( V[0], -2000.f, 2000.f );
		B.Y = Clamp( V[1], 0.f, VJUnits );
		B.R = Clamp( V[2], VJMinR, VJMaxR );
		HasMove |= Kind == VJK_Move;
		HasWeapon |= Kind == VJK_Weapon;
		if( Kind == VJK_Move )
			Buttons(0) = B;
		else
			new(Buttons) FVJButton( B );
	}
	// A layout without the move stick gets it where the default has it.
	if( !HasMove && Start != VJDefaultLayout )
	{
		TArray<FVJButton> Default;
		VJParseLayout( VJDefaultLayout, Default );
		Buttons(0) = Default(0);
	}
}

// The default layout writes as empty, so it follows later changes of the default.
FString VJFormatLayout( const TArray<FVJButton>& Buttons )
{
	FString Text;
	for( INT i=0; i<Buttons.Num(); i++ )
		Text += FString::Printf( TEXT("%s%s %i %i %i"), i ? TEXT(",") : TEXT(""), GVJKinds[Buttons(i).Kind].Name, appRound( Buttons(i).X ), appRound( Buttons(i).Y ), appRound( Buttons(i).R ) );
	return appStrcmp( *Text, VJDefaultLayout ) ? Text : FString();
}

//
// The part of the screen no notch or rounded corner covers, in viewport pixels.
//
void USDLViewport::VJSafeArea( FLOAT& L, FLOAT& T, FLOAT& R, FLOAT& B )
{
	L = T = 0.f;
	R = SizeX;
	B = SizeY;
	SDL_Window* Window = GetOuterUSDLClient()->Window;
	SDL_Rect Safe;
	int W, H;
	if( Window && SDL_GetWindowSafeArea( Window, &Safe ) && Safe.w > 0 && Safe.h > 0 && SDL_GetWindowSize( Window, &W, &H ) && W > 0 && H > 0 )
	{
		L = Safe.x * SizeX / (FLOAT)W;
		T = Safe.y * SizeY / (FLOAT)H;
		R = (Safe.x + Safe.w) * SizeX / (FLOAT)W;
		B = (Safe.y + Safe.h) * SizeY / (FLOAT)H;
	}
}

//
// The edges a layout measures from. iOS keeps the notch's inset on both sides in landscape, so there the sides
// of the screen, and VJClamp keeps the buttons off the notch.
//
void USDLViewport::VJLayoutArea( FLOAT& L, FLOAT& T, FLOAT& R, FLOAT& B )
{
	VJSafeArea( L, T, R, B );
#if UT_IOS
	L = 0.f;
	R = SizeX;
#endif
}

// Keeps a button of radius R whole on the screen and its center in the safe area, with nothing under a notch but its edge.
void USDLViewport::VJClamp( FLOAT& X, FLOAT& Y, FLOAT R )
{
	FLOAT SL, ST, SR, SB;
	VJSafeArea( SL, ST, SR, SB );
	X = Clamp( X, Max( SL, R ), Max( Max( SL, R ), Min( SR, SizeX - R ) ) );
	Y = Clamp( Y, ST + R, Max( ST + R, SB - R ) );
}

//
// A button's place in pixels, kept inside the safe area. A held move stick floats where its finger went down.
//
void USDLViewport::VJPlace( const FVJButton& B, FLOAT& X, FLOAT& Y, FLOAT& R )
{
	FLOAT SL, ST, SR, SB, U = SizeY / VJUnits;
	VJLayoutArea( SL, ST, SR, SB );
	R = B.R * U;
	X = B.X >= 0.f ? SL + B.X * U : SR + B.X * U;
	Y = SB - B.Y * U;
	VJClamp( X, Y, R );
	if( B.Kind == VJK_Move && B.P.Finger )
	{
		X = VJMoveX;
		Y = VJMoveY;
	}
}

// Whether X is on the move stick's half of the screen. A saved layout measures each button from its nearer side.
UBOOL USDLViewport::VJOnMoveSide( FLOAT X )
{
	return (X < SizeX * 0.5f) == (VJButtons(0).X >= 0.f);
}

// Weapon has nothing to pick with one weapon and gives its place to SEAT in vehicles. A vehicle cannot dodge.
UBOOL USDLViewport::VJVisible( const FVJButton& B )
{
	if( B.Kind == VJK_Dodge )
		return !(Actor && Actor->Pawn && Actor->Pawn->IsA( AVehicle::StaticClass() ));
	if( B.Kind != VJK_Weapon )
		return 1;
	AWeapon* Weapons[WheelMaxWeapons];
	INT Seat;
	return CollectWheelWeapons( Actor, Weapons ) > 1 && VehicleSeats( Seat ) <= 1;
}

//
// Follows VirtualJoystickLayout, which the editor, its reset, the console and a server's SET change.
//
void USDLViewport::VJSync()
{
	const FString& Layout = GetOuterUSDLClient()->VirtualJoystickLayout;
	if( VJButtons.Num() && Layout == VJParsed )
		return;
	VJRelease();
	VJParseLayout( *Layout, VJButtons );
	VJParsed = Layout;
	VJWrite();
}

//
// Writes the held buttons to the virtual pad, several buttons of a kind hold its output together.
// SDL would write into a physical pad's driver data.
//
void USDLViewport::VJWrite()
{
	guard(USDLViewport::VJWrite);
	if( !USDLClient::VirtualPad || !VJButtons.Num() )
		return;
	SDL_Joystick* Joystick = SDL_GetGamepadJoystick( USDLClient::Gamepad );
	UBOOL Pad[6] = { 0, 0, 0, 0, 0, 0 };
	FLOAT WX = 0.f, WY = 0.f;
	for( INT i=1; i<VJButtons.Num(); i++ )
	{
		const FVJButton& B = VJButtons(i);
		if( !B.P.Finger )
			continue;
		if( GVJKinds[B.Kind].Pad >= 0 )
			Pad[GVJKinds[B.Kind].Pad] = 1;
		// Once the wheel is open the drag from where the finger went down points the look stick at it.
		if( B.Kind == VJK_Weapon && WeaponWheel == WW_Open )
		{
			WX = B.P.X - VJWheelX;
			WY = B.P.Y - VJWheelY;
		}
	}
	Pad[GVJKinds[VJK_Crouch].Pad] |= VJCrouchLatched;
	for( INT i=0; i<4; i++ )
		SDL_SetJoystickVirtualButton( Joystick, i, Pad[i] != 0 );
	SDL_SetJoystickVirtualAxis( Joystick, SDL_GAMEPAD_AXIS_LEFT_TRIGGER, Pad[4] ? SDL_JOYSTICK_AXIS_MAX : SDL_JOYSTICK_AXIS_MIN );
	SDL_SetJoystickVirtualAxis( Joystick, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, Pad[5] ? SDL_JOYSTICK_AXIS_MAX : SDL_JOYSTICK_AXIS_MIN );
	auto Stick = [&]( INT Axis, FLOAT DX, FLOAT DY, FLOAT R )
	{
		DX /= R;
		DY /= R;
		FLOAT Len = appSqrt( DX * DX + DY * DY );
		if( Len > 1.f )
		{
			DX /= Len;
			DY /= Len;
		}
		SDL_SetJoystickVirtualAxis( Joystick, Axis, (Sint16)(DX * 32767.f) );
		SDL_SetJoystickVirtualAxis( Joystick, Axis + 1, (Sint16)(DY * 32767.f) );
	};
	const FVJButton& Move = VJButtons(0);
	FLOAT CX, CY, R;
	VJPlace( Move, CX, CY, R );
	Stick( SDL_GAMEPAD_AXIS_LEFTX, Move.P.Finger ? Move.P.X - CX : 0.f, Move.P.Finger ? Move.P.Y - CY : 0.f, R );
	Stick( SDL_GAMEPAD_AXIS_RIGHTX, WX, WY, SizeY * 0.11f );
	unguard;
}

//
// Runs a button's command like its key: all of it on the press, on the release only OnRelease parts and buttons letting go.
//
void USDLViewport::VJCommand( const FVJButton& B, EInputAction Action )
{
	guard(USDLViewport::VJCommand);
	const TCHAR* Command = GVJKinds[B.Kind].Command;
	if( !Command || !Input )
		return;
	// Buttons holding the same input, like both talk buttons, let go of it with the last one lifted.
	auto HeldInput = []( const TCHAR* Cmd )
	{
		const TCHAR* Held = Cmd ? appStrfind( Cmd, TEXT("Button ") ) : NULL;
		FString Name = Held ? Held : TEXT("");
		INT Bar = Name.InStr( TEXT("|") );
		return Bar >= 0 ? Name.Left( Bar ) : Name;
	};
	FString Held = HeldInput( Command );
	if( Action == IST_Release && Held.Len() )
		for( INT i=0; i<VJButtons.Num(); i++ )
			if( VJButtons(i).P.Finger && HeldInput( GVJKinds[VJButtons(i).Kind].Command ) == Held )
				return;
	Input->SetInputAction( Action );
	Input->ExecInputCommands( Command, *GLog );
	Input->SetInputAction( IST_None );
	unguard;
}

//
// A pointer going down, moving or going up, as finger event types. Returns whether a control took it.
// Pen and touch can share finger ids, so the touch id is matched too.
//
UBOOL USDLViewport::VJPointer( SDL_TouchID Touch, SDL_FingerID Finger, Uint32 Phase, FLOAT X, FLOAT Y )
{
	guard(USDLViewport::VJPointer);
	USDLClient* Client = GetOuterUSDLClient();
	if( !VJButtons.Num() )
		return 0;
	auto Owns = [&]( const FVJPointer& P ) { return P.Finger == Finger && P.Touch == Touch; };
	// Move first, a finger can hold the stick and the Fire it went down on.
	INT i = 0;
	while( i < VJButtons.Num() && !Owns( VJButtons(i).P ) )
		i++;
	UBOOL Look = i == VJButtons.Num() && Owns( VJLook );
	if( Phase == SDL_EVENT_FINGER_DOWN && i == VJButtons.Num() && !Look )
	{
		// The topmost button, the move stick's generous grab area reaches under them.
		for( i=VJButtons.Num()-1; i>=0; i-- )
		{
			const FVJButton& B = VJButtons(i);
			FLOAT CX, CY, R;
			VJPlace( B, CX, CY, R );
			FLOAT Grab = B.Kind == VJK_Move ? R * 1.5f : R * 1.2f;
			if( !B.P.Finger && VJVisible( B ) && Square(X - CX) + Square(Y - CY) < Grab * Grab )
				break;
		}
		if( i < 0 )
		{
			for( INT t=0; t<TouchTargets.Num(); t++ )
			{
				const FTouchTarget& T = TouchTargets(t);
				if( X >= T.X1 && X < T.X2 && Y >= T.Y1 && Y < T.Y2 )
				{
					Exec( *T.Command, *GLog );
					return 1;
				}
			}
			// Free screen on the move stick's side puts a floating stick down, anywhere else turns the view.
			if( !VJButtons(0).P.Finger && VJOnMoveSide( X ) )
				i = 0;
			else if( !VJLook.Finger )
				Look = 1;
			else
				return 0;
		}
		FVJButton* B = Look ? NULL : &VJButtons(i);
		// A thumb on a Fire on the stick's side also puts the stick down, so it fires and steers at once.
		if( B && (B->Kind == VJK_Move || (B->Kind == VJK_Fire && !VJButtons(0).P.Finger && VJOnMoveSide( X ))) )
		{
			VJButtons(0).P.Touch = Touch;
			VJButtons(0).P.Finger = Finger;
			VJButtons(0).P.X = X;
			VJButtons(0).P.Y = Y;
			VJMoveX = X;
			VJMoveY = Y;
		}
		if( B && B->Kind == VJK_Crouch )
		{
			VJCrouchLatched = !VJCrouchLatched && appSeconds() - VJCrouchTime < 0.3;
			VJCrouchTime = appSeconds();
		}
		if( B && B->Kind == VJK_Dodge )
		{
			// A crouched pawn refuses to dodge.
			VJCrouchLatched = 0;
			// Retail dodging needs a direction, so it follows the move stick and goes forward when the stick rests.
			FLOAT MX = SDL_GetGamepadAxis( USDLClient::Gamepad, SDL_GAMEPAD_AXIS_LEFTX ) / 32767.f, MY = SDL_GetGamepadAxis( USDLClient::Gamepad, SDL_GAMEPAD_AXIS_LEFTY ) / 32767.f;
			UBOOL Rest = Square(MX) + Square(MY) < 0.09f, Side = !Rest && Abs(MX) > Abs(MY);
			DodgeX = Side ? (MX > 0.f ? 1.f : -1.f) : 0.f;
			DodgeY = Side ? 0.f : (Rest || MY < 0.f ? -1.f : 1.f);
			DodgeStep = 4;
		}
		if( B && B->Kind == VJK_Weapon )
		{
			VJWheelX = X;
			VJWheelY = Y;
		}
		FVJPointer& P = B ? B->P : VJLook;
		P.Touch = Touch;
		P.Finger = Finger;
		P.X = X;
		P.Y = Y;
		if( B )
			VJCommand( *B, IST_Press );
	}
	else if( i == VJButtons.Num() && !Look )
		return 0;
	FVJButton* B = Look ? NULL : &VJButtons(i);
	FVJPointer& P = B ? B->P : VJLook;
	// The look finger and fingers on buttons that look turn the view by their own movement, like a mouse.
	if( Phase == SDL_EVENT_FINGER_MOTION && (!B || GVJKinds[B->Kind].Looks) && WeaponWheel != WW_Open )
	{
		FLOAT Scale = 1000.f / SizeY * Clamp( Client->PadLookSensitivity, 0.25f, 3.f );
		CauseInputEvent( IK_MouseX, IST_Axis, (X - P.X) * Scale );
		CauseInputEvent( IK_MouseY, IST_Axis, (P.Y - Y) * Scale );
	}
	P.X = X;
	P.Y = Y;
	if( Phase != SDL_EVENT_FINGER_DOWN && Phase != SDL_EVENT_FINGER_MOTION )
	{
		P.Finger = 0;
		if( B )
			VJCommand( *B, IST_Release );
		// Lifting the stick's finger lets go of the Fire it went down on.
		if( B && B->Kind == VJK_Move )
			for( INT j=1; j<VJButtons.Num(); j++ )
				if( Owns( VJButtons(j).P ) )
					VJButtons(j).P.Finger = 0;
	}
	VJWrite();
	return 1;
	unguard;
}

//
// Turns the on-screen controls on or off, which swaps the virtual pad for a real one.
//
void USDLViewport::SwitchVirtualJoystick( UBOOL On )
{
	guard(USDLViewport::SwitchVirtualJoystick);
	GetOuterUSDLClient()->SetVirtualJoystick( On );
	// The pad block stops polling once no pad is open, so held pad keys would never release.
	PadHeld = PadReleaseSkipped = 0;
	WeaponWheel = WW_None;
	if( GUIController )
		GUIController->ResetInput();
	Input->ResetInput();
	unguard;
}

//
// A mouse or a real pad came into use. Only the Auto setting gives way to it.
//
void USDLViewport::VJStepAside()
{
	if( GetOuterUSDLClient()->VirtualJoystick != VJM_Enabled )
		SwitchVirtualJoystick( 0 );
}

void USDLViewport::AddTouchTarget( FLOAT X1, FLOAT Y1, FLOAT X2, FLOAT Y2, const TCHAR* Command )
{
	FTouchTarget* T = new(TouchTargets) FTouchTarget;
	T->X1 = X1;
	T->Y1 = Y1;
	T->X2 = X2;
	T->Y2 = Y2;
	T->Command = Command;
}

// Lets go of every control, a held command button gets its release.
void USDLViewport::VJRelease()
{
	guard(USDLViewport::VJRelease);
	VJCrouchLatched = 0;
	DodgeStep = 0;
	VJLook.Finger = 0;
	VJEditDrag.Finger = VJEditPinch.Finger = VJEditPressing.Finger = 0;
	for( INT i=0; i<VJButtons.Num(); i++ )
		if( VJButtons(i).P.Finger )
		{
			VJButtons(i).P.Finger = 0;
			VJCommand( VJButtons(i), IST_Release );
		}
	VJWrite();
	unguard;
}

// Untextured alpha blended 2D, for the overlays' shapes.
UMaterial* WhiteBlend()
{
	static FSolidColorTexture WhiteTexture( FColor(255,255,255,255) );
	DECLARE_STATIC_UOBJECT( UProxyBitmapMaterial, WhiteMaterial, { WhiteMaterial->SetTextureInterface(&WhiteTexture); } );
	DECLARE_STATIC_UOBJECT( UFinalBlend, Blend, { Blend->FrameBufferBlending = FB_AlphaBlend; Blend->Material = WhiteMaterial; Blend->ZWrite = 0; Blend->ZTest = 0; } );
	return Blend;
}

void DrawDisc( FCanvasUtil* CU, UMaterial* Material, FLOAT X, FLOAT Y, FLOAT R, FColor Color )
{
	const INT Segments = 40;
	Color = Color.RenderColor();
	CU->BeginPrimitive( PT_TriangleList, Material );
	for( INT i=0; i<Segments; i++ )
	{
		FLOAT A0 = 2.f * PI * i / Segments, A1 = 2.f * PI * (i + 1) / Segments;
		new(CU->Vertices) FCanvasVertex( FVector(X, Y, 0), Color, 0.f, 0.f );
		new(CU->Vertices) FCanvasVertex( FVector(X + appCos(A0) * R, Y + appSin(A0) * R, 0), Color, 0.f, 0.f );
		new(CU->Vertices) FCanvasVertex( FVector(X + appCos(A1) * R, Y + appSin(A1) * R, 0), Color, 0.f, 0.f );
	}
	CU->NumPrimitives += Segments;
}

static FColor VJFade( FColor C, FLOAT Opacity )
{
	C.A = (BYTE)Min( appRound( C.A * Opacity ), 255 );
	return C;
}

//
// One control: the move stick as a ring with its knob, a button as a disc in its colour. Opacity scales the alpha.
//
void USDLViewport::VJDrawButton( FCanvasUtil* CU, BYTE Kind, FLOAT X, FLOAT Y, FLOAT R, UBOOL Held, FLOAT Opacity )
{
	UMaterial* White = WhiteBlend();
	auto Fade = [Opacity]( FColor C ) { return VJFade( C, Opacity ); };
	if( Kind == VJK_Move )
	{
		FLOAT KX = 0.f, KY = 0.f;
		if( Held && VJShown && USDLClient::Gamepad )
		{
			KX = SDL_GetGamepadAxis( USDLClient::Gamepad, SDL_GAMEPAD_AXIS_LEFTX ) / 32767.f;
			KY = SDL_GetGamepadAxis( USDLClient::Gamepad, SDL_GAMEPAD_AXIS_LEFTY ) / 32767.f;
		}
		DrawDisc( CU, White, X, Y, R, Fade( FColor(255,255,255,40) ) );
		DrawDisc( CU, White, X, Y, R * 0.94f, Fade( FColor(0,0,0,70) ) );
		DrawDisc( CU, White, X + KX * R, Y + KY * R, R * 0.45f, Fade( FColor(255,255,255,Held ? 170 : 100) ) );
		return;
	}
	FColor Tint = GVJKinds[Kind].Tint;
	Tint.A = Held ? 190 : 110;
	DrawDisc( CU, White, X, Y, R, Fade( Tint ) );
}

// The caption centred on a button, smaller where it would not fit.
void USDLViewport::VJDrawCaption( UFont* Font, const TCHAR* Caption, FLOAT X, FLOAT Y, FLOAT R )
{
	FLOAT XL, YL;
	Canvas->ClippedStrLen( Font, 1.f, 1.f, XL, YL, Caption );
	FLOAT Scale = XL > R * 1.8f ? R * 1.8f / XL : 1.f;
	Canvas->CurX = X - XL * Scale * 0.5f;
	Canvas->CurY = Y - YL * Scale * 0.5f;
	Canvas->ClippedPrint( Font, Scale, Scale, 0, Caption );
}

//
// Draws the on-screen controls. Alpha blended 2D drawn before the view model stays out of the world's post processing.
//
void USDLViewport::RenderOverlay()
{
	guard(USDLViewport::RenderOverlay);
	if( !VJShown || !Canvas->pCanvasUtil )
		return;

	FLOAT Opacity = Clamp( GetOuterUSDLClient()->VirtualJoystickOpacity, 0.2f, 2.f );
	FCanvasUtil* CU = Canvas->pCanvasUtil;
	for( INT i=0; i<VJButtons.Num(); i++ )
	{
		const FVJButton& B = VJButtons(i);
		FLOAT X, Y, R;
		VJPlace( B, X, Y, R );
		if( VJVisible( B ) )
			VJDrawButton( CU, B.Kind, X, Y, R, B.P.Finger != 0 || (B.Kind == VJK_Crouch && VJCrouchLatched), Opacity );
	}

	Canvas->Style = STY_Alpha;
	Canvas->Color = VJFade( FColor( 255, 255, 255, 220 ), Opacity );
	INT Seat;
	UBOOL Seats = VehicleSeats( Seat ) > 1;
	for( INT i=1; i<VJButtons.Num(); i++ )
	{
		const FVJButton& B = VJButtons(i);
		FLOAT X, Y, R;
		VJPlace( B, X, Y, R );
		if( VJVisible( B ) )
			VJDrawCaption( Canvas->SmallFont, GVJKinds[B.Kind].Caption, X, Y, R );
		else if( B.Kind == VJK_Weapon && Seats )
		{
			DrawDisc( CU, WhiteBlend(), X, Y, R, VJFade( FColor( 170, 90, 220, 110 ), Opacity ) );
			VJDrawCaption( Canvas->SmallFont, TEXT("SEAT"), X, Y, R );
			AddTouchTarget( X - R, Y - R, X + R, Y + R, TEXT("NEXTSEAT") );
		}
	}
	CU->Flush();
	// The HUD expects the canvas as Update left it.
	Canvas->eventReset();
	unguard;
}

//
// A band of a ring between angles A0 and A1, clockwise from the top. Gap pixels come off each side,
// so neighbouring bands are split by gaps of even width.
//
void DrawRingSector( FCanvasUtil* CU, UMaterial* Material, FLOAT X, FLOAT Y, FLOAT R0, FLOAT R1, FLOAT A0, FLOAT A1, FLOAT Gap, FColor Color )
{
	FLOAT I0 = A0 + Gap * 0.5f / R0, I1 = A1 - Gap * 0.5f / R0, O0 = A0 + Gap * 0.5f / R1, O1 = A1 - Gap * 0.5f / R1;
	if( I1 <= I0 )
		return;
	const INT Steps = Max( 1, appCeil( (A1 - A0) / (4.f * PI / 180.f) ) );
	Color = Color.RenderColor();
	CU->BeginPrimitive( PT_TriangleList, Material );
	for( INT i=0; i<Steps; i++ )
	{
		FLOAT T0 = (FLOAT)i / Steps, T1 = (FLOAT)(i + 1) / Steps;
		FLOAT In0 = Lerp( I0, I1, T0 ), In1 = Lerp( I0, I1, T1 ), Out0 = Lerp( O0, O1, T0 ), Out1 = Lerp( O0, O1, T1 );
		FVector P[4] =
		{
			FVector( X + appSin(In0) * R0, Y - appCos(In0) * R0, 0 ),
			FVector( X + appSin(In1) * R0, Y - appCos(In1) * R0, 0 ),
			FVector( X + appSin(Out0) * R1, Y - appCos(Out0) * R1, 0 ),
			FVector( X + appSin(Out1) * R1, Y - appCos(Out1) * R1, 0 ),
		};
		static const INT Order[6] = { 0, 2, 3, 0, 3, 1 };
		for( INT j=0; j<6; j++ )
			new(CU->Vertices) FCanvasVertex( P[Order[j]], Color, 0.f, 0.f );
	}
	CU->NumPrimitives += Steps * 2;
}

static FLOAT EaseOut( FLOAT T )
{
	return 1.f - Square( 1.f - Clamp( T, 0.f, 1.f ) );
}

static FColor MixColor( FColor A, FColor B, FLOAT T )
{
	return FColor( A.Plane() * (1.f - T) + B.Plane() * T );
}

// The HUD's own font for weapon names, sized for the screen.
static UFont* HUDMediumFont( UCanvas* Canvas, AHUD* HUD )
{
	UFunction* F = HUD ? HUD->FindFunction( FName(TEXT("GetMediumFontFor")) ) : NULL;
	struct { UCanvas* Canvas; UFont* ReturnValue; } Parms = { Canvas, NULL };
	if( F )
		HUD->ProcessEvent( F, &Parms );
	return Parms.ReturnValue ? Parms.ReturnValue : Canvas->MedFont;
}

void USDLViewport::RenderHUDOverlay()
{
	guard(USDLViewport::RenderHUDOverlay);
	if( WeaponWheel != WW_Open || !Canvas->pCanvasUtil )
		return;
	AWeapon* Weapons[WheelMaxWeapons];
	INT Count = CollectWheelWeapons( Actor, Weapons );
	if( !Count )
		return;
	APawn* Pawn = Actor->Pawn;
	AWeapon* Current = Pawn->PendingWeapon ? Pawn->PendingWeapon : Pawn->Weapon;

	FLOAT Open = EaseOut( WeaponWheelTime / WheelOpenTime ), PickIn = EaseOut( WeaponWheelPickTime / WheelPickTime );
	FLOAT CX = SizeX * 0.5f, CY = SizeY * 0.5f;
	FLOAT R1 = SizeY * 0.34f * (0.9f + 0.1f * Open), R0 = R1 * 0.5f, Gap = SizeY * 0.007f;
	FLOAT Step = 2.f * PI / Count;
	const FColor Glass( 16, 18, 22, appRound(160 * Open) );
	const FColor Accent( 255, 160, 0, appRound(210 * Open) );

	FCanvasUtil* CU = Canvas->pCanvasUtil;
	UMaterial* White = WhiteBlend();
	DrawDisc( CU, White, CX, CY, R0 - Gap, FColor(16, 18, 22, appRound(200 * Open)) );
	FLOAT Outer[WheelMaxWeapons];
	// A vehicle can wield a weapon the wheel does not list, its name would only confuse.
	AWeapon* Named = NULL;
	for( INT i=0; i<Count; i++ )
	{
		UBOOL Picked = Weapons[i] == WeaponWheelPick;
		FLOAT Grow = Picked ? PickIn : 0.f;
		Outer[i] = R1 * (1.f + 0.06f * Grow);
		DrawRingSector( CU, White, CX, CY, R0, Outer[i], (i - 0.5f) * Step, (i + 0.5f) * Step, Gap, MixColor( Glass, Accent, Grow ) );
		if( Weapons[i] == Current )
			DrawRingSector( CU, White, CX, CY, R0, R0 + R1 * 0.035f, (i - 0.5f) * Step, (i + 0.5f) * Step, Gap, Picked ? FColor(255,255,255,appRound(230 * Open)) : Accent );
		if( Picked || (Weapons[i] == Current && !Named) )
			Named = Weapons[i];
	}
	CU->Flush();

	Canvas->Style = STY_Alpha;
	for( INT i=0; i<Count; i++ )
	{
		AWeapon* W = Weapons[i];
		FLOAT IW = W->IconCoords.X2 - W->IconCoords.X1, IH = W->IconCoords.Y2 - W->IconCoords.Y1;
		if( IW <= 0.f || IH <= 0.f )
			continue;
		FLOAT Mid = i * Step, Band = Outer[i] - R0, Rm = R0 + Band * 0.5f;
		FLOAT Scale = Min( Min( Rm * Step * 0.85f, Band * 1.4f ) / IW, Band * 0.55f / IH );
		FLOAT X = CX + appSin(Mid) * Rm, Y = CY - appCos(Mid) * Rm;
		FColor Tint = W == WeaponWheelPick ? MixColor( FColor(255,255,255), FColor(20,20,20), PickIn ) : FColor(255,255,255);
		Tint.A = appRound( (WeaponHasAmmo( W ) ? 235 : 70) * Open );
		Canvas->DrawTile( W->IconMaterial, X - IW * Scale * 0.5f, Y - IH * Scale * 0.5f, IW * Scale, IH * Scale,
			W->IconCoords.X1, W->IconCoords.Y1, IW, IH, 0.f, Tint.Plane(), FPlane(0,0,0,0) );
	}

	if( Named )
	{
		UFont* Font = HUDMediumFont( Canvas, Actor->myHUD );
		FLOAT XL, YL;
		Canvas->ClippedStrLen( Font, 1.f, 1.f, XL, YL, *Named->ItemName );
		FLOAT TextScale = XL > 0.f ? Min( 1.f, (R0 - Gap) * 1.7f / XL ) : 1.f;
		Canvas->CurX = CX - XL * TextScale * 0.5f;
		Canvas->CurY = CY - YL * TextScale * 0.5f;
		Canvas->Color = FColor( 255, 255, 255, appRound((Named == WeaponWheelPick ? 240 : 140) * Open) );
		Canvas->ClippedPrint( Font, TextScale, TextScale, 0, *Named->ItemName );
	}
	CU->Flush();
	// The interactions after expect the canvas as Update left it.
	Canvas->eventReset();
	unguard;
}

//
// Return the viewport's window.
//
void* USDLViewport::GetWindow()
{
	guard(USDLViewport::GetWindow);
	return GetOuterUSDLClient()->Window;
	unguard;
}

/*-----------------------------------------------------------------------------
	Input.
-----------------------------------------------------------------------------*/

//
// Input event router.
//
UBOOL USDLViewport::CauseInputEvent( INT iKey, EInputAction Action, FLOAT Delta )
{
	guard(USDLViewport::CauseInputEvent);
	// The layout editor takes every key, the sandbox prompt over it still gets its answers.
	if( VJEditing && !GSandboxPromptShowing() )
	{
		if( VJEditing == 1 && Action == IST_Press && iKey == IK_Escape )
		{
			if( VJEditAdding )
				VJEditAdding = 0;
			else
				VJEditClose( 0 );
		}
		return 1;
	}
	return GetOuterUSDLClient()->Engine->InputEvent( this, (EInputKey)iKey, Action, Delta );
	unguard;
}

//
// If the cursor is currently being captured, stop capturing, clipping, and 
// hiding it, and move its position back to where it was when it was initially
// captured.
//
void USDLViewport::SetMouseCapture( UBOOL Capture, UBOOL Clip, UBOOL OnlyFocus )
{
	guard(USDLViewport::SetMouseCapture);
	WantGrab = Capture;
	UpdateMouseGrabState();
	unguard;
}


//
// Update input for this viewport.
//
enum { TAP_None, TAP_Wait, TAP_WaitRelease, TAP_Press, TAP_PressRelease, TAP_Release };

void USDLViewport::UpdateTap()
{
	USDLClient* Client = GetOuterUSDLClient();
	// A tap moves the pointer and presses in the same frame, but the GUI picks the control under the
	// pointer in the tick after it renders the move. So the press waits two frames and the release one more.
	switch( TapState )
	{
		case TAP_Wait:
			TapState = TAP_Press;
			break;
		case TAP_WaitRelease:
			TapState = TAP_PressRelease;
			break;
		case TAP_Press:
		case TAP_PressRelease:
			CauseInputEvent( IK_LeftMouse, IST_Press );
#if !__SWITCH__
			// The player may have closed the keyboard while an edit box kept its focus. A press beside the box,
			// as a flick that closed it can be, leaves it closed.
			if( TextWanted && !SDL_TextInputActive( Client->Window ) )
			{
				UObject* Box = FocusedEditBox( GUIController );
				if( Box && ObjectField( GUIController, TEXT("ActiveControl") ) == Box )
					StartTextInput( Client->Window );
			}
#endif
			EditInKeyboard( 1 );
			TapState = TapState==TAP_PressRelease ? TAP_Release : TAP_None;
			break;
		case TAP_Release:
			CauseInputEvent( IK_LeftMouse, IST_Release );
			TapState = TAP_None;
			break;
	}
}

void USDLViewport::UpdateGamepad( UBOOL InMenu, FLOAT DeltaSeconds )
{
	USDLClient* Client = GetOuterUSDLClient();
    if( USDLClient::Gamepad )
    {
        // Guide and Misc1 belong to the system overlay and capture, so the triggers take their keys.
        // Menus get the same keys, the GUI maps them to its own navigation.
        // Axes span -0.5 to 0.5, the range the ini DeadZone values assume.
        // The last four are the left stick pushed up, down, left and right, which works as the d-pad in menus.
        static const EInputKey Keys[SDL_GAMEPAD_BUTTON_MISC1 + 7] = { IK_Joy1, IK_Joy2, IK_Joy3, IK_Joy4, IK_Joy5, IK_None, IK_Joy7, IK_Joy8, IK_Joy9, IK_Joy10, IK_Joy11, IK_Joy13, IK_Joy14, IK_Joy15, IK_Joy16, IK_None, IK_Joy6, IK_Joy12, IK_Joy13, IK_Joy14, IK_Joy15, IK_Joy16 };
        static const EInputKey Axes[SDL_GAMEPAD_AXIS_COUNT] = { IK_JoyX, IK_JoyY, IK_JoyV, IK_JoySlider1, IK_JoyZ, IK_JoyR };
        SDL_Gamepad* Pad = USDLClient::Gamepad;
        AWeapon* Weapons[WheelMaxWeapons];
        SDL_UpdateGamepads();
        FLOAT StickX = SDL_GetGamepadAxis( Pad, SDL_GAMEPAD_AXIS_LEFTX ) / 32767.f, StickY = SDL_GetGamepadAxis( Pad, SDL_GAMEPAD_AXIS_LEFTY ) / 32767.f;
        for( INT i=0; i<ARRAY_COUNT(Keys); i++ )
        {
            DWORD Bit = 1 << i;
            UBOOL Pressed;
            if( i <= SDL_GAMEPAD_BUTTON_MISC1 )
                Pressed = SDL_GetGamepadButton( Pad, (SDL_GamepadButton)i );
            else if( i <= SDL_GAMEPAD_BUTTON_MISC1 + 2 )
            {
                // Hysteresis, so a trigger resting near the threshold does not chatter.
                SDL_GamepadAxis Trigger = i == SDL_GAMEPAD_BUTTON_MISC1 + 1 ? SDL_GAMEPAD_AXIS_LEFT_TRIGGER : SDL_GAMEPAD_AXIS_RIGHT_TRIGGER;
                Pressed = SDL_GetGamepadAxis( Pad, Trigger ) > ((PadHeld & Bit) ? 6000 : 10000);
            }
            else
            {
                // Along the dominant axis only, so a diagonal steps once.
                INT Dir = i - (SDL_GAMEPAD_BUTTON_MISC1 + 3);
                FLOAT V = Dir < 2 ? StickY : StickX, Other = Dir < 2 ? StickX : StickY;
                if( Dir == 0 || Dir == 2 )
                    V = -V;
                Pressed = (PadHeld & Bit) ? V > 0.35f : V > 0.5f && V > Abs( Other );
            }
            // Keys follow press edges only, so a button held while a menu opens or closes does not fire late.
            // The stick is tracked in game too but only sends keys in menus, so one already pushed when a menu opens does not step it.
            UBOOL Send = Keys[i] && (InMenu || i <= SDL_GAMEPAD_BUTTON_MISC1 + 2) && !(VJEditing && !GSandboxPromptShowing());
            if( Pressed && !(PadHeld & Bit) )
            {
                PadHeld |= Bit;
                // Y's best weapon has nothing to pick in a vehicle, there it changes seats.
                INT Seat;
                if( Send && Keys[i] == IK_Joy4 && !InMenu && VehicleSeats( Seat ) > 1 )
                    Exec( TEXT("NEXTSEAT"), *GLog );
                else if( Send && Keys[i] == IK_Joy11 && !InMenu && Client->PadWeaponWheel && CollectWheelWeapons( Actor, Weapons ) > 1 )
                {
                    // Waits for the release or the hold time to tell a tap from a hold.
                    WeaponWheel = WW_Held;
                    WeaponWheelTime = 0.f;
                    WeaponWheelPawn = Actor->Pawn;
                    WeaponWheelPick = NULL;
                }
                // A, which the Switch menus take as IK_Joy2, opens the keyboard on an edit box instead, and its
                // release would send the box's text again.
                else if( Send && Keys[i] == IK_Joy2 && InMenu && EditInKeyboard( 0 ) )
                    PadReleaseSkipped |= Bit;
                else if( Send )
                    CauseInputEvent( Keys[i], IST_Press );
            }
            else if( !Pressed && (PadHeld & Bit) )
            {
                PadHeld &= ~Bit;
                if( Keys[i] == IK_Joy11 && WeaponWheel != WW_None )
                    ReleaseWeaponWheel();
                else if( Send && !(PadReleaseSkipped & Bit) )
                    CauseInputEvent( Keys[i], IST_Release );
                PadReleaseSkipped &= ~Bit;
            }
        }
        UpdateWeaponWheel( Pad, InMenu, DeltaSeconds );
        if( !InMenu && !VJEditing )
        {
            FLOAT V[SDL_GAMEPAD_AXIS_COUNT];
            for( INT i=0; i<ARRAY_COUNT(V); i++ )
                V[i] = SDL_GetGamepadAxis( Pad, (SDL_GamepadAxis)i ) / 32767.f;
            // The DODGE button fakes the double press retail dodging looks for: rest, push, rest, push.
            // Steps only advance on real frames, the zero length pass in between drops its axes.
            if( DodgeStep > 0 && DeltaSeconds > 0.f )
            {
                UBOOL Push = DodgeStep-- % 2;
                V[SDL_GAMEPAD_AXIS_LEFTX] = Push ? DodgeX : 0.f;
                V[SDL_GAMEPAD_AXIS_LEFTY] = Push ? DodgeY : 0.f;
            }
            FLOAT DeadZone = Clamp( Client->PadDeadZone, 0.f, 0.9f );
            ShapeStick( V[SDL_GAMEPAD_AXIS_LEFTX], V[SDL_GAMEPAD_AXIS_LEFTY], DeadZone, 1.f );
            FLOAT Look = ShapeStick( V[SDL_GAMEPAD_AXIS_RIGHTX], V[SDL_GAMEPAD_AXIS_RIGHTY], DeadZone, Max( Client->PadLookExponent, 0.1f ) );
            FLOAT LookScale = Clamp( Client->PadLookSensitivity, 0.25f, 3.f );
            V[SDL_GAMEPAD_AXIS_RIGHTY] *= Client->PadInvertY ? -LookScale : LookScale;
            // Holding the look stick at the edge ramps up the turn rate, so fine aim and quick turns both work.
            PadEdgeTime = Look > 0.95f ? PadEdgeTime + DeltaSeconds : 0.f;
            V[SDL_GAMEPAD_AXIS_RIGHTX] *= LookScale * (1.f + Client->PadTurnBoost * Clamp( (PadEdgeTime - 0.15f) / 0.3f, 0.f, 1.f ));
            V[SDL_GAMEPAD_AXIS_LEFT_TRIGGER] *= 0.5f;
            V[SDL_GAMEPAD_AXIS_RIGHT_TRIGGER] *= 0.5f;
            // The look stick points at the wheel, the view holds still.
            if( WeaponWheel == WW_Open )
                V[SDL_GAMEPAD_AXIS_RIGHTX] = V[SDL_GAMEPAD_AXIS_RIGHTY] = 0.f;
            for( INT i=0; i<ARRAY_COUNT(Axes); i++ )
                Input->DirectAxis( Axes[i], V[i], DeltaSeconds );
        }
    }
}

void USDLViewport::UpdateCursor( UBOOL InMenu )
{
	// Windowed menus use the OS cursor, so the menu cursor is where the mouse is.
	// UGameEngine::Tick releases and restores the grab for them.
	// The on-screen controls show in game only, opening a menu lets go of them.
	UBOOL ShowVJ = USDLClient::VirtualPad && !InMenu;
	// The sandbox prompt is answered with the mouse too, in game as well.
	UBOOL Prompt = GSandboxPromptShowing();
	UBOOL ShowMouse = bShowWindowsMouse || Prompt;
	if( ShowMouse != WindowsMouseShown || ShowVJ != VJShown )
	{
		WindowsMouseShown = ShowMouse;
		VJRelease();
		VJShown = ShowVJ;
		UpdateMouseGrabState();
	}
	bool WantCursor = (WindowsMouseShown && (!bHideCursor || Prompt)) || VJShown || VJEditing;
	if( WantCursor != SDL_CursorVisible() )
	{
		if( WantCursor )
			SDL_ShowCursor();
		else
			SDL_HideCursor();
	}
}

// ExtendedConsole's full console sets only its state, bVisible also flashes for demo speed changes.
UBOOL USDLViewport::ConsoleShown()
{
	static FName NAME_ConsoleVisible( TEXT("ConsoleVisible") );
	FStateFrame* ConsoleState = Console ? Console->GetStateFrame() : NULL;
	return ConsoleState && ConsoleState->StateNode && ConsoleState->StateNode->GetFName() == NAME_ConsoleVisible;
}

void USDLViewport::UpdateTextInput( UBOOL InMenu )
{
	USDLClient* Client = GetOuterUSDLClient();
	// Text input only while a menu or the console reads it, so an IME does not take game keys.
	// An on-screen keyboard would cover the menus, so there it waits for a focused edit box.
	UBOOL ConsoleText = Console && Console->IsA(UConsole::StaticClass()) && (((UConsole*)Console)->bTyping || ConsoleShown());
#if __SWITCH__
	// EditInKeyboard types into the menus. The console gets the keyboard once as it starts reading, its OK ends the line.
	if( ConsoleText && !TextWanted )
	{
		char Text[2048];
		UBOOL Ok = SwitchKeyboard( "", false, Text, sizeof(Text) );
		// It ignores what is typed until the next key press, which is meant for the key that opened it.
		((UConsole*)Console)->bIgnoreKeys = 0;
		if( Ok )
			TypeText( Text );
		CauseInputEvent( Ok ? IK_Enter : IK_Escape, IST_Press );
		CauseInputEvent( Ok ? IK_Enter : IK_Escape, IST_Release );
		// The full console stays open after a command, so it asks again until Cancel.
		TextWanted = !Ok;
	}
	else if( !ConsoleText )
		TextWanted = 0;
	return;
#endif
	UBOOL WantText = IsTouchDevice()
		? ConsoleText || (InMenu && FocusedEditBox( GUIController ))
		: ConsoleText || InMenu;
	// Only on a change, so a keyboard the player closed stays closed. The console opening over an edit box is one too.
	UBOOL OnConsole = ConsoleShown();
	if( WantText != TextWanted || (WantText && OnConsole != TextOnConsole) )
	{
		TextWanted = WantText;
		TextOnConsole = OnConsole;
		if( WantText )
		{
			// An on-screen keyboard pans the window up to this area, so the console's input line at mid height stays in view.
			int W, H;
			SDL_GetWindowSize( Client->Window, &W, &H );
			SDL_Rect Line = { 0, H / 2 - H / 16, W, H / 16 };
			SDL_SetTextInputArea( Client->Window, OnConsole ? &Line : NULL, 0 );
			StartTextInput( Client->Window );
		}
		else
			SDL_StopTextInput( Client->Window );
	}
}

void USDLViewport::TypeText( const char* Text )
{
	while( Uint32 Char = SDL_StepUTF8( &Text, NULL ) )
		if( Char < 0x10000 )
			GetOuterUSDLClient()->Engine->Key( this, Char < 256 ? (EInputKey)Char : IK_Unicode, (TCHAR)Char );
}

#ifdef __APPLE__
// Command is the shortcut key on macOS.
static const SDL_Keymod ShortcutMod = SDL_KMOD_CTRL | SDL_KMOD_GUI;
#else
static const SDL_Keymod ShortcutMod = SDL_KMOD_CTRL;
#endif

void USDLViewport::KeyEvent( const SDL_KeyboardEvent& Event )
{
	USDLClient* Client = GetOuterUSDLClient();
	UBOOL Down = Event.type == SDL_EVENT_KEY_DOWN;
	if( Down && Event.key == SDLK_G && (Event.mod & SDL_KMOD_CTRL) )
	{
		if( !Event.repeat )
		{
			WantGrab = !WantGrab;
			UpdateMouseGrabState();
		}
		return;
	}
	if( Down && Event.key == SDLK_RETURN && (Event.mod & SDL_KMOD_ALT) )
	{
		if( !Event.repeat )
			ToggleFullscreen();
		return;
	}

	// Repeats press again, like WM_KEYDOWN.
	EInputKey Key = KeyFromSDL( Event.key, Event.scancode );
	if( Key != IK_None )
		CauseInputEvent( Key, Down ? IST_Press : IST_Release );
	if( VJEditing )
		return;

	// Text input leaves out the control characters WM_CHAR sends, edit boxes use them for editing and the clipboard.
	// Ctrl+Alt is AltGr, which types text.
	if( Down && (Key == IK_Backspace || Key == IK_Tab || Key == IK_Escape) )
		Client->Engine->Key( this, Key, Key );
	else if( Down && Key >= IK_A && Key <= IK_Z && (Event.mod & ShortcutMod) && !(Event.mod & SDL_KMOD_ALT) )
		Client->Engine->Key( this, (EInputKey)(Key - IK_A + 1), Key - IK_A + 1 );
}

void USDLViewport::MouseButtonEvent( const SDL_MouseButtonEvent& Event, UBOOL InMenu, FLOAT& DX, FLOAT& DY )
{
	static const EInputKey MouseButtons[] = { IK_None, IK_LeftMouse, IK_MiddleMouse, IK_RightMouse, IK_Mouse4, IK_Mouse5, IK_Mouse6, IK_Mouse7, IK_Mouse8 };
	USDLClient* Client = GetOuterUSDLClient();
	// Touch and pen reach the prompt as fingers.
	if( GSandboxPromptShowing() && Event.which != SDL_TOUCH_MOUSEID && Event.which != SDL_PEN_MOUSEID )
	{
		FLOAT Density = SDL_GetWindowPixelDensity( Client->Window );
		if( Event.button == SDL_BUTTON_LEFT && Event.type == SDL_EVENT_MOUSE_BUTTON_DOWN )
			GSandboxPromptTap( this, Event.x * Density, Event.y * Density );
		return;
	}
	// The layout editor takes the mouse as a finger. The mice SDL makes from touch and pen are left out, their fingers come too.
	if( VJEditing )
	{
		FLOAT Density = SDL_GetWindowPixelDensity( Client->Window );
		if( VJEditing == 1 && Event.button == SDL_BUTTON_LEFT && Event.which != SDL_TOUCH_MOUSEID && Event.which != SDL_PEN_MOUSEID )
			VJEditPointer( 0, 1, Event.type == SDL_EVENT_MOUSE_BUTTON_DOWN ? SDL_EVENT_FINGER_DOWN : SDL_EVENT_FINGER_UP, Event.x * Density, Event.y * Density );
		return;
	}
	// Touch and pen arrive as fingers too. VJShown follows a frame later, VirtualPad at once.
	if( VJShown && USDLClient::VirtualPad && Event.which != SDL_TOUCH_MOUSEID && Event.which != SDL_PEN_MOUSEID )
	{
		VJStepAside();
		// Controls that stay work under the mouse like under a finger, and its buttons do not reach the binds.
		if( USDLClient::VirtualPad )
		{
			FLOAT Density = SDL_GetWindowPixelDensity( Client->Window );
			if( Event.button == SDL_BUTTON_LEFT )
				VJPointer( 0, 1, Event.type == SDL_EVENT_MOUSE_BUTTON_DOWN ? SDL_EVENT_FINGER_DOWN : SDL_EVENT_FINGER_UP, Event.x * Density, Event.y * Density );
			return;
		}
	}
	if( Event.which == SDL_TOUCH_MOUSEID && Event.button == SDL_BUTTON_LEFT )
	{
		if( InMenu && Event.type == SDL_EVENT_MOUSE_BUTTON_DOWN )
		{
			FLOAT Density = SDL_GetWindowPixelDensity( Client->Window );
			WindowsMouseX = Event.x * Density;
			WindowsMouseY = Event.y * Density;
			// The motion before it is already in this position.
			DX = DY = 0;
			if( TapState == TAP_Release )
				CauseInputEvent( IK_LeftMouse, IST_Release );
			TapState = TAP_Wait;
			return;
		}
		// Also when the menu closed meanwhile, so the press still comes before its release.
		if( Event.type == SDL_EVENT_MOUSE_BUTTON_UP && (TapState == TAP_Wait || TapState == TAP_Press) )
		{
			TapState = TapState == TAP_Wait ? TAP_WaitRelease : TAP_PressRelease;
			return;
		}
	}
	// Touch and pen drive the on-screen controls as fingers. VJWanted, as SDL sends this before the finger that brings them back.
	if( !InMenu && Client->VJWanted && (Event.which == SDL_TOUCH_MOUSEID || Event.which == SDL_PEN_MOUSEID) )
		return;
	if( Event.button < ARRAY_COUNT(MouseButtons) && MouseButtons[Event.button] != IK_None )
		CauseInputEvent( MouseButtons[Event.button], Event.type == SDL_EVENT_MOUSE_BUTTON_DOWN ? IST_Press : IST_Release );
}

void USDLViewport::MouseWheelEvent( const SDL_MouseWheelEvent& Event )
{
	// Precise wheels and touchpads send fractions of a notch.
	FLOAT Wheel = Event.direction == SDL_MOUSEWHEEL_FLIPPED ? -Event.y : Event.y;
	if( VJEditing )
	{
		if( VJEditing == 1 && VJEditSel >= 0 )
			VJEditResize( VJEdit(VJEditSel).R * appPow( 1.1f, Wheel ) );
		return;
	}
	if( Wheel * WheelRemainder < 0.f )
		WheelRemainder = 0.f;
	WheelRemainder += Wheel;
	while( Abs(WheelRemainder) >= 1.f )
	{
		EInputKey Key = WheelRemainder > 0.f ? IK_MouseWheelUp : IK_MouseWheelDown;
		CauseInputEvent( Key, IST_Press );
		CauseInputEvent( Key, IST_Release );
		WheelRemainder -= WheelRemainder > 0.f ? 1.f : -1.f;
	}
}

void USDLViewport::MouseMotionEvent( const SDL_MouseMotionEvent& Event, UBOOL InMenu, UBOOL& MouseMoved, FLOAT& DX, FLOAT& DY )
{
	USDLClient* Client = GetOuterUSDLClient();
	if( VJEditing )
	{
		FLOAT Density = SDL_GetWindowPixelDensity( Client->Window );
		if( VJEditing == 1 && Event.which != SDL_TOUCH_MOUSEID && Event.which != SDL_PEN_MOUSEID )
			VJEditPointer( 0, 1, SDL_EVENT_FINGER_MOTION, Event.x * Density, Event.y * Density );
		return;
	}
	// The cursor is absolute while the on-screen controls show, so it does not turn the view.
	if( VJShown )
	{
		if( USDLClient::VirtualPad && Event.which != SDL_TOUCH_MOUSEID && Event.which != SDL_PEN_MOUSEID )
		{
			VJStepAside();
			if( USDLClient::VirtualPad )
			{
				FLOAT Density = SDL_GetWindowPixelDensity( Client->Window );
				VJPointer( 0, 1, SDL_EVENT_FINGER_MOTION, Event.x * Density, Event.y * Density );
			}
		}
		return;
	}
	if( !InMenu && Client->VJWanted && (Event.which == SDL_TOUCH_MOUSEID || Event.which == SDL_PEN_MOUSEID) )
		return;
	if ((!MouseIsGrabbed) && (Client->IgnoreUngrabbedMouse))
		return;

	if( SkipGrabWarp && MouseIsGrabbed )
	{
		SkipGrabWarp = 0;
		return;
	}
	// The motion is in window units, the menu cursor moves in pixels, which a Retina screen doubles.
	FLOAT Density = Max( SDL_GetWindowPixelDensity( Client->Window ), 1.f );
	MouseMoved = true;
	DX += Event.xrel * Density;
	DY += Event.yrel * Density;
}

void USDLViewport::GamepadEvent( const SDL_Event& Event )
{
	USDLClient* Client = GetOuterUSDLClient();
	switch( Event.type )
	{
		case SDL_EVENT_GAMEPAD_ADDED:
			if( Client->UseJoystick && !USDLClient::Gamepad )
				Client->OpenGamepad();
			else if( !USDLClient::WatchedPad )
				Client->WatchPads();
			break;

		// Using a real pad puts the on-screen controls away and hands it the game.
		case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
		case SDL_EVENT_GAMEPAD_AXIS_MOTION:
			if( USDLClient::WatchedPad && Event.gdevice.which == SDL_GetGamepadID( USDLClient::WatchedPad )
				&& (Event.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN || Abs( (INT)Event.gaxis.value ) > 16000) )
				VJStepAside();
			break;

		case SDL_EVENT_GAMEPAD_SENSOR_UPDATE:
			if( USDLClient::Gamepad && Event.gsensor.which == SDL_GetGamepadID( USDLClient::Gamepad ) )
				ProcessGyro( Event.gsensor.which, (SDL_SensorType)Event.gsensor.sensor, Event.gsensor.sensor_timestamp, Event.gsensor.timestamp, Event.gsensor.data );
			break;

		case SDL_EVENT_SENSOR_UPDATE:
			ProcessDeviceGyro( Event.sensor, Client->Window );
			break;

		case SDL_EVENT_GAMEPAD_REMOVED:
			if( USDLClient::WatchedPad && Event.gdevice.which == SDL_GetGamepadID( USDLClient::WatchedPad ) )
				Client->WatchPads();
			if( USDLClient::Gamepad && Event.gdevice.which == SDL_GetGamepadID( USDLClient::Gamepad ) )
			{
				Client->CloseGamepad();
				// Falls back to another connected pad, which sends no added event.
				if( Client->UseJoystick )
					Client->OpenGamepad();
				PadHeld = PadReleaseSkipped = 0;
				WeaponWheel = WW_None;
				if( GUIController )
					GUIController->ResetInput();
				Input->ResetInput();
			}
			break;

		default:;
	}
}

void USDLViewport::SendGyro()
{
	USDLClient* Client = GetOuterUSDLClient();
	// The JoyU and JoySlider2 binds turn degrees into view rotation, menus drop the turn.
	if( (GyroYaw || GyroPitch) && !(GUIController && GUIController->bActive) && WeaponWheel != WW_Open )
	{
		CauseInputEvent( IK_JoyU, IST_Axis, GyroYaw * Client->PadGyroSensitivity );
		CauseInputEvent( IK_JoySlider2, IST_Axis, GyroPitch * Client->PadGyroSensitivity );
	}
	GyroYaw = GyroPitch = 0.f;
}

void USDLViewport::SendMouse( FLOAT DX, FLOAT DY )
{
	USDLClient* Client = GetOuterUSDLClient();
    WindowsMouseX = Clamp<FLOAT>( WindowsMouseX + DX, 0, SizeX );
    WindowsMouseY = Clamp<FLOAT>( WindowsMouseY + DY, 0, SizeY );

	// Send to input subsystem.
	if( DX )
		CauseInputEvent( IK_MouseX, IST_Axis, +DX );

	if( DY )
		CauseInputEvent( IK_MouseY, IST_Axis, -DY );

	if (!Client->InMenuLoop)
		Client->Engine->MouseDelta(this, 0, appRound(DX), appRound(DY));

	if (!IsRealtime())
	{
		if( Input->KeyDown(IK_Space) )
		{
			for( INT i=0; i<Client->Viewports.Num(); i++ )
				Client->Viewports(i)->Repaint( 1 );
		}
		else
		{
			Repaint( 1 );
		}
	}
}

void USDLViewport::UpdateInput( UBOOL Reset, FLOAT DeltaSeconds )
{
	guard(USDLViewport::UpdateInput);

	// Resets come from SetRes and from inside the event loop below, so they leave the queue alone.
	if( Reset )
		return;

	USDLClient* Client = GetOuterUSDLClient();

	if( VJEditing == 2 )
	{
		VJEditing = 0;
		UpdateMouseGrabState();
	}
	VJSync();
	UpdateTap();

	UBOOL InMenu = GUIController && GUIController->bActive;
	// A vehicle outlives its driver, so NEXTSEAT starts over once the player has left it.
	if( !Actor || Actor->Pawn != LastSeatPawn )
		LastSeatPawn = NULL;
	UpdateVoice();
	UpdateGamepad( InMenu, DeltaSeconds );
	UpdateCursor( InMenu );
	UpdateTextInput( InMenu );

	// Mouse movement management.
	UBOOL MouseMoved = false;
	UBOOL Resized = false;
	FLOAT DX = 0, DY = 0;

#if UT_MOBILE
	// In the background a network game keeps ticking for its players and pumps twice a second, anything else sleeps until
	// the app comes back. On Android every SDL pump there waits 100 ms.
	if( GetOuterUSDLClient()->Window && (SDL_GetWindowFlags( GetOuterUSDLClient()->Window ) & SDL_WINDOW_MINIMIZED) )
	{
		static DOUBLE NextPump = 0.0;
		if( !Actor || Actor->Level->NetMode==NM_Standalone )
			SDL_WaitEvent( NULL );
		else if( appSeconds() < NextPump )
			return;
		NextPump = appSeconds() + 0.5;
	}
#endif

	// Raw mouse input keeps queueing through a map load, the first frame after it would turn the view by
	// all of it at once. A spectator has no pitch limit, so that turned the view upside down.
	static DOUBLE LastPump = 0.0;
	if( appSeconds() - LastPump > 1.0 )
	{
		SDL_PumpEvents();
		SDL_FlushEvent( SDL_EVENT_MOUSE_MOTION );
	}
	LastPump = appSeconds();

	SDL_Event Event;
	while( SDL_PollEvent( &Event ) )
	{
		switch( Event.type )
		{
            case SDL_EVENT_QUIT:
                GIsRequestingExit = 1;
                break;

			case SDL_EVENT_KEY_DOWN:
			case SDL_EVENT_KEY_UP:
				KeyEvent( Event.key );
				break;

			case SDL_EVENT_TEXT_INPUT:
				if( !VJEditing )
					TypeText( Event.text.text );
				break;

			case SDL_EVENT_FINGER_DOWN:
			case SDL_EVENT_FINGER_MOTION:
			case SDL_EVENT_FINGER_UP:
			case SDL_EVENT_FINGER_CANCELED:
				if( Event.type == SDL_EVENT_FINGER_DOWN && GSandboxPromptTap( this, Event.tfinger.x * SizeX, Event.tfinger.y * SizeY ) )
					break;
				// A drag down puts the on-screen keyboard away, as scrolling does in phone apps. A tap on the edit box
				// or the console brings it back, so the in-game chat line, which has neither, keeps it.
				if( Event.type == SDL_EVENT_FINGER_DOWN )
				{
					KeyboardDragFinger = Event.tfinger.fingerID;
					KeyboardDragX = Event.tfinger.x;
					KeyboardDragY = Event.tfinger.y;
				}
				else if( Event.type == SDL_EVENT_FINGER_MOTION && Event.tfinger.fingerID == KeyboardDragFinger
					&& Event.tfinger.y - KeyboardDragY > Max( 0.1f, 2.f * Abs( Event.tfinger.x - KeyboardDragX ) )
					&& (InMenu || ConsoleShown()) && SDL_ScreenKeyboardShown( Client->Window ) )
				{
					SDL_StopTextInput( Client->Window );
					KeyboardDragFinger = 0;
				}
				if( VJEditing )
				{
					if( VJEditing == 1 )
						VJEditPointer( Event.tfinger.touchID, Event.tfinger.fingerID, Event.type, Event.tfinger.x * SizeX, Event.tfinger.y * SizeY );
					break;
				}
				// The console covers the top half. A touch below closes it, one on it brings back the keyboard the player closed.
				// SDL sent this touch's mouse press first, the menu under the console does not get it.
				if( Event.type == SDL_EVENT_FINGER_DOWN && ConsoleShown() )
				{
					if( TapState == TAP_Wait )
						TapState = TAP_None;
					if( Event.tfinger.y > 0.5f )
						Exec( TEXT("CONSOLECLOSE"), *GLog );
					else if( !SDL_TextInputActive( Client->Window ) )
						StartTextInput( Client->Window );
					break;
				}
				if( VJShown && USDLClient::VirtualPad )
					VJPointer( Event.tfinger.touchID, Event.tfinger.fingerID, Event.type, Event.tfinger.x * SizeX, Event.tfinger.y * SizeY );
				// Touching the game brings back the controls a mouse or pad put away.
				else if( Event.type == SDL_EVENT_FINGER_DOWN && Client->VJWanted && !USDLClient::VirtualPad && !InMenu )
					SwitchVirtualJoystick( 1 );
				break;

			case SDL_EVENT_MOUSE_BUTTON_DOWN:
			case SDL_EVENT_MOUSE_BUTTON_UP:
				MouseButtonEvent( Event.button, InMenu, DX, DY );
				break;

			case SDL_EVENT_MOUSE_WHEEL:
				MouseWheelEvent( Event.wheel );
				break;

			case SDL_EVENT_MOUSE_MOTION:
				MouseMotionEvent( Event.motion, InMenu, MouseMoved, DX, DY );
				break;

			case SDL_EVENT_GAMEPAD_ADDED:
			case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
			case SDL_EVENT_GAMEPAD_AXIS_MOTION:
			case SDL_EVENT_GAMEPAD_SENSOR_UPDATE:
			case SDL_EVENT_SENSOR_UPDATE:
			case SDL_EVENT_GAMEPAD_REMOVED:
				GamepadEvent( Event );
				break;

			case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
				Resized = true;
				break;

			case SDL_EVENT_WINDOW_FOCUS_LOST:
				VJRelease();
				if( GUIController )
					GUIController->ResetInput();
				if( Input )
					Input->ResetInput();
				break;

#ifdef __EMSCRIPTEN__
			// SDL drops relative mode on blur and cannot restore it while the cursor is off the canvas.
			// Firefox also sends enter events during a lock, and a re-lock there shows its banner again.
			case SDL_EVENT_WINDOW_MOUSE_ENTER:
			{
				EmscriptenPointerlockChangeEvent Lock;
				if( MouseIsGrabbed && !(emscripten_get_pointerlock_status( &Lock ) == EMSCRIPTEN_RESULT_SUCCESS && Lock.isActive) )
				{
					SDL_SetWindowRelativeMouseMode( Client->Window, false );
					UpdateMouseGrabState();
				}
				break;
			}
#endif

			// The browser or the window manager left fullscreen without the engine asking.
			case SDL_EVENT_WINDOW_LEAVE_FULLSCREEN:
				if( BlitFlags & BLIT_Fullscreen )
				{
					EndFullscreen();
					Client->StartupFullscreen = 0;
					Client->SaveConfig();
				}
				break;

			default:;
		}
	}

	// Once after the loop, so a drag resizes once per frame. The window already has the new size.
	// A browser reaches its fullscreen size only after the call that asked for it.
	if( Resized && RenDev )
	{
		int W, H;
		SDL_GetWindowSizeInPixels( Client->Window, &W, &H );
		if( W != SizeX || H != SizeY )
			ResizeViewport( BlitFlags | BLIT_NoWindowChange, W, H );
	}

	SendGyro();

	if( MouseMoved )
		SendMouse( DX, DY );

	// The OS cursor is the menu cursor. Summed movement drifts from it when the window changes under it.
	if( WindowsMouseShown )
		UpdateMousePosition();

	unguard;
}



/*-----------------------------------------------------------------------------
	Lock and Unlock.
-----------------------------------------------------------------------------*/

//
// Lock the viewport window and set the approprite Screen and RealScreen fields
// of Viewport.  Returns 1 if locked successfully, 0 if failed.
//
UBOOL USDLViewport::Lock( BYTE* HitData, INT* HitSize )
{
	guard(USDLViewport::Lock);

	// The HUD adds the frame's targets as it draws.
	TouchTargets.Empty( TouchTargets.Num() );

	// Success here, so pass to superclass.
	return UViewport::Lock(HitData,HitSize);

	unguard;
}

//
// Unlock the viewport window.  If Blit=1, blits the viewport's frame buffer.
//
void USDLViewport::Unlock()
{
	guard(USDLViewport::Unlock);
	UViewport::Unlock();
	unguard;
}

/*-----------------------------------------------------------------------------
	Viewport modes.
-----------------------------------------------------------------------------*/

//
// Try switching to a new rendering device.
//
UBOOL USDLViewport::TryRenderDevice( const TCHAR* ClassName, INT NewX, INT NewY, UBOOL Fullscreen )
{
	guard(USDLViewport::TryRenderDevice);

	// Shut down current rendering device.
	guard(ShutdownOldRenDev);
	if( RenDev && RenDev != GetOuterUSDLClient()->Engine->GRenDev ) 
	{
		RenDev->Exit(this);
		delete RenDev;
		RenDev = NULL;
	}
	unguard;

	// Use appropriate defaults.
	USDLClient* C = GetOuterUSDLClient();
	if( NewX==INDEX_NONE )
		NewX = C->WindowedViewportX;
	if( NewY==INDEX_NONE )
		NewY = C->WindowedViewportY;

	// Find device driver.
	UClass* RenderClass = UObject::StaticLoadClass( URenderDevice::StaticClass(), NULL, ClassName, NULL, 0, NULL );
	if( RenderClass  )
	{
		if( RenderClass == GetOuterUSDLClient()->Engine->GRenDev->GetClass() )
		{
			RenDev = GetOuterUSDLClient()->Engine->GRenDev;
		}
		else
		{
			RenDev = ConstructObject<URenderDevice>( RenderClass, this );
			RenDev->Init();
		}

        // "ColorBytes" should be zero unless a fallback is needed.
		if( !RenDev->SetRes( this, NewX, NewY, Fullscreen | FullscreenOnly, ColorBytes ) )
		{
			debugf( NAME_Log, LocalizeError(TEXT("Failed3D"),TEXT("SDLDrv")) );
			if( RenDev != GetOuterUSDLClient()->Engine->GRenDev ) 
				delete RenDev;
			RenDev = NULL;
		}
	}

  	if( !GIsEditor )
	{
		if ( GUIController )
		{
			GUIController->ResetInput();
			GUIController->ResolutionChanged(SizeX,SizeY);
		}
		if ( Input )
			Input->ResetInput();
    }

    return RenDev != NULL;
	unguard;
}


//
// If in fullscreen mode, end it.
//
void USDLViewport::EndFullscreen()
{
	guard(USDLViewport::EndFullscreen);
	USDLClient* Client = GetOuterUSDLClient();
	debugf(TEXT("EndFullscreen"));
	if( RenDev && (BlitFlags & (BLIT_Direct3D|BLIT_OpenGL)) && !FullscreenOnly )
	{
		RenDev->SetRes( this, Client->WindowedViewportX, Client->WindowedViewportY, 0 );
	}
	else if( RenDev && (BlitFlags & BLIT_OpenGL) )
	{
		RenDev->SetRes( this, INDEX_NONE, INDEX_NONE, FullscreenOnly );
	}
	UpdateWindowFrame();

	if ( GUIController )
	{
		GUIController->ResetInput();
		GUIController->ResolutionChanged(SizeX, SizeY);
	}

	if ( Input )
		Input->ResetInput();

	unguard;
}

//
// Toggle fullscreen.
//
void USDLViewport::ToggleFullscreen()
{
	guard(USDLViewport::ToggleFullscreen);
	if( BlitFlags & BLIT_Fullscreen )
	{
		EndFullscreen();
		SetMouseCapture(1,1,0);
	}
	else if( !(Actor->ShowFlags & SHOW_ChildWindow) )
	{
		debugf(TEXT("AttemptFullscreen"));
		TryRenderDevice( TEXT("ini:Engine.Engine.RenderDevice"), INDEX_NONE, INDEX_NONE, 1 );
	}
	USDLClient* Client = GetOuterUSDLClient();
	Client->StartupFullscreen = IsFullscreen();
	Client->SaveConfig();
	unguard;
}

//
// SETRES WxH[w|f]. Fullscreen always covers the desktop, so the size only applies to the window.
//
void USDLViewport::SetResolution( const TCHAR* Cmd, UBOOL bSaveSize )
{
	guard(USDLViewport::SetResolution);
	INT X = appAtoi(Cmd);
	const TCHAR* Rest = appStrchr(Cmd,'x') ? appStrchr(Cmd,'x')+1 : appStrchr(Cmd,'X') ? appStrchr(Cmd,'X')+1 : TEXT("");
	INT Y = appAtoi(Rest);
	UBOOL Fullscreen = IsFullscreen() || FullscreenOnly;
	if( appStrchr(Rest,'w') || appStrchr(Rest,'W') )
		Fullscreen = 0;
	else if( appStrchr(Rest,'f') || appStrchr(Rest,'F') )
		Fullscreen = 1;
	if( !X || !Y )
		return;
	if( !RenDev->SetRes( this, X, Y, Fullscreen || FullscreenOnly, 0, bSaveSize ) )
		EndFullscreen();
	if( GUIController )
		GUIController->ResolutionChanged(SizeX, SizeY);
	unguard;
}

//
// Resize the viewport.
//
UBOOL USDLViewport::ResizeViewport( DWORD NewBlitFlags, INT InNewX, INT InNewY, UBOOL bSaveSize )
{
	guard(USDLViewport::ResizeViewport);
	USDLClient* Client = GetOuterUSDLClient();

	// BLIT_Temporary is kept so the temporary screen buffer doesn't leak during light rebuilds.

	// Remember viewport.
	UViewport* SavedViewport = NULL;
	if( Client->Engine->Audio && !GIsEditor && !(GetFlags() & RF_Destroyed) )
		SavedViewport = Client->Engine->Audio->GetViewport();

	// Fullscreen takes the desktop size below.
	INT NewX = InNewX!=INDEX_NONE ? InNewX : Client->WindowedViewportX;
	INT NewY = InNewX!=INDEX_NONE ? InNewY : Client->WindowedViewportY;

	check(NewX>=0);
	check(NewY>=0);

	if( !(NewBlitFlags & BLIT_Temporary) )
	{
		ScreenPointer = NULL;
	}

	// Set new info.
	BlitFlags = NewBlitFlags & ~BLIT_ParameterFlags;

#if UT_MOBILE
	// The launcher's splash window becomes the game window, phones have only one.
	if( !Client->Window )
	{
		SDL_Window** Windows = SDL_GetWindows( NULL );
		if( Windows && Windows[0] )
		{
			Client->Window = Windows[0];
			SDL_DestroyRenderer( SDL_GetRenderer( Windows[0] ) );
		}
		SDL_free( Windows );
	}
#endif
	if( !Client->Window )
	{
		// Resizable from the start, since in a browser SDL follows the page's canvas size only for such a window.
		SDL_WindowFlags Flags = SDL_WINDOW_OPENGL | SDL_WINDOW_HIDDEN | (GIsEditor ? 0 : SDL_WINDOW_RESIZABLE);
#ifdef __APPLE__
		// Retina screens would otherwise get a framebuffer at half their resolution.
		Flags |= SDL_WINDOW_HIGH_PIXEL_DENSITY;
#endif
		Client->Window = SDL_CreateWindow( "", NewX, NewY, Flags );
		if( !Client->Window )
			appErrorf( TEXT("Couldn't create window: %s"), appFromAnsi(SDL_GetError()) );

		// The menus need 640x480 pixels, a smaller window makes the GUI switch to a fixed resolution.
		// A page keeps that floor in CSS, as SDL would size the canvas to the ini's resolution here.
#ifndef __EMSCRIPTEN__
		if( !GIsEditor )
		{
			FLOAT Density = Max( SDL_GetWindowPixelDensity( Client->Window ), 1.f );
			SDL_SetWindowMinimumSize( Client->Window, appRound(640 / Density), appRound(480 / Density) );
		}
#endif

#ifndef _WIN32
		// Windows windows get the executable's icon.
		SDL_Surface* Bitmap = SDL_LoadBMP( "../Help/Unreal.bmp" );
		SDL_Surface* Icon = Bitmap ? SDL_ConvertSurface( Bitmap, SDL_PIXELFORMAT_RGBA32 ) : NULL;
		SDL_DestroySurface( Bitmap );
		if( Icon )
		{
			// The outline is blended with the magenta background, so how magenta a pixel is tells how transparent it is.
			static const FLOAT Magenta[3] = { 255.f, 0.f, 255.f };
			for( INT Y=0; Y<Icon->h; Y++ )
			{
				BYTE* Pixel = (BYTE*)Icon->pixels + Y * Icon->pitch;
				for( INT X=0; X<Icon->w; X++, Pixel+=4 )
				{
					FLOAT Alpha = 1.f - Clamp( (Min( Pixel[0], Pixel[2] ) - Pixel[1]) / 255.f, 0.f, 1.f );
					for( INT C=0; C<3; C++ )
						Pixel[C] = Alpha > 0.f ? (BYTE)Clamp( (Pixel[C] - (1.f - Alpha) * Magenta[C]) / Alpha, 0.f, 255.f ) : 0;
					Pixel[3] = (BYTE)appRound( Alpha * 255.f );
				}
			}
			SDL_SetWindowIcon( Client->Window, Icon );
			SDL_DestroySurface( Icon );
		}
#endif
	}

	// A null render device may have opened the window first.
	if( (NewBlitFlags & BLIT_OpenGL) && !Client->GLContext )
	{
		Client->GLContext = SDL_GL_CreateContext( Client->Window );
		if( !Client->GLContext )
			appErrorf( TEXT("Couldn't create OpenGL context: %s"), appFromAnsi(SDL_GetError()) );
	}

	// User resizing already gave the window its size.
	SDL_Window* Window = Client->Window;
	if( !(NewBlitFlags & BLIT_NoWindowChange) )
	{
		if( NewBlitFlags & BLIT_Fullscreen )
		{
			// Borderless at the desktop size, so switching away is instant.
			SDL_SetWindowFullscreenMode( Window, NULL );
			// A system that refuses leaves a window, which has to keep following its size.
			if( !SDL_SetWindowFullscreen( Window, true ) )
			{
				NewBlitFlags &= ~BLIT_Fullscreen;
				BlitFlags &= ~BLIT_Fullscreen;
			}
		}
		else
		{
			SDL_SetWindowFullscreen( Window, false );
#ifndef __EMSCRIPTEN__
			// The resolution is in pixels, the window size in window units, which a Retina screen doubles.
			FLOAT Density = Max( SDL_GetWindowPixelDensity( Window ), 1.f );
			SDL_SetWindowSize( Window, appRound(Align(NewX,2) / Density), appRound(NewY / Density) );
#endif
			SDL_SetWindowResizable( Window, !GIsEditor );
		}
		// Tests that render need no window on the desktop, and SDL's offscreen driver has no GL where ANGLE is the EGL.
		if( !ParseParam( appCmdLine(), TEXT("hidden") ) )
			SDL_ShowWindow( Window );
		SDL_SyncWindow( Window );

		// The OS may limit the window.
		int W, H;
		SDL_GetWindowSizeInPixels( Window, &W, &H );
		NewX = W;
		NewY = H;
	}
	SizeX = NewX;
	SizeY = NewY;

	// Phones and tablets are always fullscreen and touched, so menus follow the absolute touch position.
	// A browser grants no pointer lock in the call that enters fullscreen, so its menus keep the page cursor.
#ifdef __EMSCRIPTEN__
	bWindowsMouseAvailable = 1;
#else
	bWindowsMouseAvailable = !(NewBlitFlags & BLIT_Fullscreen) || IsTouchDevice();
#endif

	SetTitleBar();

	// Make this viewport current and update its title bar.
	GetOuterUClient()->MakeCurrent( this );	

	// Update audio.
	if( SavedViewport && SavedViewport!=Client->Engine->Audio->GetViewport() )
		Client->Engine->Audio->SetViewport( SavedViewport );

	// Update the window.
	UpdateWindowFrame();

	// Save info.
	if( RenDev && !GIsEditor && bSaveSize && !(NewBlitFlags & BLIT_Fullscreen) && NewX && NewY )
	{
		Client->WindowedViewportX  = NewX;
		Client->WindowedViewportY  = NewY;
		Client->SaveConfig();
	}

	if( !(NewBlitFlags & BLIT_Fullscreen) )
		WantGrab = Client->CaptureMouse && !bShowWindowsMouse;
	UpdateMouseGrabState();

	return 1;
	unguard;
}

//
// Get localized keyname.
//
TCHAR * USDLViewport::GetLocalizedKeyName( EInputKey Key )
{
	return TEXT("");
}




void USDLViewport::TextToSpeech( const FString& Text, FLOAT Volume )
{
    INT len = Text.Len();
    if (len == 0)
        return;

    if (TextToSpeechObject != -1)
    {
        char *cvt = (char *) appAlloca(len + 2);
        if (cvt)
        {
            appToAnsi(*Text, cvt);
            if (cvt[len-1] != '\n')
            {
                cvt[len++] = '\n';
                cvt[len] = '\0';
            }

            // Could be made non-blocking.
            write(TextToSpeechObject, cvt, len);
        }
    }
}


/*-----------------------------------------------------------------------------
	The End.
-----------------------------------------------------------------------------*/

