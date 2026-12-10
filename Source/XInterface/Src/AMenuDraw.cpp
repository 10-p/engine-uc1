/*=============================================================================
	AMenuDraw.cpp: drawing a menu (DrawMenu and every widget renderer), text with fonts, tab stops, ellipsis and
	word wrap, and the layout natives of string lists, deco text and scroll bars.
=============================================================================*/

#include "AMenuPrivate.h"

/*-----------------------------------------------------------------------------
	Helpers.
-----------------------------------------------------------------------------*/

// Offsets a box drawn at X,Y by its pivot (TU 0x0020c0a0).
void MenuCalcPivot( BYTE DrawPivot, FLOAT& X, FLOAT& Y, FLOAT XL, FLOAT YL )
{
	switch( DrawPivot )
	{
		case DP_UpperMiddle:	X -= XL*0.5f;					break;
		case DP_UpperRight:		X -= XL;						break;
		case DP_MiddleRight:	X -= XL;		Y -= YL*0.5f;	break;
		case DP_LowerRight:		X -= XL;		Y -= YL;		break;
		case DP_LowerMiddle:	X -= XL*0.5f;	Y -= YL;		break;
		case DP_LowerLeft:						Y -= YL;		break;
		case DP_MiddleLeft:						Y -= YL*0.5f;	break;
		case DP_MiddleMiddle:	X -= XL*0.5f;	Y -= YL*0.5f;	break;
	}
}

// Bounds that nothing has extended yet.
static inline void EmptyBounds( FRenderBounds& B )
{
	B.X1 = B.Y1 = 3.4028235e+38f;
	B.X2 = B.Y2 = -3.4028235e+38f;
	B.PosX = B.PosY = 0.f;
}

// A texel box drawn as one tile; Box = U, V, UL, VL, X, Y, XL, YL (TU 0x00202d50).
static void DrawTileBox( UCanvas* C, UMaterial* Material, const FLOAT* Box )
{
	C->CurX = Box[4];
	C->CurY = Box[5];
	C->DrawTile( Material, C->OrgX + Box[4], C->OrgY + Box[5], Box[6], Box[7], Box[0], Box[1], Box[2], Box[3], C->Z, C->Color.Plane(), FPlane(0,0,0,0) );
}

// A texel box drawn nine-sliced: unscaled corners, edges and centre stretched from the middle texel row and column
// (TU 0x00202dd0).
static void DrawTileStretched( UCanvas* C, UMaterial* Material, const FLOAT* Box )
{
	const FLOAT U=Box[0], V=Box[1], UL=Box[2], VL=Box[3], X=Box[4], Y=Box[5], XL=Box[6], YL=Box[7];
	const FLOAT CW = Min( XL*0.5f, UL*0.5f ), CH = Min( YL*0.5f, VL*0.5f );
	FLOAT T[8] = { U, V, CW, CH, X, Y, CW, CH };
	DrawTileBox( C, Material, T );
	T[0] = U + UL - CW;	T[4] = X + XL - CW;
	DrawTileBox( C, Material, T );
	T[0] = U;			T[1] = V + VL - CH;	T[4] = X;	T[5] = Y + YL - CH;
	DrawTileBox( C, Material, T );
	T[0] = U + UL - CW;	T[4] = X + XL - CW;
	DrawTileBox( C, Material, T );
	const FLOAT W = XL - 2.f*CW, H = YL - 2.f*CH;
	if( W > 0.f )
	{
		FLOAT E[8] = { U + UL*0.5f, V, 1.f, CH, X + CW, Y, W, CH };
		DrawTileBox( C, Material, E );
		E[1] = V + VL - CH;	E[5] = Y + YL - CH;
		DrawTileBox( C, Material, E );
	}
	if( H > 0.f )
	{
		FLOAT E[8] = { U, V + VL*0.5f, CW, 1.f, X, Y + CH, CW, H };
		DrawTileBox( C, Material, E );
		E[0] = U + UL - CW;	E[4] = X + XL - CW;
		DrawTileBox( C, Material, E );
	}
	if( W > 0.f && H > 0.f )
	{
		FLOAT E[8] = { U + UL*0.5f, V + VL*0.5f, 1.f, 1.f, X + CW, Y + CH, W, H };
		DrawTileBox( C, Material, E );
	}
}

// An additive box over normalised bounds, for the DrawRenderBounds and DrawScrollAreas debug modes; the boxes of
// widgets drawn by type are not scaled by ResScale (TU 0x00205680 tail, 0x00205a20 tail, 0x00204600).
void AMenuBase::DrawDebugBox( UCanvas* C, FLOAT X1, FLOAT Y1, FLOAT X2, FLOAT Y2, UBOOL bResScale )
{
	FLOAT SX = bResScale ? C->ClipX * ResScaleX : C->ClipX, SY = bResScale ? C->ClipY * ResScaleY : C->ClipY;
	C->CurX = X1 * SX;
	C->CurY = Y1 * SY;
	C->Color = FColor(255,255,255,128);
	C->Style = STY_Additive;
	UMaterial* Texture = (UMaterial*)StaticFindObject( UTexture::StaticClass(), ANY_PACKAGE, TEXT("DefaultTexture") );
	C->DrawTile( Texture, C->OrgX + C->CurX, C->OrgY + C->CurY, (X2 - X1) * SX, (Y2 - Y1) * SY, 0, 0, 128, 128, C->Z, C->Color.Plane(), FPlane(0,0,0,0) );
}

// Whether a widget is drawn focused: the menu has the focus, is not fading out or dimming, and the widget has the
// focus or receives keys by default (TU 0x00202ce0).
UBOOL AMenuBase::ShowAsFocused( FMenuActiveWidget* W )
{
	return bHasFocus
		&& (CrossFadeLevel >= 1.f || CrossFadeDir == MENU_TD_In)
		&& (ModulateLevel >= 1.f || ModulateDir == MENU_TD_In)
		&& (W->bHasFocus || W == DefaultWidget());
}

/*-----------------------------------------------------------------------------
	Sprites.
-----------------------------------------------------------------------------*/

