/*=============================================================================
	AMenuInput.cpp: menu input: focus, geometric navigation, selecting widgets, check boxes and radio groups,
	edit boxes, binding boxes, string lists, scroll areas, and the HandleInput* natives.
=============================================================================*/

#include "AMenuPrivate.h"

/*-----------------------------------------------------------------------------
	Focus.
-----------------------------------------------------------------------------*/

// Moves the focus, calling OnBlur and OnFocus, ending and starting edit and binding boxes, warping the mouse to the
// widget, then the script event OnFocusChange (TU 0x002088e0).
void AMenuBase::FocusOnWidget( FMenuActiveWidget* W, UStructProperty* Prop, UBOOL bMoveMouse )
{
	guard(AMenuBase::FocusOnWidget);
	const FMenuNames& N = MenuNames();
	FMenuActiveWidget* Old = FocusWidget();
	UStructProperty* OldProp = FocusStruct();
	MouseRepeatDelayCurrent = 0.f;
	if( Old == W )
		return;
	if( Old )
	{
		Old->bHasFocus = 0;
		DispatchCallback( Old->OnBlur, N.OnBlur, OldProp ? OldProp->GetFName() : NAME_None, Old->ContextID );
		if( IsMenuClass( OldProp, N.MenuEditBox ) )
			EditBoxEndEdit( (FMenuEditBox*)Old );
		else if( IsMenuClass( OldProp, N.MenuBindingBox ) )
			BindingBoxCancel( (FMenuBindingBox*)Old );
	}
	if( !W )
	{
		WidgetInFocus = 0;
		StructInFocus = 0;
	}
	else
	{
		HelpTextStateDelays[HelpTextState] = GetMenuDefaults()->HelpTextStateDelays[HelpTextState];
		HelpTextState = HTS_InitialHidden;
		if( !Prop )
			Prop = FindStructProperty( W );
		W->bHasFocus = 1;
		WidgetInFocus = (PTRINT)W;
		StructInFocus = (PTRINT)Prop;
		if( bMoveMouse && !bDeferAutoFocus )
		{
			FRenderBounds& A = W->ActiveArea;
			if( A.X1 == 0.f && A.X2 == 0.f && A.Y1 == 0.f && A.Y2 == 0.f )
			{
				// Not laid out yet: the next DrawMenu moves the mouse.
				bDeferAutoFocus = 1;
				bDeferAutoFocusMouseMove = 1;
			}
			else
			{
				MouseX = (A.X1 + A.X2) * CanvasSizeX * 0.5f;
				MouseY = (A.Y1 + A.Y2) * CanvasSizeY * 0.5f;
				SetMouse( (INT)MouseX, (INT)MouseY );
			}
		}
		DispatchCallback( W->OnFocus, N.OnFocus, Prop ? Prop->GetFName() : NAME_None, W->ContextID );
		if( IsMenuClass( Prop, N.MenuEditBox ) )
			EditBoxBeginEdit( (FMenuEditBox*)W );
		else if( IsMenuClass( Prop, N.MenuBindingBox ) )
			BindingBoxOnAnim( (FMenuBindingBox*)W, Prop->GetFName() );
	}
	eventOnFocusChange();
	unguard;
}

static inline UBOOL Eligible( FMenuActiveWidget* W )
{
	return !W->bHidden && !W->bDisabled && !W->bIgnoreController;
}

// Focuses the first eligible top-level widget or string-list item (TU 0x00208b10).
void AMenuBase::FocusOnSomething()
{
	guard(AMenuBase::FocusOnSomething);
	const FMenuNames& N = MenuNames();
	for( TFieldIterator<UStructProperty> It(GetClass()); It; ++It )
	{
		if( It->Category == N.MenuDefault )
			continue;
		if( IsMenuClass( *It, N.MenuActiveWidget ) )
		{
			for( INT i=0; i<It->ArrayDim; i++ )
			{
				FMenuActiveWidget* W = (FMenuActiveWidget*)PropElement( (BYTE*)this, *It, i );
				if( Eligible( W ) )
				{
					FocusOnWidget( W, *It, 1 );
					return;
				}
			}
		}
		else if( IsMenuClass( *It, N.MenuStringList ) )
		{
			for( INT i=0; i<It->ArrayDim; i++ )
			{
				FMenuStringList* L = (FMenuStringList*)PropElement( (BYTE*)this, *It, i );
				for( INT j=0; j<L->Items.Num(); j++ )
					if( Eligible( &L->Items(j) ) )
					{
						FocusOnWidget( &L->Items(j), NULL, 1 );
						return;
					}
			}
		}
	}
	FocusOnWidget( NULL, NULL, 1 );
	unguard;
}

/*-----------------------------------------------------------------------------
	Geometric navigation: the nearest widget in a direction, by the ActiveAreas of the last frame.
-----------------------------------------------------------------------------*/

// Whether the closed intervals A1..A2 and B1..B2 meet (TU 0x00206b70, 0x00206be0).
static UBOOL Overlap( FLOAT A1, FLOAT A2, FLOAT B1, FLOAT B2 )
{
	return (A1 <= B1 && B1 <= A2) || (A1 <= B2 && B2 <= A2) || (B1 <= A1 && A1 <= B2) || (B1 <= A2 && A2 <= B2);
}

