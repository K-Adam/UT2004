/*=============================================================================
	UnSandboxExec.cpp: Console commands of a server's script and of the calls a server makes.
=============================================================================*/

#include "EnginePrivate.h"

enum ECommandRule { CR_None, CR_Allow, CR_Shot, CR_Flush, CR_Ask };

// Queries, input, sound and travel run as they would. SET keeps its value for the session. Commands that change
// the display, record or play demos or end the game run once the player agrees. Any other engine command does nothing.
static const struct { const TCHAR* Verb; ECommandRule Rule; } Rules[] =
{
	{ TEXT("GET"), CR_Allow }, { TEXT("GETALL"), CR_Allow }, { TEXT("GETCURRENTRES"), CR_Allow },
	{ TEXT("GETCURRENTRENDERDEVICE"), CR_Allow }, { TEXT("ISFULLSCREEN"), CR_Allow }, { TEXT("GETPING"), CR_Allow },
	{ TEXT("GETLOSS"), CR_Allow }, { TEXT("GETCURRENTTICKRATE"), CR_Allow }, { TEXT("GETMAXTICKRATE"), CR_Allow },
	{ TEXT("GETBUILDVERSION"), CR_Allow },
	{ TEXT("KEYNUMBER"), CR_Allow }, { TEXT("KEYNAME"), CR_Allow }, { TEXT("LOCALIZEDKEYNAME"), CR_Allow },
	{ TEXT("KEYBINDING"), CR_Allow }, { TEXT("COUNTBINDINGTOKEY"), CR_Allow }, { TEXT("FINDKEYBINDS"), CR_Allow },
	{ TEXT("BINDINGTOKEY"), CR_Allow }, { TEXT("NAMECOUNT"), CR_Allow }, { TEXT("CHECKSOUNDPLAYING"), CR_Allow },
	{ TEXT("GETDURATION"), CR_Allow }, { TEXT("BUTTON"), CR_Allow }, { TEXT("PULSE"), CR_Allow },
	{ TEXT("TOGGLE"), CR_Allow }, { TEXT("AXIS"), CR_Allow }, { TEXT("COUNT"), CR_Allow }, { TEXT("ALTMODE"), CR_Allow },
	{ TEXT("PAUSESOUNDS"), CR_Allow }, { TEXT("UNPAUSESOUNDS"), CR_Allow }, { TEXT("STOPSOUNDS"), CR_Allow },
	{ TEXT("SETTEMPMUSICVOLUME"), CR_Allow }, { TEXT("STAT"), CR_Allow }, { TEXT("DISCONNECT"), CR_Allow },
	{ TEXT("RECONNECT"), CR_Allow }, { TEXT("CANCEL"), CR_Allow }, { TEXT("STOPDEMO"), CR_Allow },
	{ TEXT("SUPPRESS"), CR_Allow }, { TEXT("UNSUPPRESS"), CR_Allow }, { TEXT("SET"), CR_Allow },
	{ TEXT("NETSPEED"), CR_Allow }, { TEXT("OPEN"), CR_Allow }, { TEXT("START"), CR_Allow }, { TEXT("MAP"), CR_Allow },
	{ TEXT("SETMOUSE"), CR_Allow }, { TEXT("TOGGLEIME"), CR_Allow },
	{ TEXT("SHOT"), CR_Shot }, { TEXT("FLUSH"), CR_Flush },
	{ TEXT("QUIT"), CR_Ask }, { TEXT("EXIT"), CR_Ask }, { TEXT(":wq"), CR_Ask }, { TEXT(":q!"), CR_Ask },
	{ TEXT("SETRES"), CR_Ask }, { TEXT("TEMPSETRES"), CR_Ask }, { TEXT("TOGGLEFULLSCREEN"), CR_Ask },
	{ TEXT("ENDFULLSCREEN"), CR_Ask }, { TEXT("DEMOREC"), CR_Ask }, { TEXT("DEMOPLAY"), CR_Ask },
	{ TEXT("GAMMA"), CR_Ask }, { TEXT("BRIGHTNESS"), CR_Ask }, { TEXT("CONTRAST"), CR_Ask },
	{ TEXT("SOUND_REBOOT"), CR_Ask },
};

