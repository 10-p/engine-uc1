/*=============================================================================
	AMenuDefaults.cpp: widget initialisation when a menu is spawned: locked and platform widgets, the initial
	focus, positions and properties copied down static arrays, sub-widget, style and MenuDefault blocks, filled-in
	defaults, the Title Update's fixes of two menus.
=============================================================================*/

#include "AMenuPrivate.h"

/*-----------------------------------------------------------------------------
	Copying defaults.
-----------------------------------------------------------------------------*/

// Whether Size bytes at Data are all zero (TU 0x0020c070).
static UBOOL MenuIsZero( const BYTE* Data, INT Size )
{
	for( INT i=0; i<Size; i++ )
		if( Data[i] )
			return 0;
	return 1;
}

// Copies Src to Dest where Dest is zero; structs member by member, the atomic Vector, Rotator, Color and Plane only
// when entirely zero; never dynamic arrays nor the Platform, bLocked, bHidden and AnimationName members
// (TU 0x00201430).
static void CopyIfZero( UProperty* Prop, BYTE* Dest, BYTE* Src )
{
	const FMenuNames& N = MenuNames();
	FName Name = Prop->GetFName();
	if( Name == N.Platform || Name == N.bLocked || Name == N.bHidden || Name == N.AnimationName )
		return;
	if( Prop->IsA(UArrayProperty::StaticClass()) )
		return;
	UBOOL Zero = MenuIsZero( Dest, Prop->ElementSize );
	if( UStructProperty* SP = Cast<UStructProperty>(Prop) )
	{
		FName StructName = SP->Struct->GetFName();
		if( Zero || (StructName != NAME_Vector && StructName != NAME_Color && StructName != NAME_Rotator && StructName != NAME_Plane) )
			for( TFieldIterator<UProperty> It(SP->Struct); It; ++It )
				for( INT i=0; i<It->ArrayDim; i++ )
					CopyIfZero( *It, PropElement(Dest,*It,i), PropElement(Src,*It,i) );
		return;
	}
	if( Zero )
		Prop->CopySingleValue( Dest, Src );
}

// Whether a struct property is a widget or contains one (TU 0x002016a0).
static UBOOL ContainsWidgetType( UStructProperty* Prop )
{
	if( AMenuBase::IsMenuClass( Prop, MenuNames().MenuWidgetBase ) )
		return 1;
	for( TFieldIterator<UStructProperty> It(Prop->Struct); It; ++It )
		if( ContainsWidgetType( *It ) )
			return 1;
	return 0;
}

/*-----------------------------------------------------------------------------
	The passes of Spawned.
-----------------------------------------------------------------------------*/

// Hides every widget with bLocked when the entry level's game is locked (TU 0x00201790).
void AMenuBase::HideLockedWidgets()
{
	guard(AMenuBase::HideLockedWidgets);
	UGameEngine* GameEngine = Cast<UGameEngine>(XLevel->Engine);
	ULevel* Entry = GameEngine ? GameEngine->GEntry : NULL;
	if( !Entry || !Entry->Actors.Num() )
		return;
	ALevelInfo* EntryInfo = Cast<ALevelInfo>(Entry->Actors(0));
	if( !EntryInfo || !EntryInfo->Game || !EntryInfo->Game->bLocked )
		return;
	for( TFieldIterator<UStructProperty> It(GetClass()); It; ++It )
	{
		if( !IsMenuClass( *It, MenuNames().MenuWidgetBase ) )
			continue;
		for( INT i=0; i<It->ArrayDim; i++ )
		{
			FMenuWidgetBase* W = (FMenuWidgetBase*)PropElement( (BYTE*)this, *It, i );
			if( W->bLocked )
				W->bHidden = 1;
		}
	}
	unguard;
}

// Hides the widgets of the other platform: PC widgets on the console (TU 0x002018c0).
void AMenuBase::HidePlatformWidgets()
{
	guard(AMenuBase::HidePlatformWidgets);
	UBOOL Console = MenuIsConsole();
	for( TFieldIterator<UStructProperty> It(GetClass()); It; ++It )
	{
		if( !IsMenuClass( *It, MenuNames().MenuWidgetBase ) )
			continue;
		for( INT i=0; i<It->ArrayDim; i++ )
		{
			FMenuWidgetBase* W = (FMenuWidgetBase*)PropElement( (BYTE*)this, *It, i );
			if( (W->Platform == MWP_PC && Console) || (W->Platform == MWP_Console && !Console) )
				W->bHidden = 1;
		}
	}
	unguard;
}