// Of Best and Cand: the one overlapping Cur across the direction, else the nearer centre; a tie keeps Best.
static FMenuActiveWidget* Closer( FMenuActiveWidget* Cur, FMenuActiveWidget* Best, FMenuActiveWidget* Cand, UBOOL BestOverlaps, UBOOL CandOverlaps )
{
	if( CandOverlaps && !BestOverlaps )
		return Cand;
	if( !CandOverlaps && BestOverlaps )
		return Best;
	FLOAT CX = Cur->ActiveArea.PosX - Cand->ActiveArea.PosX, CY = Cur->ActiveArea.PosY - Cand->ActiveArea.PosY;
	FLOAT BX = Cur->ActiveArea.PosX - Best->ActiveArea.PosX, BY = Cur->ActiveArea.PosY - Best->ActiveArea.PosY;
	return (BX*BX + BY*BY <= CX*CX + CY*CY) ? Best : Cand;
}

// TU 0x00206c50 (left), 0x00206d10 (right), 0x00206dd0 (up), 0x00206e90 (down)
static FMenuActiveWidget* Choose( INT Dir, FMenuActiveWidget* Cur, FMenuActiveWidget* Best, FMenuActiveWidget* Cand )
{
	const FRenderBounds &C = Cur->ActiveArea, &B = Best->ActiveArea, &D = Cand->ActiveArea;
	switch( Dir )
	{
		case MENU_NAV_Left:
			if( !(D.X1 < C.X1) || Abs( D.PosX - C.PosX ) < 0.01f )
				return Best;
			if( !(B.X1 < C.X1) )
				return Cand;
			return Closer( Cur, Best, Cand, Overlap( B.Y1, B.Y2, C.Y1, C.Y2 ), Overlap( D.Y1, D.Y2, C.Y1, C.Y2 ) );
		case MENU_NAV_Right:
			if( !(D.X2 > C.X2) || Abs( D.PosX - C.PosX ) < 0.01f )
				return Best;
			if( !(B.X2 > C.X2) )
				return Cand;
			return Closer( Cur, Best, Cand, Overlap( B.Y1, B.Y2, C.Y1, C.Y2 ), Overlap( D.Y1, D.Y2, C.Y1, C.Y2 ) );
		case MENU_NAV_Up:
			if( !(D.Y1 < C.Y1) || Abs( D.PosY - C.PosY ) < 0.01f )
				return Best;
			if( !(B.Y1 < C.Y1) )
				return Cand;
			return Closer( Cur, Best, Cand, Overlap( B.X1, B.X2, C.X1, C.X2 ), Overlap( D.X1, D.X2, C.X1, C.X2 ) );
		default:
			if( !(D.Y2 > C.Y2) || Abs( D.PosY - C.PosY ) < 0.01f )
				return Best;
			if( !(B.Y2 > C.Y2) )
				return Cand;
			return Closer( Cur, Best, Cand, Overlap( B.X1, B.X2, C.X1, C.X2 ), Overlap( D.X1, D.X2, C.X1, C.X2 ) );
	}
}

// Offers every eligible widget to the chooser, inside nested structs too; BestCheckBox keeps the last check box
// that was best (TU 0x00207180).
void AMenuBase::ScanCandidates( UStruct* Struct, BYTE* Base, INT Dir, FMenuActiveWidget* Cur, FMenuActiveWidget*& Best, UStructProperty*& BestProp, FMenuActiveWidget*& BestCheckBox )
{
	const FMenuNames& N = MenuNames();
	for( TFieldIterator<UStructProperty> It(Struct); It; ++It )
	{
		if( It->Category == N.MenuDefault )
			continue;
		if( IsMenuClass( *It, N.MenuActiveWidget ) )
		{
			for( INT i=0; i<It->ArrayDim; i++ )
			{
				FMenuActiveWidget* E = (FMenuActiveWidget*)PropElement( Base, *It, i );
				if( !Eligible( E ) || E == Cur )
					continue;
				Best = Choose( Dir, Cur, Best, E );
				if( Best == E )
				{
					BestProp = *It;
					if( IsMenuClass( (void*)E, N.MenuCheckBox ) )
						BestCheckBox = E;
				}
			}
		}
		else if( IsMenuClass( *It, N.MenuStringList ) )
		{
			for( INT i=0; i<It->ArrayDim; i++ )
			{
				FMenuStringList* L = (FMenuStringList*)PropElement( Base, *It, i );
				for( INT j=0; j<L->Items.Num(); j++ )
				{
					FMenuActiveWidget* E = &L->Items(j);
					if( !Eligible( E ) || E == Cur )
						continue;
					Best = Choose( Dir, Cur, Best, E );
					if( Best == E )
						BestProp = NULL;
				}
			}
		}
		else
		{
			for( INT i=0; i<It->ArrayDim; i++ )
				ScanCandidates( It->Struct, PropElement( Base, *It, i ), Dir, Cur, Best, BestProp, BestCheckBox );
		}
	}
}