// TU 0x002030e0
void AMenuBase::DrawMenuSprite( UCanvas* C, FMenuSprite* S, FRenderBounds& B )
{
	if( S->bHidden || !S->WidgetTexture )
		return;
	FIntBox& TC = S->TextureCoords;
	if( TC.X1 == 0 && TC.Y1 == 0 && TC.X2 == 0 && TC.Y2 == 0 )
	{
		TC.X2 = S->WidgetTexture->MaterialUSize() - 1;
		TC.Y2 = S->WidgetTexture->MaterialVSize() - 1;
	}
	FLOAT Box[8];
	Box[0] = TC.X1;
	Box[1] = TC.Y1;
	Box[2] = (TC.X2 - TC.X1) + 1;
	Box[3] = (TC.Y2 - TC.Y1) + 1;
	Box[4] = S->PosX * C->ClipX;
	Box[5] = S->PosY * C->ClipY;
	// The Title Update keeps the bg06 backdrop at full width below 640 pixels (TU 0x002030e0).
	if( GTitleUpdate && ResScaleX < 1.f && S->WidgetTexture->GetFName() == MenuNames().bg06 )
		S->ScaleX = 1.f;
	if( S->ScaleMode == MSM_Fit || S->ScaleMode == MSM_FitStretch )
	{
		Box[6] = S->ScaleX * C->ClipX;
		Box[7] = S->ScaleY * C->ClipY;
	}
	else
	{
		Box[6] = S->ScaleX * ResScaleX * Box[2];
		Box[7] = ResScaleY * S->ScaleY * Box[3];
	}
	MenuCalcPivot( S->DrawPivot, Box[4], Box[5], Box[6], Box[7] );
	B.X1 = Min( B.X1, Box[4] / CanvasSizeX );
	B.Y1 = Min( B.Y1, Box[5] / CanvasSizeY );
	B.X2 = Max( B.X2, (Box[6] + Box[4]) / CanvasSizeX );
	B.Y2 = Max( B.Y2, (Box[7] + Box[5]) / CanvasSizeY );
	B.PosX = S->PosX;
	B.PosY = S->PosY;
	C->Style = S->RenderStyle;
	C->Color = S->DrawColor;
	if( S->ScaleMode == MSM_Stretch || S->ScaleMode == MSM_FitStretch )
		DrawTileStretched( C, S->WidgetTexture, Box );
	else
		DrawTileBox( C, S->WidgetTexture, Box );
}

/*-----------------------------------------------------------------------------
	Text.
-----------------------------------------------------------------------------*/

// Of the font mappings for Font, the one whose ResX is nearest the canvas width (TU 0x00203370).
void AMenuBase::RemapFont( UFont*& Font, FLOAT& ScaleX, FLOAT& ScaleY )
{
	INT Best = -1;
	FLOAT BestDistance = 0.f;
	for( INT i=0; i<FontMappings.Num(); i++ )
	{
		if( FontMappings(i).OrigFont != Font )
			continue;
		FLOAT Distance = Abs( (FLOAT)FontMappings(i).ResX - CanvasSizeX );
		if( Best < 0 || Distance < BestDistance )
		{
			Best = i;
			BestDistance = Distance;
		}
	}
	if( Best >= 0 )
	{
		Font = FontMappings(Best).DestFont;
		ScaleX *= FontMappings(Best).ScaleAdjustment;
		ScaleY *= FontMappings(Best).ScaleAdjustment;
	}
}

// A text widget's font and scale: mapped and scaled to the resolution unless bNoFontRemapping.
void AMenuBase::MenuTextFont( FMenuText* T, UFont*& Font, FLOAT& ScaleX, FLOAT& ScaleY )
{
	Font = T->MenuFont;
	ScaleX = T->ScaleX;
	ScaleY = T->ScaleY;
	if( !T->bNoFontRemapping )
	{
		RemapFont( Font, ScaleX, ScaleY );
		ScaleY *= ResScaleY;
		ScaleX *= ResScaleX;
	}
}

// Measures, and draws when bDraw, a text split into segments at each "\t", each segment at its tab stop
// (TU 0x00203f60).
void AMenuBase::DrawTextSegments( UCanvas* C, FMenuText* T, const FString& Str, FRenderBounds& B, UBOOL bDraw )
{
	if( !T->Text.Len() )
		return;
	// The Title Update widens MenuLiveAutoUpdate's word-wrapped texts (TU 0x00203f60).
	if( GTitleUpdate && T->bWordWrap == 1 && T->MaxSizeX == 0.6f && MenuNamed( this, MenuNames().MenuLiveAutoUpdate ) )
		T->MaxSizeX = 0.85f;
	UFont* Font;
	FLOAT SX, SY;
	MenuTextFont( T, Font, SX, SY );
	const TCHAR* P = *Str;
	INT Segment = 0;
	do
	{
		TCHAR Text[1024];
		INT n = 0;
		while( n < 1023 )
		{
			TCHAR c = *P;
			if( c == 0 )
				break;
			if( c == '\\' && P[1] == 't' )
			{
				P += 2;
				break;
			}
			P++;
			Text[n++] = c;
		}
		Text[n] = 0;
		FLOAT PosX;
		if( Segment == 0 )
			PosX = T->PosX;
		else if( Segment - 1 > 7 )
			return;
		else
			PosX = T->TabStops[Segment-1];
		FLOAT PosY = T->PosY;
		FLOAT X = PosX * C->ClipX;
		FLOAT Y = PosY * C->ClipY;
		C->CurX = X;
		C->CurY = Y;
		C->SpaceX = (FLOAT)T->Kerning;
		if( T->bWordWrap == 0 )
			C->ClipX = CanvasSizeX;
		else
			C->ClipX = T->MaxSizeX * CanvasSizeX + X;
		INT XL = 0, YL = 0;
		if( T->bWordWrap == 0 )
			C->ClippedStrLen( Font, SX, SY, XL, YL, Text );
		else
			C->WrappedStrLenf( Font, SX, SY, XL, YL, TEXT("%s"), Text );
		MenuCalcPivot( T->DrawPivot, X, Y, (FLOAT)XL, (FLOAT)YL );
		B.X1 = Min( B.X1, X / CanvasSizeX );
		B.Y1 = Min( B.Y1, Y / CanvasSizeY );
		B.X2 = Max( B.X2, ((FLOAT)XL + X) / CanvasSizeX );
		B.Y2 = Max( B.Y2, ((FLOAT)YL + Y) / CanvasSizeY );
		if( Segment == 0 )
		{
			B.PosX = PosX;
			B.PosY = PosY;
		}
		if( bDraw )
		{
			C->CurX = X;
			C->CurY = Y;
			C->SpaceX = (FLOAT)T->Kerning;
			C->Style = T->RenderStyle;
			C->Color = T->DrawColor;
			if( T->bWordWrap == 0 )
				C->ClippedPrint( Font, SX, SY, 0, Text );
			else
				C->WrappedPrintf( Font, SX, SY, 1, TEXT("%s"), Text );
		}
		Segment++;
	} while( *P );
	if( T->bWordWrap )
		C->ClipX = CanvasSizeX;
}