// Clears bHasFocus of every eligible widget the defaults focus; the first one gets the focus at the first
// DrawMenu (TU 0x00206f90).
void AMenuBase::TakeInitialFocus()
{
	guard(AMenuBase::TakeInitialFocus);
	const FMenuNames& N = MenuNames();
	UBOOL Found = 0;
	for( TFieldIterator<UStructProperty> It(GetClass()); It; ++It )
	{
		if( It->Category == N.MenuDefault )
			continue;
		if( IsMenuClass( *It, N.MenuActiveWidget ) )
		{
			for( INT i=0; i<It->ArrayDim; i++ )
			{
				FMenuActiveWidget* W = (FMenuActiveWidget*)PropElement( (BYTE*)this, *It, i );
				if( !W->bHidden && !W->bDisabled && !W->bIgnoreController && W->bHasFocus )
				{
					W->bHasFocus = 0;
					if( !Found )
					{
						WidgetInAutoFocus = (PTRINT)W;
						StructInAutoFocus = (PTRINT)*It;
						Found = 1;
					}
				}
			}
		}
		else if( IsMenuClass( *It, N.MenuStringList ) )
		{
			for( INT i=0; i<It->ArrayDim; i++ )
			{
				FMenuStringList* L = (FMenuStringList*)PropElement( (BYTE*)this, *It, i );
				for( INT j=0; j<L->Items.Num(); j++ )
				{
					FMenuButtonText* W = &L->Items(j);
					if( !W->bHidden && !W->bDisabled && !W->bIgnoreController && W->bHasFocus )
					{
						W->bHasFocus = 0;
						if( !Found )
						{
							WidgetInAutoFocus = (PTRINT)W;
							StructInAutoFocus = 0;
							Found = 1;
						}
					}
				}
			}
		}
	}
	unguard;
}

// Interpolates a PosX/PosY that is zero in an element of a static widget array from the first and second (or
// last) elements; Visible counts the visible elements before it (TU 0x002019d0, 0x00201220).
static void InterpolatePosition( UProperty* Prop, INT Visible, INT Count, BYTE* Element, BYTE* First, BYTE* Second, BYTE* Last )
{
	const FMenuNames& N = MenuNames();
	if( Prop->IsA(UFloatProperty::StaticClass()) )
	{
		if( Prop->GetFName() != N.PosX && Prop->GetFName() != N.PosY )
			return;
		FLOAT* V = (FLOAT*)Element;
		FLOAT F = *(FLOAT*)First, S = *(FLOAT*)Second, L = *(FLOAT*)Last;
		if( *V == 0.f && F != 0.f )
		{
			if( S != 0.f )
				*V = (S - F) * (FLOAT)Visible + F;
			else if( L != 0.f )
				*V = (L - F) / (FLOAT)(Count - 1) * (FLOAT)Visible + F;
		}
		return;
	}
	UStructProperty* SP = Cast<UStructProperty>(Prop);
	if( !SP )
		return;
	for( TFieldIterator<UProperty> It(SP->Struct); It; ++It )
		for( INT i=0; i<It->ArrayDim; i++ )
		{
			INT Offset = It->Offset + i*It->ElementSize;
			InterpolatePosition( *It, Visible, Count, Element+Offset, First+Offset, Second+Offset, Last+Offset );
		}
}

// TU 0x00201be0 (from 0x00201d80)
void AMenuBase::InterpolateArrayPositions( UStruct* Struct, BYTE* Base )
{
	for( TFieldIterator<UStructProperty> It(Struct); It; ++It )
	{
		if( ContainsWidgetType( *It ) )
		{
			if( It->ArrayDim < 2 )
				continue;
			INT Count = It->ArrayDim;
			BYTE* First = PropElement( Base, *It, 0 );
			BYTE* Second = PropElement( Base, *It, 1 );
			BYTE* Last = PropElement( Base, *It, Count-1 );
			INT Visible = 0;
			for( INT i=0; i<Count; i++ )
			{
				BYTE* Element = PropElement( Base, *It, i );
				if( ((FMenuWidgetBase*)Element)->bHidden == 0 )
					InterpolatePosition( *It, Visible++, Count, Element, First, Second, Last );
			}
		}
		if( !IsMenuClass( *It, MenuNames().MenuWidgetBase ) )
			for( INT i=0; i<It->ArrayDim; i++ )
				InterpolateArrayPositions( It->Struct, PropElement( Base, *It, i ) );
	}
}

