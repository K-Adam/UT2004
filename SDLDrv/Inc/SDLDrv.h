/*=============================================================================
	SDLDrv.h: Simple Directmedia Layer cross-platform driver.
	Copyright 2002 Epic Games, Inc. All Rights Reserved.

        SDL website: http://www.libsdl.org/

Revision history:
	* Created by Ryan C. Gordon, based on WinDrv.
      This is an updated rewrite of the original SDLDrv.
=============================================================================*/

#ifndef _INC_SDLDRV
#define _INC_SDLDRV

/*----------------------------------------------------------------------------
	API.
----------------------------------------------------------------------------*/

#ifndef SDLDRV_API
	#define SDLDRV_API DLL_IMPORT
#endif

/*----------------------------------------------------------------------------
	Dependencies.
----------------------------------------------------------------------------*/

// SDL3.dll uses default packing, the engine builds with /Zp4.
#pragma pack(push,8)
#include <SDL3/SDL.h>
#pragma pack(pop)

// Unreal includes.
#include "Engine.h"
#include "UnRender.h"

/*-----------------------------------------------------------------------------
	Declarations.
-----------------------------------------------------------------------------*/

// Classes.
class USDLViewport;
class USDLClient;

/*-----------------------------------------------------------------------------
	USDLClient.
-----------------------------------------------------------------------------*/

//
// SDL implementation of the client.
//
class USDLClient : public UClient, public FNotifyHook
{
	DECLARE_CLASS(USDLClient,UClient,CLASS_Transient|CLASS_Config,SDLDrv)

	// Configuration.
	BITFIELD			UseJoystick;
	BITFIELD			StartupFullscreen;
	INT                 JoystickNumber;
	UBOOL               IgnoreUngrabbedMouse;
	FStringNoInit       TextToSpeechFile;
	FLOAT               PadDeadZone;
	FLOAT               PadLookExponent;
	FLOAT               PadLookSensitivity;
	FLOAT               PadTurnBoost;
	UBOOL               PadGyro;
	FLOAT               PadGyroSensitivity;
	UBOOL               PadInvertY;
	UBOOL               PadWeaponWheel;
	INT                 VirtualJoystick;
	FLOAT               VirtualJoystickOpacity;
	FStringNoInit       VirtualJoystickLayout;
	INT                 VirtualKeyboard;

	// Variables.
	UBOOL				InMenuLoop;
	INT					NormalMouseInfo[3];
	INT					CaptureMouseInfo[3];

	// One window and GL context, they survive resolution and fullscreen changes.
	SDL_Window*			Window;
	SDL_GLContext		GLContext;

    static SDL_Gamepad *Gamepad;
	// The attached SDL virtual joystick behind the on-screen controls.
	static SDL_JoystickID VirtualPad;
	// A real pad opened while the on-screen controls stand in for it, only to notice it being used.
	static SDL_Gamepad* WatchedPad;
	// The on-screen controls are on, they step aside while a mouse or a real pad is used.
	UBOOL				VJWanted;
	// What the Auto setting answers: the launcher asked for the on-screen controls.
	UBOOL				VJAuto;
	// The virtual joystick did not attach, so later setting changes do not try again.
	UBOOL				VJFailed;

	// Constructors.
	USDLClient();
	void StaticConstructor();

	// FNotifyHook interface.
	void NotifyDestroy( void* Src );

	// UObject interface.
	void Destroy();
	void PostEditChange();
	void ShutdownAfterError();

	// UClient interface.
	void Init( UEngine* InEngine );
	void ShowViewportWindows( DWORD ShowFlags, INT DoShow );
	void EnableViewportWindows( DWORD ShowFlags, INT DoEnable );
	UBOOL Exec( const TCHAR* Cmd, FOutputDevice& Ar=*GLog );
	void Tick();
	void MakeCurrent( UViewport* InViewport );
	UViewport* GetLastCurrent();
	class UViewport* NewViewport( const FName Name );
    void TeardownSR();