// Moves the focus in a direction; entering a radio group goes to its selected box; with nothing in that direction
// the focus wraps to the far end of the other direction (TU 0x00208cf0).
void AMenuBase::Navigate( INT Dir )
{
	guard(AMenuBase::Navigate);
	const FMenuNames& N = MenuNames();
	static const INT Reverse[4] = { MENU_NAV_Right, MENU_NAV_Left, MENU_NAV_Down, MENU_NAV_Up };
	FMenuActiveWidget* Cur = FocusWidget();
	if( !Cur )
	{
		FocusOnSomething();
		return;
	}
	FMenuActiveWidget* Best = Cur;
	UStructProperty* BestProp = NULL;
	FMenuActiveWidget* BestCheckBox = NULL;
	ScanCandidates( GetClass(), (BYTE*)this, Dir, Cur, Best, BestProp, BestCheckBox );
	FMenuCheckBox* CurCheckBox = IsMenuClass( FocusStruct(), N.MenuCheckBox ) ? (FMenuCheckBox*)Cur : NULL;
	FMenuCheckBox* CB = (FMenuCheckBox*)BestCheckBox;
	if( CB && CB->Group != NAME_None && (!CurCheckBox || CurCheckBox->Group != CB->Group) )
	{
		for( TFieldIterator<UStructProperty> It(GetClass()); It; ++It )
		{
			if( It->Category == N.MenuDefault || !IsMenuClass( *It, N.MenuCheckBox ) )
				continue;
			for( INT i=0; i<It->ArrayDim; i++ )
			{
				FMenuCheckBox* E = (FMenuCheckBox*)PropElement( (BYTE*)this, *It, i );
				if( !E->bHidden && !E->bDisabled && E->Group == CB->Group && E->bSelected )
				{
					Best = E;
					BestProp = *It;
				}
			}
		}
	}
	if( Best != Cur )
	{
		FocusOnWidget( Best, BestProp, 1 );
		return;
	}
	ScanCandidates( GetClass(), (BYTE*)this, Reverse[Dir], Cur, Best, BestProp, BestCheckBox );
	if( Best != Cur )
	{
		FMenuActiveWidget* Prev;
		do
		{
			Prev = Best;
			BestProp = NULL;
			ScanCandidates( GetClass(), (BYTE*)this, Reverse[Dir], Prev, Best, BestProp, BestCheckBox );
		}
		while( Best != Prev );
		FocusOnWidget( Best, BestProp, 1 );
	}
	unguard;
}

// Moves the focus to the next item of a string list with text, scrolling the list; at either end calls
// ScrollHitTop or ScrollHitBottom (TU 0x00209160 up, 0x00209380 down).
void AMenuBase::StringListStep( FMenuActiveWidget* W, INT Delta )
{
	guard(AMenuBase::StringListStep);
	const FMenuNames& N = MenuNames();
	UStructProperty* OldProp = FocusStruct();
	FName OldName = OldProp ? OldProp->GetFName() : NAME_None;
	FMenuStringList* L = (FMenuStringList*)FindTopLevelWidget( W );
	if( !L )
		return;
	INT n = L->Items.Num();
	INT f = 0;
	while( f < n && !L->Items(f).bHasFocus )
		f++;
	INT i = f + Delta;
	while( i >= 0 && i < n && (L->Items(i).bIgnoreController || !L->Items(i).Blurred.Text.Len()) )
		i += Delta;
	if( i >= 0 && i < n )
	{
		if( Delta < 0 && i < L->Position )
		{
			L->Position = i;
			LayoutMenuStringList( L );
		}
		else if( Delta > 0 && i > L->Position + L->DisplayCount - 1 )
		{
			L->Position = i - L->DisplayCount + 1;
			LayoutMenuStringList( L );
		}
		FocusOnWidget( &L->Items(i), NULL, 1 );
		DispatchCallback( L->OnScroll, N.OnScroll, OldName, L->Items(i).ContextID );
	}
	else if( n > 0 )
	{
		FName Hit = Delta < 0 ? N.ScrollHitTop : N.ScrollHitBottom;
		DispatchCallback( Hit, Hit, OldName, (Delta < 0 ? L->Items(0) : L->Items(n-1)).ContextID );
	}
	unguard;
}

/*-----------------------------------------------------------------------------
	Selection.
-----------------------------------------------------------------------------*/

// Clears the other selected check boxes of the group, inside nested structs too (TU 0x002076c0).
void AMenuBase::DeselectGroup( UStruct* Struct, BYTE* Base, FMenuCheckBox* CB )
{
	const FMenuNames& N = MenuNames();
	for( TFieldIterator<UStructProperty> It(Struct); It; ++It )
	{
		if( It->Category == N.MenuDefault )
			continue;
		if( IsMenuClass( *It, N.MenuCheckBox ) )
		{
			for( INT i=0; i<It->ArrayDim; i++ )
			{
				FMenuCheckBox* E = (FMenuCheckBox*)PropElement( Base, *It, i );
				if( E != CB && E->Group == CB->Group && E->bSelected )
				{
					E->bSelected = 0;
					DispatchCallback( E->OnToggle, N.OnToggle, It->GetFName(), E->ContextID );
				}
			}
		}
		else
		{
			for( INT i=0; i<It->ArrayDim; i++ )
				DeselectGroup( It->Struct, PropElement( Base, *It, i ), CB );
		}
	}
}

// Toggles a check box, or selects a radio box and clears its group; then OnSelect and OnSelectionChange
// (TU 0x002078a0).
void AMenuBase::ToggleCheckBox( FMenuCheckBox* CB, FName PropName )
{
	guard(AMenuBase::ToggleCheckBox);
	const FMenuNames& N = MenuNames();
	if( CB->Group == NAME_None )
	{
		CB->bSelected = !CB->bSelected;
		DispatchCallback( CB->OnToggle, N.OnToggle, PropName, CB->ContextID );
	}
	else if( !CB->bSelected )
	{
		CB->bSelected = 1;
		DispatchCallback( CB->OnToggle, N.OnToggle, PropName, CB->ContextID );
		DeselectGroup( GetClass(), (BYTE*)this, CB );
	}
	DispatchCallback( CB->OnSelect, N.OnSelect, PropName, CB->ContextID );
	eventOnSelectionChange();
	unguard;
}