// Copies the first element of every static widget array into the zero members of the others (TU 0x00201d90, from
// 0x00201ef0).
void AMenuBase::CopyDownArrays( UStruct* Struct, BYTE* Base )
{
	for( TFieldIterator<UStructProperty> It(Struct); It; ++It )
	{
		if( ContainsWidgetType( *It ) )
		{
			if( It->ArrayDim < 2 )
				continue;
			for( INT i=1; i<It->ArrayDim; i++ )
				CopyIfZero( *It, PropElement( Base, *It, i ), PropElement( Base, *It, 0 ) );
		}
		if( !IsMenuClass( *It, MenuNames().MenuWidgetBase ) )
			for( INT i=0; i<It->ArrayDim; i++ )
				CopyDownArrays( It->Struct, PropElement( Base, *It, i ) );
	}
}

// The field of a struct named Name (TU 0x001ff5f0).
static UProperty* FindStructField( UStruct* Struct, FName Name )
{
	for( TFieldIterator<UProperty> It(Struct); It; ++It )
		if( It->GetFName() == Name )
			return *It;
	return NULL;
}

// Copies From into the zero members of To, element by element, as the property Prop.
static void CopySubWidget( UProperty* Prop, UProperty* From, UProperty* To, INT Count, BYTE* Base )
{
	for( INT i=0; i<Count; i++ )
		CopyIfZero( Prop, Base + To->Offset + i*From->ElementSize, Base + From->Offset + i*From->ElementSize );
}

// Fills a widget's states from each other, Blurred -> Focused, Blurred -> SelectedBlurred, SelectedBlurred ->
// SelectedFocused, BackgroundBlurred -> BackgroundFocused, BackgroundFocused -> BackgroundSelected, then does the
// same inside every member (TU 0x00201f00, from 0x00202230).
static void CopySubWidgetsIn( UProperty* Prop, BYTE* Base )
{
	const FMenuNames& N = MenuNames();
	UStructProperty* SP = Cast<UStructProperty>(Prop);
	if( !SP )
		return;
	UStruct* S = SP->Struct;
	UProperty* Blurred = FindStructField( S, N.Blurred );
	UProperty* Focused = FindStructField( S, N.Focused );
	UProperty* SelectedFocused = FindStructField( S, N.SelectedFocused );
	UProperty* SelectedBlurred = FindStructField( S, N.SelectedBlurred );
	UProperty* BackgroundBlurred = FindStructField( S, N.BackgroundBlurred );
	UProperty* BackgroundFocused = FindStructField( S, N.BackgroundFocused );
	UProperty* BackgroundSelected = FindStructField( S, N.BackgroundSelected );
	if( Blurred )
	{
		if( Focused )
			CopySubWidget( Blurred, Blurred, Focused, Focused->ArrayDim, Base );
		if( SelectedBlurred )
			CopySubWidget( SelectedBlurred, Blurred, SelectedBlurred, Blurred->ArrayDim, Base );
	}
	if( SelectedFocused && SelectedBlurred )
		CopySubWidget( SelectedBlurred, SelectedBlurred, SelectedFocused, SelectedFocused->ArrayDim, Base );
	if( !BackgroundBlurred || BackgroundFocused )
	{
		if( BackgroundBlurred )
			CopySubWidget( BackgroundBlurred, BackgroundBlurred, BackgroundFocused, BackgroundFocused->ArrayDim, Base );
		if( BackgroundFocused && BackgroundSelected )
			CopySubWidget( BackgroundFocused, BackgroundFocused, BackgroundSelected, BackgroundSelected->ArrayDim, Base );
	}
	for( TFieldIterator<UProperty> It(S); It; ++It )
		for( INT i=0; i<It->ArrayDim; i++ )
			CopySubWidgetsIn( *It, PropElement( Base, *It, i ) );
}