	void OpenGamepad();
	void CloseGamepad();
	void EnableGyro();
	void SetVirtualJoystick( UBOOL On );
	void UpdateVirtualJoystick();
	void WatchPads();
};

/*-----------------------------------------------------------------------------
	USDLViewport.
-----------------------------------------------------------------------------*/

// What an on-screen button does, in the order of GVJKinds. Move is where the move stick rests.
enum { VJK_Move, VJK_Fire, VJK_Alt, VJK_Jump, VJK_Crouch, VJK_Use, VJK_Weapon, VJK_Dodge, VJK_Menu, VJK_Chat, VJK_Console, VJK_Scores, VJK_Stats, VJK_TeamTalk, VJK_AllTalk, VJK_View, VJK_Count };

// A finger on the screen. The mouse is touch 0, finger 1, and a zero finger is none.
struct FVJPointer
{
	SDL_TouchID Touch;
	SDL_FingerID Finger;
	FLOAT X, Y;
};

// One on-screen button. Its layout is in 1/400 of the screen height: X from the left edge, or from the right when negative, Y from the bottom.
struct FVJButton
{
	BYTE Kind;
	FLOAT X, Y, R;
	FVJPointer P;
};

// Pad is the virtual pad's button 0 to 3, 4 and 5 the left and right trigger. Looks: dragging from the button turns the view.
struct FVJKind
{
	const TCHAR* Name;
	const TCHAR* Caption;
	FColor Tint;
	INT Pad;
	const TCHAR* Command;
	UBOOL Looks;
};

extern const FVJKind GVJKinds[VJK_Count];
// Layout positions and sizes are in this part of the screen height.
const FLOAT VJUnits = 400.f;
const FLOAT VJMinR = 28.f, VJMaxR = 90.f;
const INT VJMaxButtons = 24;
void VJParseLayout( const TCHAR* Text, TArray<FVJButton>& Buttons );
FString VJFormatLayout( const TArray<FVJButton>& Buttons );
UMaterial* WhiteBlend();
void DrawDisc( FCanvasUtil* CU, UMaterial* Material, FLOAT X, FLOAT Y, FLOAT R, FColor Color );
void DrawRingSector( FCanvasUtil* CU, UMaterial* Material, FLOAT X, FLOAT Y, FLOAT R0, FLOAT R1, FLOAT A0, FLOAT A1, FLOAT Gap, FColor Color );

enum { WW_None, WW_Held, WW_Open };

// The VirtualJoystick setting, in the order of the menu's list.
enum { VJM_Auto, VJM_Enabled, VJM_Disabled };

struct FTouchTarget
{
	FLOAT X1, Y1, X2, Y2;
	FString Command;
};

//
// An SDL viewport.
//
class USDLViewport : public UViewport
{
	DECLARE_CLASS(USDLViewport,UViewport,CLASS_Transient,SDLDrv)
	DECLARE_WITHIN(USDLClient)

	// Variables.
	DWORD				BlitFlags;

	// One bit per SDL button, then LT, RT and the four left stick directions.
	DWORD				PadHeld;
	DWORD				PadReleaseSkipped;
	// How long the look stick has been at full deflection, for PadTurnBoost.
	FLOAT				PadEdgeTime;