// A text widget, shortened with "..." while it is wider than MaxSizeX unless it wraps (TU 0x002049c0).
void AMenuBase::DrawMenuText( UCanvas* C, FMenuText* T, FRenderBounds& B )
{
	if( !T->Text.Len() || !T->MenuFont )
		return;
	FString Work = T->Text;
	FString Display = Work;
	if( T->MaxSizeX > 0.f && T->bWordWrap == 0 )
	{
		for( ;; )
		{
			FRenderBounds Measure;
			Measure.X1 = Measure.X2 = T->PosX;
			Measure.Y1 = Measure.Y2 = T->PosY;
			DrawTextSegments( C, T, Display, Measure, 0 );
			if( Measure.X2 - Measure.X1 < T->MaxSizeX )
				break;
			INT Len = Work.Len();
			if( T->bEllipsisOnLeft )
			{
				// Drop the first character and the white space and "\t" after it.
				INT i = 1;
				for( ;; )
				{
					if( Len <= i )
						break;
					if( appIsSpace( (*Work)[i] ) )
					{
						i++;
						continue;
					}
					if( (*Work)[i] != '\\' || Len - 1 <= i || (*Work)[i+1] != 't' )
						break;
					i += 2;
				}
				if( Len <= i )
					return;
				Work = Work.Right( Len - i );
				Display = FString(TEXT("...")) + Work;
			}
			else
			{
				// Drop the last character and the white space and "\t" before it.
				INT i = Len - 1;
				while( i > 0 )
				{
					if( appIsSpace( (*Work)[i-1] ) )
						i -= 1;
					else if( (*Work)[i-1] == 't' && i >= 2 && (*Work)[i-2] == '\\' )
						i -= 2;
					else
						break;
				}
				if( i < 0 )
					return;
				Work = Work.Left( i );
				Display = Work + TEXT("...");
			}
		}
	}
	B.X1 = Min( B.X1, T->PosX );
	B.Y1 = Min( B.Y1, T->PosY );
	B.X2 = Max( B.X2, T->PosX );
	B.Y2 = Max( B.Y2, T->PosY );
	DrawTextSegments( C, T, Display, B, 1 );
}

// The height in pixels of a text wrapped at MaxSizeX (TU 0x00203e60).
INT AMenuBase::GetWrappedTextHeight( UCanvas* C, FMenuText* T )
{
	if( !T->Text.Len() )
		return 0;
	UFont* Font;
	FLOAT SX, SY;
	MenuTextFont( T, Font, SX, SY );
	C->CurX = T->PosX * C->ClipX;
	C->CurY = T->PosY * C->ClipY;
	C->SpaceX = (FLOAT)T->Kerning;
	INT SavedClipX = (INT)C->ClipX;
	C->ClipX = C->CurX + CanvasSizeX * T->MaxSizeX;
	INT XL = 0, YL = 0;
	C->WrappedStrLenf( Font, SX, SY, XL, YL, TEXT("%s"), *T->Text );
	C->ClipX = (FLOAT)SavedClipX;
	return YL;
}

// Typed deco text: the rows before the current one whole, the current one up to the current column, and a cursor
// (TU 0x00204360, rows copied by 0x002042d0).
void AMenuBase::DrawMenuDecoText( UCanvas* C, FMenuDecoText* D )
{
	if( !D->Text || !D->Text->Rows.Num() )
		return;
	C->Style = D->RenderStyle;
	C->Color = D->DrawColor;
	UFont* Font = D->MenuFont;
	FLOAT SX = D->ScaleX, SY = D->ScaleY;
	RemapFont( Font, SX, SY );
	SX *= ResScaleX;
	SY *= ResScaleY;
	INT CW = 0, CH = 0;
	C->ClippedStrLen( Font, SX, SY, CW, CH, TEXT("A") );
	FLOAT X = C->ClipX * D->PosX;
	FLOAT Y = C->ClipY * D->PosY;
	INT First = Max( 0, D->CurrentRow - D->RowCount + 1 );
	// Rows are copied with appStrncpy (0x002042d0): at most 255 characters, and the typed row up to CurrentColumn.
	TCHAR Row[256];
	INT r;
	for( r=First; r<D->CurrentRow; r++ )
	{
		appStrncpy( Row, *D->Text->Rows(r), 256 );
		if( D->bCapitalizeText )
			for( TCHAR* c=Row; *c; c++ )
				*c = appToUpper( *c );
		C->CurX = X;
		C->CurY = Y;
		C->ClippedPrint( Font, SX, SY, 0, Row );
		Y += CH;
	}
	if( r >= D->Text->Rows.Num() )
		return;
	const FString& Current = D->Text->Rows(r);
	appStrncpy( Row, *Current, Min( D->CurrentColumn + 1, 256 ) );
	if( D->bCapitalizeText )
		for( TCHAR* c=Row; *c; c++ )
			*c = appToUpper( *c );
	C->CurX = X;
	C->CurY = Y;
	C->ClippedPrint( Font, SX, SY, 0, Row );
	INT XL = 0, YL = 0;
	C->ClippedStrLen( Font, SX, SY, XL, YL, Row );
	FLOAT CursorX = X + XL;
	if( Current.Len() != 0 && D->CurrentColumn >= Current.Len() )
		CursorX += CW * D->CursorOffset;
	if( D->bShowCursor && WhiteTexture )
		C->DrawTile( WhiteTexture, CursorX, Y, CW * D->CursorScale, CH * D->CursorScale, 0, 0, 1, 1, C->Z, D->DrawColor.Plane(), FPlane(0,0,0,0) );
}

/*-----------------------------------------------------------------------------
	Buttons, check boxes, edit and binding boxes.
-----------------------------------------------------------------------------*/

