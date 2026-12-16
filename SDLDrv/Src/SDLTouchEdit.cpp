/*=============================================================================
	SDLTouchEdit.cpp: The layout editor of the on-screen controls.
=============================================================================*/

#include "SDLDrv.h"

// Strip items, then the add grid's kinds from EI_Kind on.
enum { EI_Add, EI_Cancel, EI_Done, EI_Smaller, EI_Bigger, EI_Remove, EI_Trash, EI_Mirror, EI_Kind = 100 };
static const TCHAR* ItemCaptions[] = { TEXT("Add"), TEXT("Cancel"), TEXT("Done"), TEXT("-"), TEXT("+"), TEXT("Remove"), TEXT("Drop here to remove"), TEXT("Mirror") };

static const INT EditColumns = 7;

struct FEditItem
{
	INT Id;
	FLOAT X, Y, W, H;
};

//
// What can be tapped: the strip along the top of the safe area, narrow enough to leave the corners to buttons,
// or the add grid while it is open. While a button is dragged the strip is only the place to drop it to remove it.
//
static INT EditItems( USDLViewport* V, FEditItem* Items )
{
	FLOAT SL, ST, SR, SB;
	V->VJSafeArea( SL, ST, SR, SB );
	FLOAT H = V->SizeY * 0.1f, W = V->SizeY * 0.24f, Gap = V->SizeY * 0.02f, Mid = (SL + SR) * 0.5f;
	INT Count = 0;
	if( V->VJEditAdding )
	{
		UBOOL HasWeapon = 0;
		for( INT i=0; i<V->VJEdit.Num(); i++ )
			HasWeapon |= V->VJEdit(i).Kind == VJK_Weapon;
		FLOAT Cell = V->SizeY * 0.16f;
		INT Kinds = VJK_Count - 1 - HasWeapon;
		FLOAT Left = Mid - EditColumns * Cell * 0.5f, Top = V->SizeY * 0.5f - ((Kinds + EditColumns - 1) / EditColumns) * Cell * 0.5f;
		for( INT k=1; k<VJK_Count; k++ )
			if( k != VJK_Weapon || !HasWeapon )
			{
				FEditItem& I = Items[Count];
				I.Id = EI_Kind + k;
				I.X = Left + (Count % EditColumns) * Cell;
				I.Y = Top + (Count / EditColumns) * Cell;
				I.W = I.H = Cell;
				Count++;
			}
		return Count;
	}
	INT Ids[5];
	if( V->VJEditDrag.Finger && V->VJEditMoved )
	{
		if( V->VJEditSel <= 0 )
			return 0;
		Ids[Count++] = EI_Trash;
	}
	else
	{
		if( V->VJEditSel >= 0 )
		{
			Ids[Count++] = EI_Smaller;
			Ids[Count++] = EI_Bigger;
			if( V->VJEditSel > 0 )
				Ids[Count++] = EI_Remove;
		}
		else
		{
			if( V->VJEdit.Num() < VJMaxButtons )
				Ids[Count++] = EI_Add;
			Ids[Count++] = EI_Mirror;
		}
		Ids[Count++] = EI_Cancel;
		Ids[Count++] = EI_Done;
	}
	FLOAT ItemW = Count == 1 ? W * 3.f + Gap * 2.f : W;
	FLOAT X = Mid - (Count * ItemW + (Count - 1) * Gap) * 0.5f;
	for( INT i=0; i<Count; i++ )
	{
		Items[i].Id = Ids[i];
		Items[i].X = X + i * (ItemW + Gap);
		Items[i].Y = ST + Gap;
		Items[i].W = ItemW;
		Items[i].H = H;
	}
	return Count;
}

static INT EditHit( FEditItem* Items, INT Count, FLOAT X, FLOAT Y )
{
	for( INT i=0; i<Count; i++ )
		if( X >= Items[i].X && X < Items[i].X + Items[i].W && Y >= Items[i].Y && Y < Items[i].Y + Items[i].H )
			return Items[i].Id;
	return INDEX_NONE;
}

static void DrawQuad( FCanvasUtil* CU, UMaterial* Material, FLOAT X, FLOAT Y, FLOAT W, FLOAT H, FColor Color )
{
	CU->DrawTile( X, Y, X + W, Y + H, 0.f, 0.f, 1.f, 1.f, 0.f, Material, Color );
}

static void EditArea( USDLViewport* V, FLOAT* Area )
{
	V->VJLayoutArea( Area[0], Area[1], Area[2], Area[3] );
	Area[4] = V->SizeY / VJUnits;
}