// TU 0x00202230
void AMenuBase::CopySubWidgetDefaults( UStruct* Struct, BYTE* Base )
{
	for( TFieldIterator<UProperty> It(Struct); It; ++It )
		for( INT i=0; i<It->ArrayDim; i++ )
			CopySubWidgetsIn( *It, PropElement( Base, *It, i ) );
}

// Fills a widget from its Style widget and from the MenuDefault block of its type; other structs are walked
// (TU 0x002022d0, from 0x00202660).
static void ApplyStyleAndDefaults( AMenuBase* Menu, UProperty* Prop, BYTE* W )
{
	const FMenuNames& N = MenuNames();
	if( Prop->Category == N.MenuDefault )
		return;
	UStructProperty* SP = Cast<UStructProperty>(Prop);
	if( !SP )
		return;
	if( AMenuBase::IsMenuClass( SP, N.MenuWidgetBase ) && ((FMenuWidgetBase*)W)->Style != NAME_None )
	{
		BYTE* Style = Menu->FindWidgetByName( ((FMenuWidgetBase*)W)->Style );
		UStructProperty* StyleProp = Style ? Menu->FindStructProperty( Style ) : NULL;
		if( StyleProp && SP->Struct->GetFName() == StyleProp->Struct->GetFName() )
			CopyIfZero( SP, W, Style );
	}
	// A MenuButtonEnum passes the MenuButtonText test first and gets DefaultMenuButtonText.
	struct { FName FMenuNames::*Type; BYTE* Defaults; } Blocks[] =
	{
		{ &FMenuNames::MenuText,			(BYTE*)&Menu->DefaultMenuText },
		{ &FMenuNames::MenuScrollBar,		(BYTE*)&Menu->DefaultMenuScrollBar },
		{ &FMenuNames::MenuDecoText,		(BYTE*)&Menu->DefaultMenuDecoText },
		{ &FMenuNames::MenuBindingBox,		(BYTE*)&Menu->DefaultMenuBindingBox },
		{ &FMenuNames::MenuButtonSprite,	(BYTE*)&Menu->DefaultMenuButtonSprite },
		{ &FMenuNames::MenuEditBox,			(BYTE*)&Menu->DefaultMenuEditBox },
		{ &FMenuNames::MenuButtonText,		(BYTE*)&Menu->DefaultMenuButtonText },
		{ &FMenuNames::MenuButtonEnum,		(BYTE*)&Menu->DefaultMenuButtonEnum },
		{ &FMenuNames::MenuCheckBoxSprite,	(BYTE*)&Menu->DefaultMenuCheckBoxSprite },
		{ &FMenuNames::MenuCheckBoxText,	(BYTE*)&Menu->DefaultMenuCheckBoxText },
		{ &FMenuNames::MenuStringList,		(BYTE*)&Menu->DefaultMenuStringList },
	};
	for( INT b=0; b<ARRAY_COUNT(Blocks); b++ )
		if( AMenuBase::IsMenuClass( SP, N.*(Blocks[b].Type) ) )
		{
			CopyIfZero( SP, W, Blocks[b].Defaults );
			return;
		}
	for( TFieldIterator<UProperty> It(SP->Struct); It; ++It )
		for( INT i=0; i<It->ArrayDim; i++ )
			ApplyStyleAndDefaults( Menu, *It, PropElement( W, *It, i ) );
}

// TU 0x00202660
void AMenuBase::ApplyStylesAndDefaults( UStruct* Struct, BYTE* Base )
{
	for( TFieldIterator<UProperty> It(Struct); It; ++It )
		for( INT i=0; i<It->ArrayDim; i++ )
			ApplyStyleAndDefaults( this, *It, PropElement( Base, *It, i ) );
}

// A sprite's texture, scale, style and colour when they are unset (TU 0x00202700).
static void FillSpriteDefaults( FMenuSprite* S )
{
	if( !S->WidgetTexture )
		S->WidgetTexture = (UMaterial*)UObject::StaticFindObject( UTexture::StaticClass(), ANY_PACKAGE, TEXT("DefaultTexture") );
	if( S->ScaleX == 0.f )
		S->ScaleX = 1.f;
	if( S->ScaleY == 0.f )
		S->ScaleY = 1.f;
	if( S->RenderStyle == STY_None )
		S->RenderStyle = STY_Alpha;
	if( S->DrawColor.DWColor() == 0 )
		S->DrawColor = FColor(255,255,255,255);
}