// Selects a widget by its type (TU 0x00209930).
void AMenuBase::Select( FMenuActiveWidget* W, UStructProperty* Prop )
{
	guard(AMenuBase::Select);
	const FMenuNames& N = MenuNames();
	if( !Prop )
		Prop = FindStructProperty( W );
	FName PropName = Prop ? Prop->GetFName() : NAME_None;
	if( IsMenuClass( Prop, N.MenuScrollBar ) )
	{
		FMenuScrollBar* SB = (FMenuScrollBar*)W;
		if( !SB->bSelected )
		{
			SB->ClickX = SB->Blurred.PosX - MouseX / CanvasSizeX;
			SB->ClickY = SB->Blurred.PosY - MouseY / CanvasSizeY;
		}
		ToggleCheckBox( SB, PropName );
	}
	else if( IsMenuClass( Prop, N.MenuCheckBox ) )
		ToggleCheckBox( (FMenuCheckBox*)W, PropName );
	else if( IsMenuClass( Prop, N.MenuButtonEnum ) )
	{
		// TU 0x002079b0: the mouse cycles an enum without selecting it.
		if( ((FMenuButtonEnum*)W)->Items.Num() && LastInputSource != MENU_IS_Mouse )
			DispatchCallback( W->OnSelect, N.OnSelect, PropName, W->ContextID );
	}
	else if( IsMenuClass( Prop, N.MenuEditBox ) )
		EditBoxSelect( (FMenuEditBox*)W, PropName );
	else if( IsMenuClass( Prop, N.MenuBindingBox ) )
		BindingBoxSelect( (FMenuBindingBox*)W );
	else
		DispatchCallback( W->OnSelect, N.OnSelect, PropName, W->ContextID );
	unguard;
}

/*-----------------------------------------------------------------------------
	Edit boxes.
-----------------------------------------------------------------------------*/

// TU 0x00207ae0
void AMenuBase::EditBoxBeginEdit( FMenuEditBox* W )
{
	bRawKeyboardInput = 1;
	W->TextBackup = W->Blurred.Text;
}

// Restores the text kept at focus when it is shorter than MinLength (TU 0x00208500).
void AMenuBase::EditBoxEndEdit( FMenuEditBox* W )
{
	bRawKeyboardInput = 0;
	if( W->MinLength > 0 && W->Focused.Text.Len() < W->MinLength )
	{
		W->Blurred.Text = W->TextBackup;
		W->Focused.Text = W->TextBackup;
	}
}

// Moves the focus down, else right, left or up: the first that changes it.
void AMenuBase::MoveFocusAfterEdit()
{
	static const INT Order[4] = { MENU_NAV_Down, MENU_NAV_Right, MENU_NAV_Left, MENU_NAV_Up };
	for( INT i=0; i<4; i++ )
	{
		FMenuActiveWidget* Before = FocusWidget();
		Navigate( Order[i] );
		if( FocusWidget() != Before )
			return;
	}
}

// OnSelect, then the virtual keyboard over this menu (TU 0x00209740; the keyboard's SetEditBox 0x0020b690).
void AMenuBase::EditBoxSelect( FMenuEditBox* W, FName PropName )
{
	guard(AMenuBase::EditBoxSelect);
	DispatchCallback( W->OnSelect, MenuNames().OnSelect, PropName, W->ContextID );
	if( MenuIsConsole() )
	{
		AActor* Spawned = VirtualKeyboardClass ? XLevel->SpawnActor( VirtualKeyboardClass, NAME_None, FVector(0,0,0), FRotator(0,0,0), NULL, 0, 0, NULL, NULL ) : NULL;
		AMenuVirtualKeyboard* Keyboard = Cast<AMenuVirtualKeyboard>( Spawned );
		if( Keyboard )
		{
			Keyboard->pEditBox = (PTRINT)W;
			Keyboard->InputText.Text = W->Blurred.Text;
			Keyboard->MaxLength = W->MaxLength;
			Keyboard->MinLength = W->MinLength;
			Keyboard->bNoDigits = W->FilterMode == FM_Alpha;
			Keyboard->bNoSpaces = W->bNoSpaces;
			OverlayMenu( Keyboard, TEXT("") );
		}
		else
			debugf( NAME_Warning, TEXT("%s is not a MenuVirtualKeyboard"), VirtualKeyboardClass ? VirtualKeyboardClass->GetName() : TEXT("None") );
	}
	else if( LastInputSource != MENU_IS_Mouse )
		MoveFocusAfterEdit();
	unguard;
}

// The Xbox C runtime's character classes for the 8-bit keys an edit box receives (its wide-character table).
static UBOOL MenuIsSpace( TCHAR c ) { return (c >= 0x09 && c <= 0x0d) || c == 0x20 || c == 0xa0; }
static UBOOL MenuIsDigit( TCHAR c ) { return (c >= '0' && c <= '9') || c == 0xb2 || c == 0xb3 || c == 0xb9; }
static UBOOL MenuIsAlpha( TCHAR c ) { return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= 0xc0 && c <= 0xff && c != 0xd7 && c != 0xf7); }

// A typed character: backspace or an accepted character; true for every printable character (TU 0x00208690).
UBOOL AMenuBase::EditBoxChar( FMenuEditBox* W, BYTE Key )
{
	TCHAR c = (TCHAR)Key;
	if( c < 0x20 && c != 8 )
		return 0;
	if( c == 8 )
	{
		if( W->Blurred.Text.Len() < 1 )
			return 1;
		W->Blurred.Text = W->Blurred.Text.Left( W->Blurred.Text.Len() - 1 );
	}
	else
	{
		if( W->MaxLength != 0 && W->Blurred.Text.Len() >= W->MaxLength )
			return 1;
		if( W->bNoSpaces && MenuIsSpace( c ) )
			return 1;
		if( W->FilterMode == FM_Alpha && MenuIsDigit( c ) )
			return 1;
		if( W->FilterMode == FM_Numeric && MenuIsAlpha( c ) )
			return 1;
		W->Blurred.Text += FString::Printf( TEXT("%c"), c );
	}
	W->Focused.Text = W->Blurred.Text;
	return 1;
}