//
// Opens the editor on a copy of the layout in pixels. The game and the menu under it get no input until it closes.
//
void USDLViewport::VJEditOpen()
{
	guard(USDLViewport::VJEditOpen);
	VJSync();
	VJRelease();
	VJEdit = VJButtons;
	for( INT i=0; i<VJEdit.Num(); i++ )
	{
		FVJButton& B = VJEdit(i);
		VJPlace( B, B.X, B.Y, B.R );
	}
	EditArea( this, VJEditArea );
	VJEditSel = INDEX_NONE;
	VJEditAdding = 0;
	VJEditing = 1;
	// A key that opened the editor gets its release here, the menu under it would hold it.
	if( GUIController )
		GUIController->ResetInput();
	if( Input )
		Input->ResetInput();
	UpdateMouseGrabState();
	unguard;
}

//
// Back to layout units, each button measured from its nearer side, so it keeps its distance from that edge on other screens.
//
void USDLViewport::VJEditToLayout()
{
	const FLOAT SL = VJEditArea[0], SR = VJEditArea[2], SB = VJEditArea[3], U = VJEditArea[4];
	for( INT i=0; i<VJEdit.Num(); i++ )
	{
		FVJButton& B = VJEdit(i);
		B.X = (B.X < (SL + SR) * 0.5f ? B.X - SL : B.X - SR) / U;
		B.Y = (SB - B.Y) / U;
		B.R /= U;
	}
}

void USDLViewport::VJEditClose( UBOOL Save )
{
	guard(USDLViewport::VJEditClose);
	if( Save )
	{
		VJEditToLayout();
		USDLClient* Client = GetOuterUSDLClient();
		Client->VirtualJoystickLayout = VJFormatLayout( VJEdit );
		Client->SaveConfig();
	}
	VJEdit.Empty();
	// The rest of this frame's events, like the mouse SDL makes from the lifting finger, still stop here.
	VJEditing = 2;
	unguard;
}

void USDLViewport::VJEditResize( FLOAT R )
{
	FVJButton& B = VJEdit(VJEditSel);
	B.R = Clamp( R, VJMinR * VJEditArea[4], VJMaxR * VJEditArea[4] );
	VJClamp( B.X, B.Y, B.R );
}