// The focused or blurred background, offset by the face's position when relative (TU 0x00203410).
void AMenuBase::DrawButtonBackground( UCanvas* C, FMenuButton* Button, FRenderBounds& B, FLOAT DX, FLOAT DY )
{
	FMenuSprite* Background = ShowAsFocused( Button ) ? &Button->BackgroundFocused : &Button->BackgroundBlurred;
	FRenderBounds Scratch;
	EmptyBounds( Scratch );
	FRenderBounds& Bounds = (Button->BackgroundFocused.bHidden || Button->BackgroundBlurred.bHidden) ? Scratch : B;
	if( Button->bRelativeBackgroundCoords )
	{
		FLOAT OldX = Background->PosX, OldY = Background->PosY;
		Background->PosX += DX;
		Background->PosY += DY;
		DrawMenuSprite( C, Background, Bounds );
		Background->PosX = OldX;
		Background->PosY = OldY;
	}
	else
		DrawMenuSprite( C, Background, Bounds );
}

// A binding box's background: selected, focused or blurred (TU 0x002034a0).
void AMenuBase::DrawBindingBackground( UCanvas* C, FMenuBindingBox* Box, FRenderBounds& B )
{
	FMenuSprite* Background = Box->bSelected ? &Box->BackgroundSelected : ShowAsFocused( Box ) ? &Box->BackgroundFocused : &Box->BackgroundBlurred;
	FRenderBounds Scratch;
	EmptyBounds( Scratch );
	DrawMenuSprite( C, Background, (Box->BackgroundFocused.bHidden || Box->BackgroundBlurred.bHidden) ? Scratch : B );
}

// TU 0x00203560
void AMenuBase::DrawButtonSprite( UCanvas* C, FMenuButtonSprite* W, FRenderBounds& B )
{
	if( ShowAsFocused( W ) )
	{
		DrawButtonBackground( C, W, B, W->Focused.PosX, W->Focused.PosY );
		DrawMenuSprite( C, &W->Focused, B );
	}
	else
	{
		DrawButtonBackground( C, W, B, W->Blurred.PosX, W->Blurred.PosY );
		DrawMenuSprite( C, &W->Blurred, B );
	}
}

// Blurred holds the text of both faces (TU 0x00204ec0).
void AMenuBase::DrawButtonText( UCanvas* C, FMenuButtonText* W, FRenderBounds& B )
{
	if( appStricmp( *W->Focused.Text, *W->Blurred.Text ) != 0 )
		W->Focused.Text = W->Blurred.Text;
	if( ShowAsFocused( W ) )
	{
		DrawButtonBackground( C, W, B, W->Focused.PosX, W->Focused.PosY );
		DrawMenuText( C, &W->Focused, B );
	}
	else
	{
		DrawButtonBackground( C, W, B, W->Blurred.PosX, W->Blurred.PosY );
		DrawMenuText( C, &W->Blurred, B );
	}
}

// Shows the current item (TU 0x00205240).
void AMenuBase::DrawButtonEnum( UCanvas* C, FMenuButtonEnum* W, FRenderBounds& B )
{
	if( !W->Items.Num() || W->Current >= W->Items.Num() )
		return;
	W->Blurred.Text = W->Items(W->Current);
	W->Focused.Text = W->Items(W->Current);
	if( ShowAsFocused( W ) )
	{
		DrawButtonBackground( C, W, B, W->Focused.PosX, W->Focused.PosY );
		DrawMenuText( C, &W->Focused, B );
	}
	else
	{
		DrawButtonBackground( C, W, B, W->Blurred.PosX, W->Blurred.PosY );
		DrawMenuText( C, &W->Blurred, B );
	}
}

// Check boxes and scroll bars (TU 0x002035e0).
void AMenuBase::DrawCheckBoxSprite( UCanvas* C, FMenuCheckBoxSprite* W, FRenderBounds& B )
{
	UBOOL Focused = ShowAsFocused( W );
	FMenuSprite* Face = W->bSelected ? (Focused ? &W->SelectedFocused : &W->SelectedBlurred) : (Focused ? &W->Focused : &W->Blurred);
	DrawButtonBackground( C, W, B, Face->PosX, Face->PosY );
	DrawMenuSprite( C, Face, B );
}

// TU 0x00205310
void AMenuBase::DrawCheckBoxText( UCanvas* C, FMenuCheckBoxText* W, FRenderBounds& B )
{
	UBOOL Focused = ShowAsFocused( W );
	FMenuText* Face = W->bSelected ? (Focused ? &W->SelectedFocused : &W->SelectedBlurred) : (Focused ? &W->Focused : &W->Blurred);
	DrawButtonBackground( C, W, B, Face->PosX, Face->PosY );
	DrawMenuText( C, Face, B );
}

// The focused edit box shows the end of its text and a cursor (TU 0x00204f90).
void AMenuBase::DrawEditBox( UCanvas* C, FMenuEditBox* W, FRenderBounds& B )
{
	if( !ShowAsFocused( W ) )
	{
		DrawButtonBackground( C, W, B, W->Blurred.PosX, W->Blurred.PosY );
		DrawMenuText( C, &W->Blurred, B );
		return;
	}
	DrawButtonBackground( C, W, B, W->Focused.PosX, W->Focused.PosY );
	FRenderBounds L;
	if( !W->Focused.Text.Len() )
	{
		FLOAT X = W->Focused.PosX, Y = W->Focused.PosY;
		MenuCalcPivot( W->Focused.DrawPivot, X, Y, 0.f, 0.f );
		L.X1 = L.X2 = X;
		L.Y1 = L.Y2 = Y;
	}
	else
	{
		EmptyBounds( L );
		INT OldEllipsis = W->Focused.bEllipsisOnLeft;
		W->Focused.bEllipsisOnLeft = 1;
		DrawMenuText( C, &W->Focused, L );
		W->Focused.bEllipsisOnLeft = OldEllipsis;
	}
	if( W->bShowCursor )
	{
		C->Style = W->Focused.RenderStyle;
		INT CW = 0, CH = 0;
		C->ClippedStrLen( W->Focused.MenuFont, ResScaleX * W->Focused.ScaleX, ResScaleY * W->Focused.ScaleY, CW, CH, TEXT("A") );
		FLOAT CursorW = CW * W->CursorScale;
		FLOAT CursorH = CH * W->CursorScale;
		FLOAT X = L.X2 * CanvasSizeX;
		FLOAT Y = (L.Y1 + L.Y2) * 0.5f * CanvasSizeY - CursorH * 0.5f;
		if( WhiteTexture )
			C->DrawTile( WhiteTexture, X, Y, CursorW, CursorH, 0, 0, 1, 1, C->Z, W->Focused.DrawColor.Plane(), FPlane(0,0,0,0) );
	}
	B.X1 = Min( B.X1, L.X1 );
	B.Y1 = Min( B.Y1, L.Y1 );
	B.X2 = Max( B.X2, L.X2 );
	B.Y2 = Max( B.Y2, L.Y2 );
}