// The edit box a typed printable character goes to: the focused one, else the default one (HandleInputKey's order).
FMenuEditBox* AMenuBase::TypingEditBox()
{
	const FMenuNames& N = MenuNames();
	if( FocusWidget() && IsMenuClass( FocusStruct(), N.MenuEditBox ) )
		return (FMenuEditBox*)FocusWidget();
	if( DefaultWidget() && IsMenuClass( DefaultStruct(), N.MenuEditBox ) )
		return (FMenuEditBox*)DefaultWidget();
	return NULL;
}

// Escape runs the script's HandleInputBack; Enter selects, or moves on when nothing handles it (TU 0x002095c0).
UBOOL AMenuBase::EditBoxRawKey( FMenuEditBox* W, FName PropName, BYTE Key )
{
	if( Key == 0x1b )
	{
		eventHandleInputBack();
		return 1;
	}
	if( Key == 0x0d )
	{
		if( !DispatchCallback( W->OnSelect, MenuNames().OnSelect, PropName, W->ContextID ) )
			MoveFocusAfterEdit();
		return 1;
	}
	return 0;
}

/*-----------------------------------------------------------------------------
	Binding boxes.
-----------------------------------------------------------------------------*/

// A console command run on the first viewport, and its output.
FString AMenuBase::ViewportCommand( const FString& Cmd )
{
	FStringOutputDevice Ar;
	UClient* Client = XLevel->Engine ? XLevel->Engine->Client : NULL;
	if( Client && Client->Viewports.Num() )
		Client->Viewports(0)->Exec( *Cmd, Ar );
	return Ar;
}

// TU 0x00207bc0
FString AMenuBase::KeyName( INT Key )
{
	return ViewportCommand( FString::Printf( TEXT("KEYNAME %d"), Key ) );
}

// TU 0x00207cb0
FString AMenuBase::KeyBinding( const FString& Name )
{
	return ViewportCommand( FString::Printf( TEXT("KEYBINDING %s"), *Name ) );
}

// Clears every key bound to Alias, then binds the key Name to it (TU 0x00207d90).
void AMenuBase::Rebind( const FString& Name, const FString& Alias )
{
	for( INT Key=0; Key<0xff; Key++ )
	{
		FString OtherName = KeyName( Key );
		if( !OtherName.Len() )
			continue;
		FString Binding = KeyBinding( OtherName );
		if( Binding.Len() && appStricmp( *Binding, *Alias ) == 0 )
			ViewportCommand( FString::Printf( TEXT("SET INPUT %s"), *OtherName ) );
	}
	ViewportCommand( FString::Printf( TEXT("SET INPUT %s %s"), *Name, *Alias ) );
}

// Other binding boxes showing the same key lose it (TU 0x00207ff0).
void AMenuBase::ClearDuplicateKeys( FMenuBindingBox* W )
{
	for( TFieldIterator<UStructProperty> It(GetClass()); It; ++It )
	{
		if( !IsMenuClass( *It, MenuNames().MenuBindingBox ) )
			continue;
		for( INT i=0; i<It->ArrayDim; i++ )
		{
			FMenuBindingBox* E = (FMenuBindingBox*)PropElement( (BYTE*)this, *It, i );
			if( E != W && E->CurrentKey == W->CurrentKey )
			{
				E->CurrentKey = 0;
				E->Blurred.Text = LocalizedKeyNames[0];
				E->Focused.Text = LocalizedKeyNames[E->CurrentKey];
			}
		}
	}
}

// Starts or stops waiting for a key (TU 0x00207a00).
void AMenuBase::BindingBoxSelect( FMenuBindingBox* W )
{
	bRawKeyboardInput = 1;
	if( W->bSelected )
		W->bSelected = 0;
	else
	{
		W->bSelected = 1;
		W->Blurred.Text = TEXT("");
		W->Focused.Text = TEXT("");
	}
}

// Stops waiting for a key when the box loses the focus (TU 0x00207a70).
void AMenuBase::BindingBoxCancel( FMenuBindingBox* W )
{
	if( W->bSelected )
	{
		bRawKeyboardInput = 0;
		W->bSelected = 0;
		W->Blurred.Text = LocalizedKeyNames[W->CurrentKey];
		W->Focused.Text = LocalizedKeyNames[W->CurrentKey];
	}
}

// Binds the pressed key to the box's alias (TU 0x002081d0).
UBOOL AMenuBase::BindingBoxKey( FMenuBindingBox* W, FName PropName, BYTE Key )
{
	if( !W->bSelected )
		return 0;
	FString Name = KeyName( Key );
	if( Name.Len() && Key < 0xff )
	{
		W->CurrentKey = Key;
		Rebind( Name, W->Alias );
		ClearDuplicateKeys( W );
	}
	W->Blurred.Text = LocalizedKeyNames[W->CurrentKey];
	W->Focused.Text = LocalizedKeyNames[W->CurrentKey];
	W->bSelected = 0;
	bRawKeyboardInput = 0;
	DispatchCallback( W->OnSelect, MenuNames().OnSelect, PropName, W->ContextID );
	return 1;
}

// Calls OnAnim with the box's AnimationName (TU 0x00207b60).
void AMenuBase::BindingBoxOnAnim( FMenuBindingBox* W, FName PropName )
{
	UFunction* Function = ResolveHandler( W->OnAnim, MenuNames().OnAnim, PropName );
	if( Function )
	{
		FName AnimationName = W->AnimationName;
		ProcessEvent( Function, &AnimationName );
	}
}