// A text's scale, style and colour when they are unset (TU 0x002012f0; deco text 0x00201370).
template<class T> static void FillTextDefaults( T* Text )
{
	if( Text->ScaleX == 0.f )
		Text->ScaleX = 1.f;
	if( Text->ScaleY == 0.f )
		Text->ScaleY = 1.f;
	if( Text->RenderStyle == STY_None )
		Text->RenderStyle = STY_Alpha;
	if( Text->DrawColor.DWColor() == 0 )
		Text->DrawColor = FColor(255,255,255,255);
}

// Hides a button background that is all zero (TU 0x002012a0).
static void FillButtonDefaults( FMenuButton* B )
{
	if( MenuIsZero( (BYTE*)&B->BackgroundBlurred, sizeof(FMenuSprite) ) )
		B->BackgroundBlurred.bHidden = 1;
	if( MenuIsZero( (BYTE*)&B->BackgroundFocused, sizeof(FMenuSprite) ) )
		B->BackgroundFocused.bHidden = 1;
}

// Tries a key for a binding box: its name must be bound to the box's alias and have a localized name
// (TU 0x002027c0).
UBOOL AMenuBase::TryBindingKey( FMenuBindingBox* Box, INT Key )
{
	FString Name = KeyName( Key );
	if( !Name.Len() )
		return 0;
	FString Binding = KeyBinding( Name );
	if( !Binding.Len() )
		return 0;
	if( appStricmp( *Binding, *Box->Alias ) != 0 || !LocalizedKeyNames[Key].Len() )
		return 0;
	Box->CurrentKey = Key;
	Box->Blurred.Text = LocalizedKeyNames[Key];
	Box->Focused.Text = LocalizedKeyNames[Box->CurrentKey];
	return 1;
}

// The first key bound to a binding box's alias, searched letters first (TU 0x00202910).
void AMenuBase::FindBindingBoxKey( FMenuBindingBox* Box )
{
	guard(AMenuBase::FindBindingBoxKey);
	if( !Box->Alias.Len() )
		return;
	INT Key;
	for( Key=0x41; Key<0x5b; Key++ )
		if( TryBindingKey( Box, Key ) )
			return;
	// Space, Tab, Backspace, CapsLock, Escape, MouseWheelUp, MouseWheelDown; then arrows, digits, numpad digits,
	// mouse axes, F1..F24 and every key.
	static const BYTE Singles[] = { 0x20, 0x09, 0x08, 0x14, 0x1b, 0xec, 0xed };
	for( INT i=0; i<ARRAY_COUNT(Singles); i++ )
		if( TryBindingKey( Box, Singles[i] ) )
			return;
	static const INT Ranges[][2] = { {0x25,0x29}, {0x30,0x3a}, {0x60,0x6a}, {0xe4,0xe8}, {0x70,0x88}, {0x00,0xff} };
	for( INT r=0; r<ARRAY_COUNT(Ranges); r++ )
		for( Key=Ranges[r][0]; Key<Ranges[r][1]; Key++ )
			if( TryBindingKey( Box, Key ) )
				return;
	unguard;
}

// Fills unset sprite and text members, hides empty button backgrounds, finds binding-box keys (TU 0x00202a80, from
// 0x00202c40).
static void FillDefaultsIn( AMenuBase* Menu, UProperty* Prop, BYTE* W )
{
	const FMenuNames& N = MenuNames();
	UStructProperty* SP = Cast<UStructProperty>(Prop);
	if( !SP )
		return;
	if( AMenuBase::IsMenuClass( SP, N.MenuSprite ) )
	{
		FillSpriteDefaults( (FMenuSprite*)W );
		return;
	}
	if( AMenuBase::IsMenuClass( SP, N.MenuText ) )
	{
		FillTextDefaults( (FMenuText*)W );
		return;
	}
	if( AMenuBase::IsMenuClass( SP, N.MenuDecoText ) )
	{
		FillTextDefaults( (FMenuDecoText*)W );
		return;
	}
	if( AMenuBase::IsMenuClass( SP, N.MenuButton ) )
		FillButtonDefaults( (FMenuButton*)W );
	if( AMenuBase::IsMenuClass( SP, N.MenuBindingBox ) )
		Menu->FindBindingBoxKey( (FMenuBindingBox*)W );
	for( TFieldIterator<UProperty> It(SP->Struct); It; ++It )
		for( INT i=0; i<It->ArrayDim; i++ )
			FillDefaultsIn( Menu, *It, PropElement( W, *It, i ) );
}