	// The on-screen buttons, Move first, parsed from VirtualJoystickLayout as it stood in VJParsed.
	TArray<FVJButton>	VJButtons;
	FString				VJParsed;
	// The finger that turns the view from free screen.
	FVJPointer			VJLook;
	// Where the finger on Weapon went down, the wheel points from there.
	FLOAT				VJWheelX;
	FLOAT				VJWheelY;
	UBOOL				VJShown;
	// The layout editor: 1 while open, 2 for the rest of the frame it closed in. Its copy of the buttons is in pixels.
	BYTE				VJEditing;
	TArray<FVJButton>	VJEdit;
	INT					VJEditSel;
	// The finger moving the selected button, a second one pinching it, and one on a strip item or the add grid.
	FVJPointer			VJEditDrag;
	FVJPointer			VJEditPinch;
	FVJPointer			VJEditPressing;
	INT					VJEditPress;
	// The safe area and unit the pixels were placed with, to follow a resize or rotation.
	FLOAT				VJEditArea[5];
	FLOAT				VJEditPinchDist;
	FLOAT				VJEditPinchR;
	UBOOL				VJEditMoved;
	UBOOL				VJEditAdding;
	// Where the move finger went down.
	FLOAT				VJMoveX;
	FLOAT				VJMoveY;
	// Crouch stays held after a double tap, until the next press.
	UBOOL				VJCrouchLatched;
	DOUBLE				VJCrouchTime;
	// Frames left of the faked double press that dodges, and its direction.
	INT					DodgeStep;
	FLOAT				DodgeX;
	FLOAT				DodgeY;
	TArray<FTouchTarget> TouchTargets;
	// The seat NEXTSEAT last asked for, while the player keeps this pawn.
	APawn*				LastSeatPawn;
	INT					LastSeat;
	// VOICEON's hold. The client learns the active channel a round trip late, so the channel it asked for counts until then.
	UBOOL				VoiceHolding;
	APlayerController*	VoicePC;
	FLOAT				VoiceLevelTime;
	FString				VoicePrev;
	FString				VoiceAsked;
	DOUBLE				VoiceAskedTime;

	// The weapon wheel. The pick is only compared against the pawn's live inventory, never dereferenced alone.
	BYTE				WeaponWheel;
	FLOAT				WeaponWheelTime;
	FLOAT				WeaponWheelPickTime;
	APawn*				WeaponWheelPawn;
	AWeapon*			WeaponWheelPick;

	UBOOL				WantGrab;
	FLOAT				WheelRemainder;
	UBOOL				MouseIsGrabbed;
	UBOOL				SkipGrabWarp;
	UBOOL				WindowsMouseShown;
	UBOOL				TextWanted;
	UBOOL				TextOnConsole;
	SDL_FingerID		KeyboardDragFinger;
	FLOAT				KeyboardDragX, KeyboardDragY;
	// A touch tap in a menu still to be delivered, see UpdateTap.
	BYTE				TapState;
	INT					TextToSpeechObject;  // file descriptor for named pipe.

	// Constructor.
	USDLViewport();

	// UObject interface.
	void Destroy();
	void ShutdownAfterError();

	// UViewport interface.
	UBOOL Lock( BYTE* HitData=NULL, INT* HitSize=0 );
	UBOOL Exec( const TCHAR* Cmd, FOutputDevice& Ar );
	UBOOL ResizeViewport( DWORD BlitFlags, INT NewX=INDEX_NONE, INT NewY=INDEX_NONE, UBOOL bSaveSize=true );
	UBOOL IsFullscreen();
	void Unlock();
	void Repaint( UBOOL Blit );
	void SetModeCursor();
	void UpdateWindowFrame();
	void OpenWindow( PTRINT ParentWindow, UBOOL Temporary, INT NewX, INT NewY, INT OpenX, INT OpenY );
	void CloseWindow();
	void UpdateInput( UBOOL Reset, FLOAT DeltaSeconds );
	void* GetWindow();
	void SetMouseCapture( UBOOL Capture, UBOOL Clip, UBOOL FocusOnly );
	void UpdateMousePosition();
	void RenderOverlay();
	void RenderHUDOverlay();
	FLOAT HUDFontScale();
	FLOAT GUIFontScale( FLOAT DesignHeight=1200.f );
	FLOAT GUIControlScale();
	void AddTouchTarget( FLOAT X1, FLOAT Y1, FLOAT X2, FLOAT Y2, const TCHAR* Command );