/*-----------------------------------------------------------------------------
	Scroll areas.
-----------------------------------------------------------------------------*/

// The first top-level scroll area containing the normalised point (TU 0x00207410).
UBOOL AMenuBase::ScrollAreaAt( FLOAT X, FLOAT Y, FMenuScrollArea*& Area, FName& AreaName )
{
	const FMenuNames& N = MenuNames();
	for( TFieldIterator<UStructProperty> It(GetClass()); It; ++It )
	{
		if( It->Category == N.MenuDefault || !IsMenuClass( *It, N.MenuScrollArea ) )
			continue;
		for( INT i=0; i<It->ArrayDim; i++ )
		{
			FMenuScrollArea* A = (FMenuScrollArea*)PropElement( (BYTE*)this, *It, i );
			if( A->X1 <= X && X <= A->X2 && A->Y1 <= Y && Y <= A->Y2 )
			{
				Area = A;
				AreaName = It->GetFName();
				return 1;
			}
		}
	}
	return 0;
}

// Page, home and end keys and typed letters over a scroll area (TU 0x00209ad0).
UBOOL AMenuBase::ScrollAreaKey( FMenuScrollArea* Area, FName AreaName, BYTE Key )
{
	const FMenuNames& N = MenuNames();
	switch( Key )
	{
		case 0x21:
		case 0x22:
		{
			UBOOL Up = Key == 0x21;
			if( !DispatchCallback( Up ? Area->OnScrollPageUp : Area->OnScrollPageDown, Up ? N.OnScrollPageUp : N.OnScrollPageDown, AreaName, -1 ) )
				return 0;
			FocusOnWidget( NULL, NULL, 0 );
			bDeferAutoFocus = 1;
			bDeferAutoFocusMouseMove = 0;
			return 1;
		}
		case 0x23:
			return DispatchCallback( Area->OnScrollBottom, N.OnScrollBottom, AreaName, -1 );
		case 0x24:
			return DispatchCallback( Area->OnScrollTop, N.OnScrollTop, AreaName, -1 );
	}
	if( Key >= 0x41 && Key <= 0x5a )
	{
		KeyQueueTimeout = GetMenuDefaults()->KeyQueueTimeout;
		KeyQueue += FString::Printf( TEXT("%c"), (TCHAR)Key );
		return DispatchCallback( Area->OnScrollKey, N.OnScrollKey, AreaName, KeyQueue );
	}
	return 0;
}

/*-----------------------------------------------------------------------------
	The HandleInput natives.
-----------------------------------------------------------------------------*/

// native simulated function HandleInputLeft() (TU 0x00208f60)
void AMenuBase::execHandleInputLeft( FFrame& Stack, RESULT_DECL )
{
	guard(AMenuBase::execHandleInputLeft);
	P_FINISH;
	if( !bAcceptInput )
		return;
	if( FMenuActiveWidget* W = FocusWidget() )
	{
		if( DispatchCallback( W->OnLeft, MenuNames().OnLeft, FocusStruct() ? FocusStruct()->GetFName() : NAME_None, W->ContextID ) )
			return;
		if( IsMenuClass( W, MenuNames().MenuButtonEnum ) )
		{
			FMenuButtonEnum* E = (FMenuButtonEnum*)W;
			if( !E->Items.Num() )
				return;
			PlayMenuSound( SoundOnFocus );
			if( E->bNoWrap )
			{
				if( E->Current >= 1 )
					E->Current--;
			}
			else if( --E->Current < 0 )
				E->Current = E->Items.Num() - 1;
			return;
		}
	}
	Navigate( MENU_NAV_Left );
	unguardexec;
}

// native simulated function HandleInputRight() (TU 0x00209060)
void AMenuBase::execHandleInputRight( FFrame& Stack, RESULT_DECL )
{
	guard(AMenuBase::execHandleInputRight);
	P_FINISH;
	if( !bAcceptInput )
		return;
	if( FMenuActiveWidget* W = FocusWidget() )
	{
		if( DispatchCallback( W->OnRight, MenuNames().OnRight, FocusStruct() ? FocusStruct()->GetFName() : NAME_None, W->ContextID ) )
			return;
		if( IsMenuClass( W, MenuNames().MenuButtonEnum ) )
		{
			FMenuButtonEnum* E = (FMenuButtonEnum*)W;
			if( !E->Items.Num() )
				return;
			PlayMenuSound( SoundOnFocus );
			if( E->bNoWrap )
			{
				if( E->Current < E->Items.Num() - 1 )
					E->Current++;
			}
			else
				E->Current = (E->Current + 1) % E->Items.Num();
			return;
		}
	}
	Navigate( MENU_NAV_Right );
	unguardexec;
}

// native simulated function HandleInputUp() (TU 0x00209160)
void AMenuBase::execHandleInputUp( FFrame& Stack, RESULT_DECL )
{
	guard(AMenuBase::execHandleInputUp);
	P_FINISH;
	if( !bAcceptInput )
		return;
	if( FMenuActiveWidget* W = FocusWidget() )
	{
		if( W->OnUp == MenuNames().MenuStringList )
		{
			StringListStep( W, -1 );
			return;
		}
		if( DispatchCallback( W->OnUp, MenuNames().OnUp, FocusStruct() ? FocusStruct()->GetFName() : NAME_None, W->ContextID ) )
			return;
	}
	Navigate( MENU_NAV_Up );
	unguardexec;
}