// TU 0x00205410
void AMenuBase::DrawBindingBox( UCanvas* C, FMenuBindingBox* W, FRenderBounds& B )
{
	DrawBindingBackground( C, W, B );
	if( ShowAsFocused( W ) )
		DrawMenuText( C, &W->Focused, B );
	else
		DrawMenuText( C, &W->Blurred, B );
}

/*-----------------------------------------------------------------------------
	String lists, layers and actors.
-----------------------------------------------------------------------------*/

// The visible items, drawn as text buttons (TU 0x002059a0).
void AMenuBase::DrawStringList( UCanvas* C, FMenuStringList* L )
{
	if( !L->Items.Num() )
		return;
	INT Last = Min( L->Items.Num() - 1, L->Position + L->DisplayCount - 1 );
	for( INT i=L->Position; i<=Last; i++ )
		DrawWidgetByName( C, &L->Items(i), MenuNames().MenuButtonText );
}

// Spawns the layer's menu on first use, then lets it draw itself (TU 0x00205460).
void AMenuBase::DrawMenuLayer( UCanvas* C, FMenuLayer* L )
{
	if( !L->MenuClassName.Len() )
	{
		L->bHidden = 1;
		return;
	}
	if( !L->Layer )
	{
		UClass* LayerClass = Cast<UClass>( StaticLoadObject( UClass::StaticClass(), NULL, *L->MenuClassName, NULL, 0, NULL ) );
		if( !LayerClass )
		{
			L->bHidden = 1;
			return;
		}
		AActor* Spawned = XLevel->SpawnActor( LayerClass, NAME_None, Location, Rotation, NULL, 0, 0, Owner, Instigator );
		L->Layer = Cast<AMenu>( Spawned );
		if( !L->Layer )
		{
			L->bHidden = 1;
			return;
		}
		L->Layer->eventInit( TEXT("") );
	}
	L->Layer->eventDrawMenu( C, 0 );
}

// An actor drawn over the menu with its own screen lights (TU 0x002036e0).
void AMenuBase::DrawMenuActor( UCanvas* C, FMenuActor* A )
{
	if( !A->Actor )
		return;
	A->Actor->AmbientGlow = A->AmbientGlow;
	INT i;
	for( i=0; i<A->Lights.Num(); i++ )
		C->SetScreenLight( i, A->Lights(i).Position, A->Lights(i).Color, A->Lights(i).Radius );
	for( ; i<8; i++ )
		C->SetScreenLight( i, FVector(0,0,0), FColor(0,0,0,0), 0.f );
	C->DrawScreenActor( A->Actor, 0, 1, A->FOV );
}

/*-----------------------------------------------------------------------------
	The draw passes.
-----------------------------------------------------------------------------*/

// The normalised bounds a renderer drew become the widget's ActiveArea (TU 0x00205680 tail).
void AMenuBase::FinishActiveArea( UCanvas* C, FMenuActiveWidget* W, FRenderBounds& B, UBOOL bResScale )
{
	W->ActiveArea.X1 = B.X1;
	W->ActiveArea.Y1 = B.Y1;
	W->ActiveArea.X2 = B.X2;
	W->ActiveArea.Y2 = B.Y2;
	W->ActiveArea.PosX = (W->ActiveArea.X2 + W->ActiveArea.X1) * 0.5f;
	W->ActiveArea.PosY = (W->ActiveArea.Y2 + W->ActiveArea.Y1) * 0.5f;
	if( DrawRenderBounds )
		DrawDebugBox( C, B.X1, B.Y1, B.X2, B.Y2, bResScale );
}

// Draws a widget of one of UC1's own struct types; false for any other (TU 0x00205680).
UBOOL AMenuBase::DrawWidgetByName( UCanvas* C, FMenuWidgetBase* W, FName StructName )
{
	const FMenuNames& N = MenuNames();
	FRenderBounds B;
	EmptyBounds( B );
	if( StructName == N.MenuSprite )			{ DrawMenuSprite( C, (FMenuSprite*)W, B ); return 1; }
	if( StructName == N.MenuText )				{ DrawMenuText( C, (FMenuText*)W, B ); return 1; }
	if( StructName == N.MenuDecoText )			{ DrawMenuDecoText( C, (FMenuDecoText*)W ); return 1; }
	if( StructName == N.MenuActiveWidget )		return 1;
	if( StructName == N.MenuStringList )		{ DrawStringList( C, (FMenuStringList*)W ); return 1; }
	if( StructName == N.MenuLayer )				{ DrawMenuLayer( C, (FMenuLayer*)W ); return 1; }
	if( StructName == N.MenuActor )				{ DrawMenuActor( C, (FMenuActor*)W ); return 1; }
	if( StructName == N.MenuButtonSprite )		DrawButtonSprite( C, (FMenuButtonSprite*)W, B );
	else if( StructName == N.MenuButtonText )	DrawButtonText( C, (FMenuButtonText*)W, B );
	else if( StructName == N.MenuButtonEnum )	DrawButtonEnum( C, (FMenuButtonEnum*)W, B );
	else if( StructName == N.MenuCheckBoxSprite || StructName == N.MenuScrollBar )
		DrawCheckBoxSprite( C, (FMenuCheckBoxSprite*)W, B );
	else if( StructName == N.MenuCheckBoxText )	DrawCheckBoxText( C, (FMenuCheckBoxText*)W, B );
	else if( StructName == N.MenuEditBox )		DrawEditBox( C, (FMenuEditBox*)W, B );
	else if( StructName == N.MenuBindingBox )	DrawBindingBox( C, (FMenuBindingBox*)W, B );
	else
		return 0;
	FinishActiveArea( C, (FMenuActiveWidget*)W, B, 1 );
	return 1;
}