	// USDLViewport interface.
	void UpdateMouseGrabState();
	void ToggleFullscreen();
	void SetResolution( const TCHAR* Cmd, UBOOL bSaveSize );
	void EndFullscreen();
	void SetTopness();
	DWORD GetViewportButtonFlags( DWORD wParam );

	UBOOL CauseInputEvent( INT iKey, EInputAction Action, FLOAT Delta=0.0 );

	// The steps of UpdateInput, in the order it runs them.
	void UpdateTap();
	void UpdateGamepad( UBOOL InMenu, FLOAT DeltaSeconds );
	void UpdateCursor( UBOOL InMenu );
	void UpdateTextInput( UBOOL InMenu );
	UBOOL ConsoleShown();
	void TypeText( const char* Text );
	UBOOL EditInKeyboard( UBOOL Tapped );
	void KeyEvent( const SDL_KeyboardEvent& Event );
	void MouseButtonEvent( const SDL_MouseButtonEvent& Event, UBOOL InMenu, FLOAT& DX, FLOAT& DY );
	void MouseWheelEvent( const SDL_MouseWheelEvent& Event );
	void MouseMotionEvent( const SDL_MouseMotionEvent& Event, UBOOL InMenu, UBOOL& MouseMoved, FLOAT& DX, FLOAT& DY );
	void GamepadEvent( const SDL_Event& Event );
	void SendGyro();
	void SendMouse( FLOAT DX, FLOAT DY );

	void VJSafeArea( FLOAT& L, FLOAT& T, FLOAT& R, FLOAT& B );
	void VJLayoutArea( FLOAT& L, FLOAT& T, FLOAT& R, FLOAT& B );
	void VJClamp( FLOAT& X, FLOAT& Y, FLOAT R );
	void VJPlace( const FVJButton& B, FLOAT& X, FLOAT& Y, FLOAT& R );
	UBOOL VJOnMoveSide( FLOAT X );
	UBOOL VJVisible( const FVJButton& B );
	void VJSync();
	UBOOL VJPointer( SDL_TouchID Touch, SDL_FingerID Finger, Uint32 Phase, FLOAT X, FLOAT Y );
	void VJCommand( const FVJButton& B, EInputAction Action );
	void VJWrite();
	void VJRelease();
	void VJDrawButton( FCanvasUtil* CU, BYTE Kind, FLOAT X, FLOAT Y, FLOAT R, UBOOL Held, FLOAT Opacity );
	void VJDrawCaption( UFont* Font, const TCHAR* Caption, FLOAT X, FLOAT Y, FLOAT R );

	// The layout editor, TOUCHLAYOUT, in SDLTouchEdit.cpp.
	void VJEditOpen();
	void VJEditClose( UBOOL Save );
	void VJEditPointer( SDL_TouchID Touch, SDL_FingerID Finger, Uint32 Phase, FLOAT X, FLOAT Y );
	void VJEditResize( FLOAT R );
	void VJEditToLayout();
	void RenderTopOverlay();
	void SwitchVirtualJoystick( UBOOL On );
	void VJStepAside();
	INT VehicleSeats( INT& Seat );
	UBOOL VoiceSameGame();
	FString VoiceChannel();
	void VoiceSpeak( const FString& Title, const FString& Result );
	void UpdateVoice();
	void UpdateWeaponWheel( SDL_Gamepad* Pad, UBOOL InMenu, FLOAT DeltaSeconds );
	void ReleaseWeaponWheel();

	virtual UBOOL TryRenderDevice( const TCHAR* ClassName, INT NewX, INT NewY, UBOOL Fullscreen );
    void SetTitleBar();

	TCHAR* GetLocalizedKeyName( EInputKey Key );
	void TextToSpeech( const FString& Text, FLOAT Volume );
};


#define AUTO_INITIALIZE_REGISTRANTS_SDLDRV \
	USDLViewport::StaticClass(); \
	USDLClient::StaticClass();

#endif //_INC_SDLDRV
/*-----------------------------------------------------------------------------
	The End.
-----------------------------------------------------------------------------*/