// native simulated function HandleInputDown() (TU 0x00209380)
void AMenuBase::execHandleInputDown( FFrame& Stack, RESULT_DECL )
{
	guard(AMenuBase::execHandleInputDown);
	P_FINISH;
	if( !bAcceptInput )
		return;
	if( FMenuActiveWidget* W = FocusWidget() )
	{
		if( W->OnDown == MenuNames().MenuStringList )
		{
			StringListStep( W, 1 );
			return;
		}
		if( DispatchCallback( W->OnDown, MenuNames().OnDown, FocusStruct() ? FocusStruct()->GetFName() : NAME_None, W->ContextID ) )
			return;
	}
	Navigate( MENU_NAV_Down );
	unguardexec;
}

// native simulated function HandleInputSelect() (TU 0x00209a80, also HandleInputStart)
void AMenuBase::execHandleInputSelect( FFrame& Stack, RESULT_DECL )
{
	guard(AMenuBase::execHandleInputSelect);
	P_FINISH;
	if( bAcceptInput && FocusWidget() )
		Select( FocusWidget(), FocusStruct() );
	unguardexec;
}

// native simulated function HandleInputStart() (TU 0x00209a80, the same function as HandleInputSelect)
void AMenuBase::execHandleInputStart( FFrame& Stack, RESULT_DECL )
{
	guard(AMenuBase::execHandleInputStart);
	P_FINISH;
	if( bAcceptInput && FocusWidget() )
		Select( FocusWidget(), FocusStruct() );
	unguardexec;
}

// native simulated event HandleInputBack() (TU 0x00206f50)
void AMenuBase::execHandleInputBack( FFrame& Stack, RESULT_DECL )
{
	guard(AMenuBase::execHandleInputBack);
	P_FINISH;
	if( bAcceptInput )
		CloseMenu();
	unguardexec;
}

// native simulated function bool HandleInputKey( EInputKey Key ): a typed character for the focused or default
// edit box (TU 0x002087c0).
void AMenuBase::execHandleInputKey( FFrame& Stack, RESULT_DECL )
{
	guard(AMenuBase::execHandleInputKey);
	P_GET_BYTE(Key);
	P_FINISH;
	*(DWORD*)Result = 0;
	if( !bAcceptInput )
		return;
	const FMenuNames& N = MenuNames();
	if( FocusWidget() && IsMenuClass( FocusStruct(), N.MenuEditBox ) && EditBoxChar( (FMenuEditBox*)FocusWidget(), Key ) )
	{
		*(DWORD*)Result = 1;
		return;
	}
	if( DefaultWidget() && IsMenuClass( DefaultStruct(), N.MenuEditBox ) && EditBoxChar( (FMenuEditBox*)DefaultWidget(), Key ) )
		*(DWORD*)Result = 1;
	unguardexec;
}

// native simulated function bool HandleInputKeyRaw( EInputKey Key ): keys over a scroll area, a binding box waiting
// for a key, Escape and Enter in an edit box (TU 0x00209d10).
void AMenuBase::execHandleInputKeyRaw( FFrame& Stack, RESULT_DECL )
{
	guard(AMenuBase::execHandleInputKeyRaw);
	P_GET_BYTE(Key);
	P_FINISH;
	*(DWORD*)Result = 0;
	if( !bAcceptInput )
		return;
	const FMenuNames& N = MenuNames();
	FMenuScrollArea* Area;
	FName AreaName;
	if( ScrollAreaAt( MouseX / CanvasSizeX, MouseY / CanvasSizeY, Area, AreaName ) && ScrollAreaKey( Area, AreaName, Key ) )
	{
		*(DWORD*)Result = 1;
		return;
	}
	FMenuActiveWidget* Widgets[2] = { FocusWidget(), DefaultWidget() };
	UStructProperty* Props[2] = { FocusStruct(), DefaultStruct() };
	for( INT i=0; i<2; i++ )
	{
		if( !Widgets[i] )
			continue;
		FName PropName = Props[i] ? Props[i]->GetFName() : NAME_None;
		if( IsMenuClass( Props[i], N.MenuBindingBox ) && BindingBoxKey( (FMenuBindingBox*)Widgets[i], PropName, Key ) )
		{
			*(DWORD*)Result = 1;
			return;
		}
		if( IsMenuClass( Props[i], N.MenuEditBox ) && EditBoxRawKey( (FMenuEditBox*)Widgets[i], PropName, Key ) )
		{
			*(DWORD*)Result = 1;
			return;
		}
	}
	unguardexec;
}

// native simulated function HandleInputMouseDown(): selects the focused widget, double clicks, arms the repeat
// (TU 0x00209ee0).
void AMenuBase::execHandleInputMouseDown( FFrame& Stack, RESULT_DECL )
{
	guard(AMenuBase::execHandleInputMouseDown);
	P_FINISH;
	if( !bAcceptInput )
		return;
	const FMenuNames& N = MenuNames();
	UBOOL bDouble = ClickTime < DoubleClickTime && LastClickWidget() == FocusWidget();
	if( !bDouble )
		ClickTime = 0.f;
	FMenuActiveWidget* W = FocusWidget();
	if( !W )
		return;
	MouseRepeatDelayCurrent = MouseRepeatDelayInitial;
	ClickWidget = (PTRINT)W;
	Select( W, FocusStruct() );
	// The double click goes to the widget focused after the click.
	W = FocusWidget();
	if( W && bDouble )
		DispatchCallback( W->OnDoubleClick, N.OnDoubleClick, FocusStruct() ? FocusStruct()->GetFName() : NAME_None, W->ContextID );
	if( IsMenuClass( FocusStruct(), N.MenuScrollBar ) || IsMenuClass( FocusStruct(), N.MenuBindingBox ) )
		MouseRepeatDelayCurrent = 0.f;
	unguardexec;
}