// Draws a script struct derived from a menu struct by its nearest menu type (TU 0x00205a20).
void AMenuBase::DrawWidgetByType( UCanvas* C, FMenuWidgetBase* W, UStructProperty* Prop )
{
	const FMenuNames& N = MenuNames();
	FRenderBounds B;
	EmptyBounds( B );
	if( IsMenuClass( Prop, N.MenuSprite ) )				{ DrawMenuSprite( C, (FMenuSprite*)W, B ); return; }
	if( IsMenuClass( Prop, N.MenuText ) )				{ DrawMenuText( C, (FMenuText*)W, B ); return; }
	if( IsMenuClass( Prop, N.MenuDecoText ) )			{ DrawMenuDecoText( C, (FMenuDecoText*)W ); return; }
	// Edit boxes and enums derive from MenuButtonText and are drawn as text buttons here.
	if( IsMenuClass( Prop, N.MenuBindingBox ) )			DrawBindingBox( C, (FMenuBindingBox*)W, B );
	else if( IsMenuClass( Prop, N.MenuButtonSprite ) )	DrawButtonSprite( C, (FMenuButtonSprite*)W, B );
	else if( IsMenuClass( Prop, N.MenuButtonText ) )	DrawButtonText( C, (FMenuButtonText*)W, B );
	else if( IsMenuClass( Prop, N.MenuCheckBoxSprite ) )	DrawCheckBoxSprite( C, (FMenuCheckBoxSprite*)W, B );
	else if( IsMenuClass( Prop, N.MenuCheckBoxText ) )	DrawCheckBoxText( C, (FMenuCheckBoxText*)W, B );
	else if( IsMenuClass( Prop, N.MenuStringList ) )	{ DrawStringList( C, (FMenuStringList*)W ); return; }
	else if( IsMenuClass( Prop, N.MenuLayer ) )			{ DrawMenuLayer( C, (FMenuLayer*)W ); return; }
	else if( IsMenuClass( Prop, N.MenuActor ) )			{ DrawMenuActor( C, (FMenuActor*)W ); return; }
	else
		return;
	FinishActiveArea( C, (FMenuActiveWidget*)W, B, 0 );
}

// Draws the widgets of one pass, base classes first; returns whether a widget waits for a later pass
// (TU 0x00206400).
UBOOL AMenuBase::DrawPass( UCanvas* C, UStruct* Struct, BYTE* Base, INT Pass )
{
	const FMenuNames& N = MenuNames();
	UBOOL More = 0;
	for( TRootFirstFieldIterator<UStructProperty> It(Struct); It; ++It )
	{
		if( It->Category == N.MenuDefault )
			continue;
		if( IsMenuClass( *It, N.MenuWidgetBase ) )
		{
			for( INT i=0; i<It->ArrayDim; i++ )
			{
				FMenuWidgetBase* W = (FMenuWidgetBase*)PropElement( Base, *It, i );
				if( W->bHidden || Pass > W->Pass )
					continue;
				if( Pass < W->Pass )
					More = 1;
				else if( !DrawWidgetByName( C, W, It->Struct->GetFName() ) )
					DrawWidgetByType( C, W, *It );
			}
		}
		else if( IsMenuClass( *It, N.MenuScrollArea ) )
		{
			if( DrawScrollAreas && Pass < 6 )
			{
				if( Pass < 5 )
					More = 1;
				else
					for( INT i=0; i<It->ArrayDim; i++ )
					{
						FMenuScrollArea* A = (FMenuScrollArea*)PropElement( Base, *It, i );
						DrawDebugBox( C, A->X1, A->Y1, A->X2, A->Y2, 1 );
					}
			}
		}
		else
		{
			for( INT i=0; i<It->ArrayDim; i++ )
				if( DrawPass( C, It->Struct, PropElement( Base, *It, i ), Pass ) )
					More = 1;
		}
	}
	return More;
}

// The canvas origin of a menu: its viewport's split-screen menu offset, towards the screen centre (TU 0x00206600).
static void MenuViewportOffset( UViewport* Viewport, FLOAT& X, FLOAT& Y )
{
	X = Viewport ? Viewport->MenuOffsetX : 0.f;
	Y = Viewport ? Viewport->MenuOffsetY : 0.f;
	// The offset is a share of the viewport's size, so in a UIFit 2D rectangle it scales with that rectangle.
	if( Viewport && Viewport->bUiFit && Viewport->UiFullSizeX > 0 && Viewport->UiFullSizeY > 0 )
	{
		X *= (FLOAT)Viewport->SizeX / Viewport->UiFullSizeX;
		Y *= (FLOAT)Viewport->SizeY / Viewport->UiFullSizeY;
	}
}

// Lays out and draws the menu, then applies a deferred focus and warps the mouse to it (TU 0x00206600).
void AMenuBase::DrawMenu( UCanvas* C, UBOOL HasFocus )
{
	guard(AMenuBase::DrawMenu);
	bHasFocus = HasFocus ? 1 : 0;
	FLOAT OldOrgX = C->OrgX, OldOrgY = C->OrgY;
	if( !bFullscreenOnly )
		MenuViewportOffset( C->Viewport, C->OrgX, C->OrgY );
	CanvasSizeX = C->ClipX;
	CanvasSizeY = C->ClipY;
	ResScaleX = C->ClipX * 0.0015625f;
	ResScaleY = C->ClipY * 0.0020833334f;
	if( ResScaleX / ResScaleY > 1.5f )
	{
		ResScaleY = ResScaleY * 1.5f;
		ResScaleX = ResScaleY;
	}
	NormalToScreenScaleX = ResScaleX * C->ClipX;
	NormalToScreenScaleY = ResScaleY * C->ClipY;
	ScreenToNormalScaleX = 1.f / NormalToScreenScaleX;
	ScreenToNormalScaleY = 1.f / NormalToScreenScaleY;
	for( INT Pass=0; DrawPass( C, GetClass(), (BYTE*)this, Pass ); Pass++ );
	if( bShowMouseCursor && HasFocus && !MenuIsConsole() && MouseCursorTexture )
	{
		// The cursor of the PC build (TU 0x00206750..0x002068b7).
		FPlane OldModulate = C->ColorModulate;
		C->Color = FColor(255,255,255,255);
		C->ColorModulate = FPlane(1,1,1,1);
		C->Style = STY_Alpha;
		FLOAT U = MouseCursorTexture->MaterialUSize(), V = MouseCursorTexture->MaterialVSize();
		C->DrawTile( MouseCursorTexture, MouseX + C->OrgX, MouseY + C->OrgY, U * ResScaleX * MouseCursorScale, V * ResScaleY * MouseCursorScale, 0, 0, U, V, C->Z, FPlane(1,1,1,1), FPlane(0,0,0,0) );
		C->ColorModulate = OldModulate;
	}
	if( bDeferAutoFocus )
	{
		if( AutoFocusWidget() )
		{
			FocusOnWidget( AutoFocusWidget(), AutoFocusStruct(), bDeferAutoFocusMouseMove );
			WidgetInAutoFocus = 0;
			StructInAutoFocus = 0;
		}
		FMenuActiveWidget* W = FocusWidget();
		if( W && W->bIgnoreController )
		{
			FocusOnWidget( NULL, NULL, 0 );
			W = NULL;
		}
		if( !W && bDeferAutoFocusMouseMove )
		{
			FocusOnSomething();
			W = FocusWidget();
		}
		if( W )
		{
			// The widget centre in canvas pixels; the Xbox scales by NormalToScreenScale (ResScale * Clip), which
			// is the canvas size at its 640x480.
			MouseX = (W->ActiveArea.X2 + W->ActiveArea.X1) * CanvasSizeX * 0.5f;
			MouseY = (W->ActiveArea.Y2 + W->ActiveArea.Y1) * CanvasSizeY * 0.5f;
			APlayerController* PC = Cast<APlayerController>(Owner);
			if( PC && PC->Player )
			{
				FStringOutputDevice Ar;
				PC->Player->Exec( *FString::Printf( TEXT("SETMOUSE %d %d"), (INT)MouseX, (INT)MouseY ), Ar );
			}
		}
		bDeferAutoFocus = 0;
	}
	if( !bFullscreenOnly )
	{
		C->OrgX = OldOrgX;
		C->OrgY = OldOrgY;
	}
	unguard;
}