//
// Tap a button to select it, drag it to move it, pinch with a second finger to resize it.
// Strip items and the add grid act on lift, over the item the finger went down on.
//
void USDLViewport::VJEditPointer( SDL_TouchID Touch, SDL_FingerID Finger, Uint32 Phase, FLOAT X, FLOAT Y )
{
	guard(USDLViewport::VJEditPointer);
	auto Owns = [&]( const FVJPointer& P ) { return P.Finger && P.Finger == Finger && P.Touch == Touch; };
	auto Hold = [&]( FVJPointer& P ) { P.Touch = Touch; P.Finger = Finger; P.X = X; P.Y = Y; };
	FEditItem Items[VJK_Count + 5];
	INT Count = EditItems( this, Items );
	if( Phase == SDL_EVENT_FINGER_DOWN )
	{
		if( VJEditDrag.Finger && !VJEditPinch.Finger )
		{
			Hold( VJEditPinch );
			VJEditPinchDist = Max( (FLOAT)appSqrt( Square(X - VJEditDrag.X) + Square(Y - VJEditDrag.Y) ), 1.f );
			VJEditPinchR = VJEdit(VJEditSel).R;
			return;
		}
		if( VJEditDrag.Finger || VJEditPressing.Finger )
			return;
		INT Id = EditHit( Items, Count, X, Y );
		if( Id != INDEX_NONE || VJEditAdding )
		{
			Hold( VJEditPressing );
			VJEditPress = Id;
			return;
		}
		INT i = VJEdit.Num() - 1;
		while( i >= 0 && Square(X - VJEdit(i).X) + Square(Y - VJEdit(i).Y) >= Square(VJEdit(i).R * 1.2f) )
			i--;
		VJEditSel = i;
		if( i < 0 )
			return;
		// The touched button comes to the front. Move stays first, the game tries it last.
		if( i > 0 )
		{
			FVJButton B = VJEdit(i);
			VJEdit.Remove( i );
			VJEditSel = VJEdit.AddItem( B );
		}
		Hold( VJEditDrag );
		VJEditMoved = 0;
		return;
	}
	if( Phase == SDL_EVENT_FINGER_MOTION )
	{
		if( Owns( VJEditDrag ) )
		{
			// A tap that wobbles a little only selects.
			if( !VJEditMoved && Square(X - VJEditDrag.X) + Square(Y - VJEditDrag.Y) < Square(SizeY * 0.015f) )
				return;
			VJEditMoved = 1;
			VJEdit(VJEditSel).X += X - VJEditDrag.X;
			VJEdit(VJEditSel).Y += Y - VJEditDrag.Y;
			Hold( VJEditDrag );
		}
		else if( Owns( VJEditPinch ) )
			Hold( VJEditPinch );
		else
			return;
		const FLOAT Spread = appSqrt( Square(VJEditPinch.X - VJEditDrag.X) + Square(VJEditPinch.Y - VJEditDrag.Y) );
		VJEditResize( VJEditPinch.Finger ? VJEditPinchR * Spread / VJEditPinchDist : VJEdit(VJEditSel).R );
		return;
	}
	if( Owns( VJEditPinch ) )
		VJEditPinch.Finger = 0;
	else if( Owns( VJEditDrag ) )
	{
		if( Phase == SDL_EVENT_FINGER_UP && EditHit( Items, Count, X, Y ) == EI_Trash )
		{
			VJEdit.Remove( VJEditSel );
			VJEditSel = INDEX_NONE;
		}
		VJEditDrag.Finger = VJEditPinch.Finger = 0;
	}
	else if( Owns( VJEditPressing ) )
	{
		VJEditPressing.Finger = 0;
		INT Id = EditHit( Items, Count, X, Y );
		if( Phase != SDL_EVENT_FINGER_UP || Id != VJEditPress )
			return;
		if( Id == EI_Add )
			VJEditAdding = 1;
		else if( Id == EI_Cancel || Id == EI_Done )
			VJEditClose( Id == EI_Done );
		else if( Id == EI_Smaller || Id == EI_Bigger )
			VJEditResize( VJEdit(VJEditSel).R * (Id == EI_Bigger ? 1.15f : 1.f / 1.15f) );
		else if( Id == EI_Mirror )
		{
			// Swaps the sides, the move stick's half of the screen with it.
			for( INT i=0; i<VJEdit.Num(); i++ )
				VJEdit(i).X = VJEditArea[0] + VJEditArea[2] - VJEdit(i).X;
		}
		else if( Id == EI_Remove )
		{
			VJEdit.Remove( VJEditSel );
			VJEditSel = INDEX_NONE;
		}
		else
		{
			// A tap in the grid adds that kind in the middle, selected. A tap beside it closes the grid.
			if( Id >= EI_Kind )
			{
				FVJButton B = {};
				B.Kind = Id - EI_Kind;
				B.X = SizeX * 0.5f;
				B.Y = SizeY * 0.5f;
				B.R = VJEditArea[4] * 34.f;
				VJEditSel = VJEdit.AddItem( B );
			}
			VJEditAdding = 0;
		}
	}
	unguard;
}