UBOOL GSandboxedCommand( UObject* Caller )
{
	if( GSandboxDepth )
		return 1;
	if( !GTaintCount || !Caller )
		return 0;
	const TCHAR* Names[] = { TEXT("TypedStr"), TEXT("History"), TEXT("BufferedConsoleCommands") };
	for( INT i=0; i<ARRAY_COUNT(Names); i++ )
		if( GTainted( Caller, FindField<UProperty>( Caller->GetClass(), Names[i] ) ) )
			return 1;
	return 0;
}

static ECommandRule RuleFor( const TCHAR* Cmd )
{
	const TCHAR* Str = Cmd;
	// The system paths decide which packages count as downloaded.
	if( ParseCommand(&Str,TEXT("SET")) )
	{
		TCHAR Name[256];
		UClass* Class = ParseToken( Str, Name, ARRAY_COUNT(Name), 1 ) ? FindObject<UClass>( ANY_PACKAGE, Name ) : NULL;
		return Class && Class->IsChildOf(USystem::StaticClass()) ? CR_None : CR_Allow;
	}
	// Anti-cheat mods collect garbage and list the loaded packages and objects.
	if( ParseCommand(&Str,TEXT("OBJ")) )
		return ParseCommand(&Str,TEXT("GARBAGE")) || ParseCommand(&Str,TEXT("LINKERS")) || ParseCommand(&Str,TEXT("LIST")) ? CR_Allow : CR_Ask;
	for( INT i=0; i<ARRAY_COUNT(Rules); i++ )
	{
		Str = Cmd;
		if( ParseCommand(&Str,Rules[i].Verb) )
			return Rules[i].Rule;
	}
	return CR_None;
}

enum EPromptKind { PK_Command, PK_Web, PK_Confirm };

static struct FPrompt
{
	FString Command, Text, Run;
	// Commands and the confirmed keys apart, so a yes to one is no yes to the other.
	TArray<FString> Accepted, Confirmed;
	DOUBLE Shown, Last;
	UBOOL Yes, Muted, Remember, RunWeb;
	BYTE Kind;
	INT Count;
} GPrompt;

static const INT MaxPrompts = 5;

// Command is what a yes accepts, Text what the player reads after the host.
static void Ask( UClient* Client, const TCHAR* Cmd, BYTE Kind, const TCHAR* Text=NULL, UBOOL Remember=0 )
{
	DOUBLE Now = appSeconds();
	if( GPrompt.Shown || GPrompt.Muted || GPrompt.Count>=MaxPrompts || (GPrompt.Last && Now-GPrompt.Last<30.0) || !Client || !Client->Viewports.Num() )
		return;
	GPrompt.Command = FString(Cmd).Left( 1000 );
	GPrompt.Text = Text ? FString(Text).Left( 1000 )
		: FString::Printf( Kind==PK_Web ? TEXT("wants to open: %s") : TEXT("wants to run: %s"), *GPrompt.Command.Left(120) );
	GPrompt.Shown = GPrompt.Last = Now;
	GPrompt.Yes = 0;
	GPrompt.Kind = Kind;
	GPrompt.Remember = Remember;
	GPrompt.Count++;
	// Held keys would keep moving or firing, as when a menu opens.
	if( Client->Viewports(0)->Input )
		Client->Viewports(0)->Input->ResetInput();
}

static void Answer( UBOOL Yes )
{
	if( Yes )
	{
		if( GPrompt.Kind==PK_Confirm )
		{
			new(GPrompt.Confirmed)FString( GPrompt.Command );
			if( GPrompt.Remember )
				GSandboxRemember( *GPrompt.Command );
		}
		else
		{
			new(GPrompt.Accepted)FString( GPrompt.Command );
			GPrompt.Run = GPrompt.Command;
			GPrompt.RunWeb = GPrompt.Kind==PK_Web;
		}
	}
	else
		GPrompt.Muted = 1;
	GPrompt.Shown = 0;
}