// native simulated event DrawMenu( Canvas C, bool HasFocus ) (TU 0x00206ae0)
void AMenuBase::execDrawMenu( FFrame& Stack, RESULT_DECL )
{
	guard(AMenuBase::execDrawMenu);
	P_GET_OBJECT(UCanvas,C);
	P_GET_UBOOL(HasFocus);
	P_FINISH;
	if( C )
		DrawMenu( C, HasFocus );
	unguardexec;
}

/*-----------------------------------------------------------------------------
	Layout natives.
-----------------------------------------------------------------------------*/

// Shows the items Position..Position+DisplayCount-1 of a string list along the line PosX1,PosY1 - PosX2,PosY2,
// styled from its Template (TU 0x00205dd0).
void AMenuBase::LayoutMenuStringList( FMenuStringList* L )
{
	guard(AMenuBase::LayoutMenuStringList);
	INT n = L->Items.Num();
	if( n == 0 )
		return;
	INT Focused = -1;
	for( INT i=0; i<n; i++ )
		if( L->Items(i).bHasFocus )
		{
			Focused = i;
			break;
		}
	if( Focused >= 0 )
		FocusOnWidget( NULL, NULL, 0 );
	if( L->Position + L->DisplayCount > n )
		L->Position = n - L->DisplayCount;
	if( L->Position < 0 )
		L->Position = 0;
	INT Last = Max( L->Position, Min( n - 1, L->Position + L->DisplayCount - 1 ) );
	for( INT i=0; i<L->Position; i++ )
		L->Items(i).bHidden = 1;
	for( INT i=Last+1; i<n; i++ )
		L->Items(i).bHidden = 1;
	for( INT i=L->Position; i<=Last; i++ )
	{
		FMenuButtonText& Item = L->Items(i);
		INT k = i - L->Position;
		FLOAT X = (L->PosX2 - L->PosX1) / (FLOAT)(L->DisplayCount - 1) * (FLOAT)k + L->PosX1;
		FLOAT Y = (L->PosY2 - L->PosY1) / (FLOAT)(L->DisplayCount - 1) * (FLOAT)k + L->PosY1;
		FString BlurredText = Item.Blurred.Text;
		FString FocusedText = Item.Focused.Text;
		INT ContextID = Item.ContextID;
		INT bDisabled = Item.bDisabled;
		INT bIgnoreController = Item.bIgnoreController;
		Item = L->Template;
		Item.Blurred.Text = BlurredText;
		Item.Focused.Text = FocusedText;
		Item.ContextID = ContextID;
		Item.bDisabled = bDisabled;
		Item.bIgnoreController = bIgnoreController;
		Item.Blurred.PosX = Item.Focused.PosX = X;
		Item.Blurred.PosY = Item.Focused.PosY = Y;
		Item.ActiveArea.X1 = Item.ActiveArea.Y1 = Item.ActiveArea.X2 = Item.ActiveArea.Y2 = 0.f;
		Item.ActiveArea.PosX = Item.ActiveArea.PosY = 0.f;
	}
	for( INT i=L->Position; i<=Last; i++ )
	{
		L->Items(i).OnUp = MenuNames().MenuStringList;
		L->Items(i).OnDown = MenuNames().MenuStringList;
	}
	if( L->Position <= Focused && Focused <= Last )
		FocusOnWidget( &L->Items(Focused), NULL, 1 );
	unguard;
}

// native simulated function LayoutMenuStringList( MenuStringList StringList ) (TU 0x00206390)
void AMenuBase::execLayoutMenuStringList( FFrame& Stack, RESULT_DECL )
{
	guard(AMenuBase::execLayoutMenuStringList);
	P_GET_WIDGET_REF(FMenuStringList,StringList);
	P_FINISH;
	if( StringList )
		LayoutMenuStringList( StringList );
	unguardexec;
}

// Loads the deco text's rows again and restarts its typing (TU 0x0020a400).
void AMenuBase::LayoutMenuDecoText( FMenuDecoText* D )
{
	guard(AMenuBase::LayoutMenuDecoText);
	if( D->Text )
	{
		delete D->Text;
		D->Text = NULL;
	}
	UxUtil* Util = (UxUtil*)UxUtil::StaticClass()->GetDefaultObject();
	D->Text = Util->LoadDecoText( *D->TextName, D->ColumnCount );
	if( !D->Text )
		D->TextName = TEXT("");
	D->TickAccumulator = 0.f;
	D->CurrentRow = 0;
	D->CurrentColumn = 0;
	unguard;
}

// native simulated function LayoutMenuDecoText( MenuDecoText DecoText ) (TU 0x002037a0)
void AMenuBase::execLayoutMenuDecoText( FFrame& Stack, RESULT_DECL )
{
	guard(AMenuBase::execLayoutMenuDecoText);
	P_GET_WIDGET_REF(FMenuDecoText,DecoText);
	P_FINISH;
	if( DecoText )
		LayoutMenuDecoText( DecoText );
	unguardexec;
}