// TU 0x00202c40
void AMenuBase::FillDefaults( UStruct* Struct, BYTE* Base )
{
	for( TFieldIterator<UProperty> It(Struct); It; ++It )
		for( INT i=0; i<It->ArrayDim; i++ )
			FillDefaultsIn( this, *It, PropElement( Base, *It, i ) );
}

/*-----------------------------------------------------------------------------
	Title Update fixes and Spawned.
-----------------------------------------------------------------------------*/

// A struct property of a class found by name, case-insensitively (TU 0x00200910).
static UProperty* FindPropertyByString( UClass* Class, const TCHAR* Name )
{
	for( TFieldIterator<UStructProperty> It(Class); It; ++It )
		if( appStricmp( It->GetName(), Name ) == 0 )
			return *It;
	return NULL;
}

// The Title Update raises MenuMatchMakingAvailableMatches' ping timeout from 15 to 120 seconds by patching the
// float literal of PingingServers.BeginState in memory, and hides the second row of MenuSettingsInput's options in
// network games (part of TU 0x002009b0; disc 0x001fcbe0 has neither).
void AMenuBase::ApplyTitleUpdateFixes()
{
	guard(AMenuBase::ApplyTitleUpdateFixes);
	if( !GTitleUpdate )
		return;
	const FMenuNames& N = MenuNames();
	FName ClassName = GetClass()->GetFName();
	if( ClassName == N.MenuMatchMakingAvailableMatches )
	{
		UState* State = FindState( N.PingingServers );
		UFunction* BeginState = NULL;
		for( TFieldIterator<UFunction> It(State); It; ++It )
			if( It->GetFName() == NAME_BeginState )
			{
				BeginState = *It;
				break;
			}
		// The Xbox writes F0 42 over the high half of 15.0f (00 00 70 41) at bytes 0x54..0x55; every later spawn
		// finds 120.0f there already.
		FLOAT* Literal = BeginState && BeginState->Script.Num() > 0x55 && BeginState->Script(0x51) == EX_FloatConst ? (FLOAT*)&BeginState->Script(0x52) : NULL;
		if( Literal && (*Literal == 15.f || *Literal == 120.f) )
		{
			BeginState->Script(0x54) = 0xf0;
			BeginState->Script(0x55) = 0x42;
		}
		else if( BeginState )
			debugf( NAME_Warning, TEXT("%s: PingingServers.BeginState differs from UC1's; ping timeout not patched"), GetName() );
	}
	else if( ClassName == N.MenuSettingsInput )
	{
		INT Hide = Level->NetMode != NM_Standalone;
		static const TCHAR* Rows[] = { TEXT("OptionLabels"), TEXT("ArrowsLeft"), TEXT("ArrowsRight"), TEXT("Options") };
		for( INT i=0; i<ARRAY_COUNT(Rows); i++ )
			if( UProperty* Prop = FindPropertyByString( GetClass(), Rows[i] ) )
				((FMenuWidgetBase*)PropElement( (BYTE*)this, Prop, 1 ))->bHidden = Hide;
	}
	unguard;
}

// Initialises the widgets of a menu before PreBeginPlay (TU 0x002009b0).
void AMenuBase::Spawned()
{
	guard(AMenuBase::Spawned);
	Super::Spawned();
	WidgetInFocus = 0;
	StructInFocus = 0;
	WidgetInAutoFocus = 0;
	StructInAutoFocus = 0;
	HideLockedWidgets();
	HidePlatformWidgets();
	TakeInitialFocus();
	InterpolateArrayPositions( GetClass(), (BYTE*)this );
	CopyDownArrays( GetClass(), (BYTE*)this );
	CopySubWidgetDefaults( GetClass(), (BYTE*)this );
	ApplyStylesAndDefaults( GetClass(), (BYTE*)this );
	FillDefaults( GetClass(), (BYTE*)this );
	ApplyTitleUpdateFixes();
	if( !WidgetInFocus && !WidgetInAutoFocus )
		FocusOnSomething();
	unguard;
}