UBOOL GSandboxExec( const TCHAR* Cmd, FOutputDevice& Ar, FExec* Target, UClient* Client )
{
	guard(GSandboxExec);
	while( appIsSpace(*Cmd) )
		Cmd++;
	if( GPrompt.Accepted.FindItemIndex(Cmd)!=INDEX_NONE )
		return Target->Exec( Cmd, Ar );
	static FBudget ShotBurst( 3.f, 0.1f ), ShotSession( 50.f, 0.f ), Flush( 1.f, 0.1f );
	switch( RuleFor(Cmd) )
	{
		case CR_Allow:
			return Target->Exec( Cmd, Ar );
		case CR_Shot:
			return ShotSession.Left>=1.f && ShotBurst.Take(1.f) && ShotSession.Take(1.f) && Target->Exec( Cmd, Ar );
		case CR_Flush:
			return Flush.Take(1.f) && Target->Exec( Cmd, Ar );
		case CR_Ask:
			Ask( Client, Cmd, PK_Command );
			return 0;
		default:
		{
			// Exec functions are script, which runs in the sandbox itself. Input aliases are the player's own.
			UViewport* Viewport = Client && Client->Viewports.Num() ? Client->Viewports(0) : NULL;
			return Viewport && Viewport->Actor && ((Viewport->Input && Viewport->Input->Exec(Cmd,Ar)) || Viewport->ScriptExec(Cmd,Ar));
		}
	}
	unguard;
}

static void OpenWeb( UViewport* Viewport, const TCHAR* URL )
{
	// The browser opens beside the game. On Android it takes the screen, and the toggle would be saved to the ini.
#if !__ANDROID__
	if( Viewport->IsFullscreen() )
		Viewport->Exec( TEXT("togglefullscreen") );
#endif
	appLaunchURL( URL, TEXT("") );
}

void GOpenWebPage( UViewport* Viewport, const TCHAR* URL )
{
	guard(GOpenWebPage);
	// A stock page may show a link the server's script wrote into it, so on a server every page is asked about.
	UBOOL Joined = Viewport->Actor && Viewport->Actor->Level->NetMode==NM_Client;
	if( !(GSandboxDepth || Joined) || GPrompt.Accepted.FindItemIndex(URL)!=INDEX_NONE )
		OpenWeb( Viewport, URL );
	else
		Ask( Viewport->GetOuterUClient(), URL, PK_Web );
	unguard;
}

INT GSandboxConfirm( UClient* Client, const TCHAR* Text, const TCHAR* Key, UBOOL Remember )
{
	guard(GSandboxConfirm);
	if( GPrompt.Confirmed.FindItemIndex(Key)!=INDEX_NONE || (Remember && GSandboxRemembered(Key)) )
		return 1;
	if( GPrompt.Muted || (GPrompt.Count>=MaxPrompts && !GPrompt.Shown) || !Client || !Client->Viewports.Num() )
		return 0;
	if( !GPrompt.Shown )
		Ask( Client, Key, PK_Confirm, Text, Remember );
	return -1;
	unguard;
}

UBOOL GSandboxPromptShowing()
{
	return GPrompt.Shown!=0;
}

// The box and its two choices.
struct FPromptLayout
{
	FLOAT X, Y, W, H, Edge, OptionY, OptionH, NoX, YesX, OptionW;
	FPromptLayout( UViewport* Viewport )
	{
		W = Viewport->SizeX * 0.6f;
		H = Viewport->SizeY * 0.22f;
		X = (Viewport->SizeX - W) / 2;
		Y = (Viewport->SizeY - H) / 2;
		Edge = Max( 2.f, Viewport->SizeY / 360.f );
		OptionW = W * 0.28f;
		OptionH = H * 0.24f;
		OptionY = Y + H * 0.46f;
		NoX = X + W * 0.16f;
		YesX = X + W * 0.56f;
	}
};

// A press or tap only answers once the prompt has shown for a while, so one already under way does not.
static UBOOL Fresh()
{
	return appSeconds()-GPrompt.Shown>=1.0;
}