//
// The editor fills the screen over the menus. The move stick's half is lit, a thumb there puts a floating stick down.
//
void USDLViewport::RenderTopOverlay()
{
	guard(USDLViewport::RenderTopOverlay);
	if( VJEditing != 1 || !Canvas->pCanvasUtil )
		return;
	// A resize or rotation keeps every button where it is on the layout.
	FLOAT Area[5];
	EditArea( this, Area );
	if( appMemcmp( Area, VJEditArea, sizeof(Area) ) )
	{
		VJEditToLayout();
		appMemcpy( VJEditArea, Area, sizeof(Area) );
		for( INT i=0; i<VJEdit.Num(); i++ )
		{
			FVJButton& B = VJEdit(i);
			VJPlace( B, B.X, B.Y, B.R );
		}
	}
	FCanvasUtil* CU = Canvas->pCanvasUtil;
	UMaterial* White = WhiteBlend();
	UFont* Fallback = Canvas->MedFont ? Canvas->MedFont : Canvas->SmallFont;
	UFont* Font = GMenuFont( SizeY / 30.f, Fallback );
	UFont* Small = GMenuFont( SizeY / 42.f, Fallback );
	UFont* OldFont = Canvas->Font;
	Canvas->FontScaleX = Canvas->FontScaleY = 1.f;
	Canvas->ColorModulate = FPlane( 1.f, 1.f, 1.f, 1.f );
	Canvas->bCenter = Canvas->bForceAlpha = 0;
	Canvas->Style = STY_Alpha;
	Canvas->Z = 1.f;
	Canvas->SetClip( 0, 0, SizeX, SizeY );

	DrawQuad( CU, White, 0, 0, SizeX, SizeY, FColor(8,10,14,245) );
	FLOAT Half = SizeX * 0.5f;
	DrawQuad( CU, White, VJEdit(0).X < Half ? 0.f : Half, 0, Half, SizeY, FColor(255,255,255,14) );
	for( INT i=0; i<VJEdit.Num(); i++ )
	{
		const FVJButton& B = VJEdit(i);
		VJDrawButton( CU, B.Kind, B.X, B.Y, B.R, i == VJEditSel, 1.f );
		if( i == VJEditSel )
			DrawRingSector( CU, White, B.X, B.Y, B.R * 1.08f, B.R * 1.08f + Max( 2.f, SizeY / 300.f ), 0.f, 2.f * PI, 0.f, FColor(255,255,255,230) );
	}
	Canvas->Color = FColor( 255, 255, 255, 230 );
	for( INT i=0; i<VJEdit.Num(); i++ )
		VJDrawCaption( Font, GVJKinds[VJEdit(i).Kind].Caption, VJEdit(i).X, VJEdit(i).Y, VJEdit(i).R );

	FEditItem Items[VJK_Count + 5];
	INT Count = EditItems( this, Items );
	if( VJEditAdding && Count )
	{
		FLOAT Pad = Items[0].W * 0.25f, Bottom = Items[Count - 1].Y + Items[Count - 1].H;
		DrawQuad( CU, White, Items[0].X - Pad, Items[0].Y - Pad, Items[0].W * Min( Count, EditColumns ) + Pad * 2.f, Bottom - Items[0].Y + Pad * 2.f, FColor(24,28,36,250) );
	}
	for( INT i=0; i<Count; i++ )
	{
		const FEditItem& I = Items[i];
		UBOOL Pressed = VJEditPressing.Finger && VJEditPress == I.Id;
		if( I.Id >= EI_Kind )
		{
			VJDrawButton( CU, I.Id - EI_Kind, I.X + I.W * 0.5f, I.Y + I.H * 0.5f, I.W * 0.4f, Pressed, 1.f );
			Canvas->Color = FColor( 255, 255, 255, 230 );
			VJDrawCaption( Font, GVJKinds[I.Id - EI_Kind].Caption, I.X + I.W * 0.5f, I.Y + I.H * 0.5f, I.W * 0.4f );
			continue;
		}
		FColor Back = I.Id == EI_Done ? FColor(46,112,217,240) : I.Id == EI_Trash ? FColor(190,55,45,220) : FColor(44,50,62,240);
		if( Pressed )
			Back = FColor( Min(Back.R + 40, 255), Min(Back.G + 40, 255), Min(Back.B + 40, 255), Back.A );
		DrawQuad( CU, White, I.X, I.Y, I.W, I.H, Back );
		Canvas->Font = Font;
		Canvas->Color = FColor( 255, 255, 255 );
		Canvas->DrawTextJustified( 1, I.X, I.Y, I.X + I.W, I.Y + I.H, TEXT("%s"), ItemCaptions[I.Id] );
	}
	// The dragged button over the strip, so it shows where it is dropped.
	if( VJEditDrag.Finger && VJEditMoved )
	{
		const FVJButton& B = VJEdit(VJEditSel);
		VJDrawButton( CU, B.Kind, B.X, B.Y, B.R, 1, 1.f );
		Canvas->Color = FColor( 255, 255, 255, 230 );
		VJDrawCaption( Font, GVJKinds[B.Kind].Caption, B.X, B.Y, B.R );
	}
	if( !VJEditAdding && !VJEditDrag.Finger )
	{
		FLOAT SL, ST, SR, SB;
		VJSafeArea( SL, ST, SR, SB );
		FLOAT Top = ST + SizeY * 0.14f;
		Canvas->Font = Small;
		Canvas->Color = FColor( 170, 175, 185 );
		Canvas->DrawTextJustified( 1, 0, Top, SizeX, Top + SizeY * 0.05f, TEXT("%s"),
			VJEditSel >= 0 ? TEXT("Drag to move, pinch or use - and + to resize") : TEXT("Tap a button to change it, or add one") );
	}
	CU->Flush();
	Canvas->Font = OldFont;
	unguard;
}

/*-----------------------------------------------------------------------------
	The End.
-----------------------------------------------------------------------------*/