// The page-up and page-down areas either side of a scroll bar's thumb (TU 0x00203810).
void AMenuBase::LayoutPageAreas( FMenuScrollBar* SB )
{
	FMenuActiveWidget* PageUp = (FMenuActiveWidget*)(PTRINT)SB->PageUpArea;
	FMenuActiveWidget* PageDown = (FMenuActiveWidget*)(PTRINT)SB->PageDownArea;
	if( !PageUp || !PageDown )
		return;
	FLOAT X = SB->Blurred.PosX, Y = SB->Blurred.PosY, SX = SB->Blurred.ScaleX, SY = SB->Blurred.ScaleY;
	if( SB->PosX1 == SB->PosX2 )
	{
		PageUp->ActiveArea.X1 = X - SX*0.5f;	PageUp->ActiveArea.Y1 = SB->PosY1;
		PageUp->ActiveArea.X2 = X + SX*0.5f;	PageUp->ActiveArea.Y2 = Y - SY*0.5f;
		PageDown->ActiveArea.X1 = X - SX*0.5f;	PageDown->ActiveArea.Y1 = Y + SY*0.5f;
		PageDown->ActiveArea.X2 = X + SX*0.5f;	PageDown->ActiveArea.Y2 = SB->PosY2;
	}
	else if( SB->PosY1 == SB->PosY2 )
	{
		PageUp->ActiveArea.X1 = SB->PosX1;		PageUp->ActiveArea.Y1 = Y - SY*0.5f;
		PageUp->ActiveArea.X2 = X - SX*0.5f;	PageUp->ActiveArea.Y2 = Y + SY*0.5f;
		PageDown->ActiveArea.X1 = X + SX*0.5f;	PageDown->ActiveArea.Y1 = Y - SY*0.5f;
		PageDown->ActiveArea.X2 = SB->PosX2;	PageDown->ActiveArea.Y2 = Y + SY*0.5f;
	}
	PageUp->ActiveArea.PosX = (PageUp->ActiveArea.X1 + PageUp->ActiveArea.X2) * 0.5f;
	PageUp->ActiveArea.PosY = (PageUp->ActiveArea.Y1 + PageUp->ActiveArea.Y2) * 0.5f;
}

// Places and sizes a scroll bar's thumb for the fraction T of its travel (TU 0x002039c0).
void AMenuBase::ScrollBarLayout( FMenuScrollBar* SB, FLOAT T )
{
	FLOAT Fraction = SB->DisplayCount < SB->Length ? (FLOAT)SB->DisplayCount / (FLOAT)SB->Length : 1.f;
	FLOAT SY = (SB->PosY2 - SB->PosY1) * Fraction;
	FLOAT SX = (SB->PosX2 - SB->PosX1) * Fraction;
	FLOAT X, Y;
	if( SX <= 0.f )
	{
		SY = Max( SY, SB->MinScaleY );
		FLOAT Y0 = SB->PosY1 + SY*0.5f;
		X = SB->PosX1 - SX*0.5f;
		Y = ((SB->PosY2 - SY*0.5f) - Y0) * T + Y0;
		SX = Max( SX, SB->MinScaleX );
	}
	else
	{
		SX = Max( SX, SB->MinScaleX );
		FLOAT X0 = SB->PosX1 + 0.5f*SX;
		X = ((SB->PosX2 - 0.5f*SX) - X0) * T + X0;
		Y = SB->PosY1 - SY*0.5f;
		SY = Max( SY, SB->MinScaleY );
	}
	FMenuSprite* Faces[4] = { &SB->Blurred, &SB->Focused, &SB->SelectedBlurred, &SB->SelectedFocused };
	for( INT i=0; i<4; i++ )
	{
		Faces[i]->PosX = X;
		Faces[i]->PosY = Y;
		Faces[i]->ScaleX = SX;
		Faces[i]->ScaleY = SY;
	}
	LayoutPageAreas( SB );
	DispatchCallback( SB->OnScroll, MenuNames().OnScroll, NAME_None, SB->ContextID );
}

// native simulated function LayoutMenuScrollBar( MenuScrollBar MenuScrollBar ) (TU 0x00203bf0)
void AMenuBase::execLayoutMenuScrollBar( FFrame& Stack, RESULT_DECL )
{
	guard(AMenuBase::execLayoutMenuScrollBar);
	P_GET_WIDGET_REF(FMenuScrollBar,ScrollBar);
	P_FINISH;
	if( !ScrollBar )
		return;
	FLOAT T = ScrollBar->DisplayCount < ScrollBar->Length ? (FLOAT)ScrollBar->Position / (FLOAT)(ScrollBar->Length - ScrollBar->DisplayCount) : 0.f;
	ScrollBarLayout( ScrollBar, T );
	unguardexec;
}

// native simulated function LayoutMenuScrollBarEx( MenuScrollBar MenuScrollBar, MenuActiveWidget PageUpArea, MenuActiveWidget PageDownArea )
// Keeps the addresses of the two page areas in the scroll bar (TU 0x00203cf0, 0x00203c90).
void AMenuBase::execLayoutMenuScrollBarEx( FFrame& Stack, RESULT_DECL )
{
	guard(AMenuBase::execLayoutMenuScrollBarEx);
	P_GET_WIDGET_REF(FMenuScrollBar,ScrollBar);
	P_GET_WIDGET_REF(FMenuActiveWidget,PageUpArea);
	P_GET_WIDGET_REF(FMenuActiveWidget,PageDownArea);
	P_FINISH;
	if( !ScrollBar )
		return;
	ScrollBar->PageUpArea = (PTRINT)PageUpArea;
	ScrollBar->PageDownArea = (PTRINT)PageDownArea;
	FLOAT T = ScrollBar->DisplayCount < ScrollBar->Length ? (FLOAT)ScrollBar->Position / (FLOAT)(ScrollBar->Length - ScrollBar->DisplayCount) : 0.f;
	ScrollBarLayout( ScrollBar, T );
	unguardexec;
}

// native simulated function int GetWrappedTextHeight( Canvas C, MenuText MenuText ) (TU 0x00204770)
void AMenuBase::execGetWrappedTextHeight( FFrame& Stack, RESULT_DECL )
{
	guard(AMenuBase::execGetWrappedTextHeight);
	P_GET_OBJECT(UCanvas,C);
	P_GET_WIDGET_REF(FMenuText,MenuText);
	P_FINISH;
	*(INT*)Result = (C && MenuText) ? GetWrappedTextHeight( C, MenuText ) : 0;
	unguardexec;
}