UBOOL GSandboxPromptTap( UViewport* Viewport, FLOAT X, FLOAT Y )
{
	if( !GPrompt.Shown )
		return 0;
	FPromptLayout L( Viewport );
	if( Fresh() && Y>=L.OptionY && Y<L.OptionY+L.OptionH )
	{
		if( X>=L.NoX && X<L.NoX+L.OptionW )
			Answer( 0 );
		else if( X>=L.YesX && X<L.YesX+L.OptionW )
			Answer( 1 );
	}
	return 1;
}

UBOOL GSandboxPromptInput( UViewport* Viewport, EInputKey Key, EInputAction State )
{
	// Switch games confirm with A, the right face button, as the menus do.
#ifdef __SWITCH__
	constexpr EInputKey PadConfirm = IK_Joy2, PadBack = IK_Joy1;
#else
	constexpr EInputKey PadConfirm = IK_Joy1, PadBack = IK_Joy2;
#endif
	if( !GPrompt.Shown )
		return 0;
	if( State!=IST_Press || !Fresh() )
		return 1;
	switch( Key )
	{
		case IK_Tab: case IK_Left: case IK_Right: case IK_Up: case IK_Down:
		case IK_Joy13: case IK_Joy14: case IK_Joy15: case IK_Joy16:
			GPrompt.Yes = !GPrompt.Yes;
			break;
		case IK_Enter: case PadConfirm:
			Answer( GPrompt.Yes );
			break;
		case IK_Escape: case PadBack:
			Answer( 0 );
			break;
		default:
			break;
	}
	return 1;
}

void GSandboxPromptTick( UViewport* Viewport )
{
	guard(GSandboxPromptTick);
	if( GPrompt.Shown && appSeconds()-GPrompt.Shown>20.0 )
		Answer( 0 );
	if( GPrompt.Run.Len() && Viewport )
	{
		FString Run = GPrompt.Run;
		GPrompt.Run = TEXT("");
		FSandboxScope Sandbox( 1 );
		if( GPrompt.RunWeb )
			OpenWeb( Viewport, *Run );
		else
			Viewport->Exec( *Run, *GLog );
	}
	unguard;
}

void GSandboxPromptReset()
{
	// A question still showing belongs to the server left behind.
	GPrompt.Shown = 0;
	GPrompt.Run = TEXT("");
	GPrompt.Muted = 0;
	GPrompt.Count = 0;
	GPrompt.Last = 0;
	GPrompt.Accepted.Empty();
	GPrompt.Confirmed.Empty();
}

UFont* GMenuFont( FLOAT Height, UFont* Fallback )
{
	static UBOOL Missing[10];
	INT i = Clamp( appRound( (Height-8.f) / 2.f ), 0, 9 );
	UFont* Font = Missing[i] ? NULL : LoadObject<UFont>( NULL, *FString::Printf( TEXT("2K4Fonts.Verdana%i"), 8+2*i ), NULL, LOAD_NoWarn|LOAD_Quiet, NULL );
	Missing[i] = !Font;
	return Font ? Font : Fallback;
}