// native simulated function HandleInputMouseUp(): releases a held scroll bar (TU 0x0020a010).
void AMenuBase::execHandleInputMouseUp( FFrame& Stack, RESULT_DECL )
{
	guard(AMenuBase::execHandleInputMouseUp);
	P_FINISH;
	if( !bAcceptInput )
		return;
	FMenuActiveWidget* W = FocusWidget();
	if( W && FocusStruct() && IsMenuClass( FocusStruct(), MenuNames().MenuScrollBar ) && ((FMenuScrollBar*)W)->bSelected )
		Select( W, FocusStruct() );
	MouseRepeatDelayCurrent = 0.f;
	unguardexec;
}

// native simulated function HandleInputMouseMove(): empty on the Xbox (TU 0x00208360).
void AMenuBase::execHandleInputMouseMove( FFrame& Stack, RESULT_DECL )
{
	P_FINISH;
}

// native simulated function bool HandleInputWheelUp(): scrolls the scroll area under the mouse (TU 0x0020a0a0).
void AMenuBase::execHandleInputWheelUp( FFrame& Stack, RESULT_DECL )
{
	guard(AMenuBase::execHandleInputWheelUp);
	P_FINISH;
	FMenuScrollArea* Area;
	FName AreaName;
	*(DWORD*)Result = 0;
	if( !ScrollAreaAt( MouseX / CanvasSizeX, MouseY / CanvasSizeY, Area, AreaName ) )
		return;
	DispatchCallback( Area->OnScrollLineUp, MenuNames().OnScrollLineUp, AreaName, -1 );
	FocusOnWidget( NULL, NULL, 0 );
	bDeferAutoFocus = 1;
	bDeferAutoFocusMouseMove = 0;
	*(DWORD*)Result = 1;
	unguardexec;
}

// native simulated function bool HandleInputWheelDown() (TU 0x0020a1a0)
void AMenuBase::execHandleInputWheelDown( FFrame& Stack, RESULT_DECL )
{
	guard(AMenuBase::execHandleInputWheelDown);
	P_FINISH;
	FMenuScrollArea* Area;
	FName AreaName;
	*(DWORD*)Result = 0;
	if( !ScrollAreaAt( MouseX / CanvasSizeX, MouseY / CanvasSizeY, Area, AreaName ) )
		return;
	DispatchCallback( Area->OnScrollLineDown, MenuNames().OnScrollLineDown, AreaName, -1 );
	FocusOnWidget( NULL, NULL, 0 );
	bDeferAutoFocus = 1;
	bDeferAutoFocusMouseMove = 0;
	*(DWORD*)Result = 1;
	unguardexec;
}

/*-----------------------------------------------------------------------------
	Script-callable focus and selection.
-----------------------------------------------------------------------------*/

// native simulated function FocusOnNothing() (TU 0x0020a2a0)
void AMenuBase::execFocusOnNothing( FFrame& Stack, RESULT_DECL )
{
	guard(AMenuBase::execFocusOnNothing);
	P_FINISH;
	FocusOnWidget( NULL, NULL, 0 );
	unguardexec;
}

// native simulated function FocusOnWidget( MenuActiveWidget Widget ) (TU 0x002096c0)
void AMenuBase::execFocusOnWidget( FFrame& Stack, RESULT_DECL )
{
	guard(AMenuBase::execFocusOnWidget);
	P_GET_WIDGET_REF(FMenuActiveWidget,Widget);
	P_FINISH;
	if( Widget && !Widget->bHidden && !Widget->bDisabled )
		FocusOnWidget( Widget, NULL, 1 );
	unguardexec;
}

// native simulated function SelectWidget( MenuActiveWidget Widget ) (TU 0x0020a2e0)
void AMenuBase::execSelectWidget( FFrame& Stack, RESULT_DECL )
{
	guard(AMenuBase::execSelectWidget);
	P_GET_WIDGET_REF(FMenuActiveWidget,Widget);
	P_FINISH;
	if( Widget && !Widget->bHidden && !Widget->bDisabled )
		Select( Widget, NULL );
	unguardexec;
}

// native simulated function DeSelectCheckbox( MenuCheckBox Checkbox ): clears it, calling only an explicit OnToggle
// (TU 0x00208390).
void AMenuBase::execDeSelectCheckbox( FFrame& Stack, RESULT_DECL )
{
	guard(AMenuBase::execDeSelectCheckbox);
	P_GET_WIDGET_REF(FMenuCheckBox,Checkbox);
	P_FINISH;
	if( Checkbox && Checkbox->bSelected )
	{
		Checkbox->bSelected = 0;
		DispatchCallback( Checkbox->OnToggle, MenuNames().OnToggle, NAME_None, Checkbox->ContextID );
	}
	unguardexec;
}

// native simulated function SetDefaultFocusWidget( MenuActiveWidget Widget ): selects the widget and makes it
// receive keys after the focused one (TU 0x0020a360).
void AMenuBase::execSetDefaultFocusWidget( FFrame& Stack, RESULT_DECL )
{
	guard(AMenuBase::execSetDefaultFocusWidget);
	P_GET_WIDGET_REF(FMenuActiveWidget,Widget);
	P_FINISH;
	if( !Widget )
		return;
	if( !Widget->bHidden && !Widget->bDisabled )
		Select( Widget, NULL );
	DefaultFocusWidget = (PTRINT)Widget;
	DefaultFocusStruct = (PTRINT)FindStructProperty( Widget );
	unguardexec;
}