void GSandboxPromptDraw( UViewport* Viewport )
{
	guard(GSandboxPromptDraw);
	UCanvas* Canvas = Viewport->Canvas;
	UFont* Font = Canvas->MedFont ? Canvas->MedFont : Canvas->SmallFont;
	if( !GPrompt.Shown || !Font )
		return;
	DECLARE_STATIC_UOBJECT( UProxyBitmapMaterial, Solid,
	{
		static FSolidColorTexture White( FColor(255,255,255) );
		Solid->SetTextureInterface( &White );
	});
	// DrawTile only blends textures, so the dimming wraps the solid colour itself.
	DECLARE_STATIC_UOBJECT( UFinalBlend, Dim,
	{
		Dim->Material = Solid;
		Dim->FrameBufferBlending = FB_AlphaBlend;
		Dim->ZWrite = Dim->ZTest = 0;
	});
	FPromptLayout L( Viewport );
	UFont* Big = GMenuFont( Viewport->SizeY / 36.f, Font );
	UFont* Small = GMenuFont( Viewport->SizeY / 51.f, Font );
	FPlane Blue( 0.18f, 0.44f, 0.85f, 1.f );
	auto Fill = [&]( FLOAT X, FLOAT Y, FLOAT W, FLOAT H, FPlane Color )
	{
		Canvas->DrawTile( Solid, X, Y, W, H, 0, 0, 1, 1, 0, Color, FPlane(0,0,0,0) );
	};
	auto Frame = [&]( FLOAT X, FLOAT Y, FLOAT W, FLOAT H )
	{
		Fill( X, Y, W, L.Edge, Blue );
		Fill( X, Y+H-L.Edge, W, L.Edge, Blue );
		Fill( X, Y, L.Edge, H, Blue );
		Fill( X+W-L.Edge, Y, L.Edge, H, Blue );
	};
	UFont* OldFont = Canvas->Font;

	Canvas->FontScaleX = Canvas->FontScaleY = 1.f;
	Canvas->ColorModulate = FPlane( 1.f, 1.f, 1.f, 1.f );
	Canvas->bCenter = Canvas->bForceAlpha = 0;
	Canvas->Style = STY_Alpha;
	Canvas->Z = 1.f;
	FString Host = GSandboxOrigin.Len() ? GSandboxOrigin.Left(64) : FString(TEXT("The server"));
	FString Text = FString::Printf( TEXT("%s %s"), *Host, *GPrompt.Text );
	Canvas->SetClip( L.X + L.Edge * 4, 0, L.W - L.Edge * 8, Viewport->SizeY );
	INT XL, YL;
	Canvas->WrappedStrLenf( Small, XL, YL, TEXT("%s"), *Text );
	// A long message grows the box upwards so all of it shows and the answers stay put.
	FLOAT Pad = L.H * 0.07f, TextY = Min( L.Y + Pad, L.OptionY - Pad - YL ), Top = Min( L.Y, TextY - Pad );
	Canvas->DrawTile( Dim, 0, 0, Viewport->SizeX, Viewport->SizeY, 0, 0, 1, 1, 0, FPlane(0.f,0.f,0.f,0.7f), FPlane(0,0,0,0) );
	Fill( L.X, Top, L.W, L.Y + L.H - Top, FPlane(0.02f,0.03f,0.05f,1.f) );
	Frame( L.X, Top, L.W, L.Y + L.H - Top );
	Canvas->CurX = 0;
	Canvas->CurY = TextY;
	Canvas->Color = FColor( 255, 255, 255 );
	Canvas->WrappedPrintf( Small, 1, TEXT("%s"), *Text );
	Canvas->SetClip( 0, 0, Viewport->SizeX, Viewport->SizeY );
	Canvas->Font = Big;
	const TCHAR* Labels[2] = { TEXT("No"), TEXT("Yes") };
	for( INT i=0; i<2; i++ )
	{
		FLOAT X = i ? L.YesX : L.NoX;
		if( (i!=0)==(GPrompt.Yes!=0) )
			Fill( X, L.OptionY, L.OptionW, L.OptionH, Blue );
		else
			Frame( X, L.OptionY, L.OptionW, L.OptionH );
		Canvas->DrawTextJustified( 1, X, L.OptionY, X + L.OptionW, L.OptionY + L.OptionH, TEXT("%s"), Labels[i] );
	}
#if __ANDROID__
	const TCHAR* Hint = TEXT("Tap an answer");
#else
	const TCHAR* Hint = TEXT("Tab switches   Enter chooses   Esc is No");
#endif
	Canvas->Font = Small;
	Canvas->Color = FColor( 170, 175, 185 );
	Canvas->DrawTextJustified( 1, L.X, L.Y + L.H * 0.74f, L.X + L.W, L.Y + L.H, TEXT("%s"), Hint );
	Canvas->Font = OldFont;
	if( Canvas->pCanvasUtil )
		Canvas->pCanvasUtil->Flush();
	unguard;
}
