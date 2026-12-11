/*=============================================================================
	AMenuBase.cpp: UC1's native menu system: classes, names, reflection helpers, callbacks, sounds, the layout
	natives CenterArray and FitBorderBox, and the Title Update's CallFunction hook.
=============================================================================*/

#include "AMenuPrivate.h"

IMPLEMENT_CLASS(AMenuBase);
IMPLEMENT_CLASS(AMenuTemplate);
IMPLEMENT_CLASS(AMenuTemplateTitled);
IMPLEMENT_CLASS(AMenuTemplateTitledA);
IMPLEMENT_CLASS(AMenuTemplateTitledB);
IMPLEMENT_CLASS(AMenuTemplateTitledBA);
IMPLEMENT_CLASS(AMenuTemplateTitledBX);
IMPLEMENT_CLASS(AMenuTemplateTitledBXA);
IMPLEMENT_CLASS(AMenuVirtualKeyboard);

/*-----------------------------------------------------------------------------
	Names.
-----------------------------------------------------------------------------*/

// FNAME_Keep: the cached names survive the purge of names that no loaded object refers to.
#define MENU_NAME(n) n = FName(TEXT(#n), FNAME_Keep);

FMenuNames::FMenuNames()
{
	MENU_NAME(MenuWidgetBase) MENU_NAME(MenuSprite) MENU_NAME(MenuText) MENU_NAME(MenuDecoText)
	MENU_NAME(MenuActiveWidget) MENU_NAME(MenuButton) MENU_NAME(MenuButtonSprite) MENU_NAME(MenuButtonText)
	MENU_NAME(MenuButtonEnum) MENU_NAME(MenuCheckBox) MENU_NAME(MenuCheckBoxSprite) MENU_NAME(MenuCheckBoxText)
	MENU_NAME(MenuEditBox) MENU_NAME(MenuStringList) MENU_NAME(MenuDefault) MENU_NAME(MenuBindingBox)
	MENU_NAME(MenuLayer) MENU_NAME(MenuScrollBar) MENU_NAME(MenuActor) MENU_NAME(MenuScrollArea)
	MENU_NAME(OnFocus) MENU_NAME(OnBlur) MENU_NAME(OnSelect) MENU_NAME(OnDoubleClick) MENU_NAME(OnLeft)
	MENU_NAME(OnRight) MENU_NAME(OnUp) MENU_NAME(OnDown) MENU_NAME(OnToggle) MENU_NAME(OnScroll) MENU_NAME(OnAnim)
	MENU_NAME(ScrollHitTop) MENU_NAME(ScrollHitBottom) MENU_NAME(HandleInputBack) MENU_NAME(OnScrollTop)
	MENU_NAME(OnScrollPageUp) MENU_NAME(OnScrollLineUp) MENU_NAME(OnScrollLineDown) MENU_NAME(OnScrollPageDown)
	MENU_NAME(OnScrollBottom) MENU_NAME(OnScrollKey)
	MENU_NAME(PosX) MENU_NAME(PosY) MENU_NAME(Blurred) MENU_NAME(Focused) MENU_NAME(SelectedBlurred)
	MENU_NAME(SelectedFocused) MENU_NAME(BackgroundBlurred) MENU_NAME(BackgroundFocused) MENU_NAME(BackgroundSelected)
	MENU_NAME(Platform) MENU_NAME(bLocked) MENU_NAME(bHidden) MENU_NAME(AnimationName)
	MENU_NAME(OnAButton) MENU_NAME(MenuConnectionFailed) MENU_NAME(MenuMatchMakingMatchDetails)
	MENU_NAME(MenuMatchMakingAvailableMatches) MENU_NAME(MenuLivePasscode) MENU_NAME(MenuLiveAutoUpdate)
	MENU_NAME(MenuLiveSignIn) MENU_NAME(MenuSettingsInput) MENU_NAME(PingingServers) MENU_NAME(RefreshServerList)
	MENU_NAME(Servers) MENU_NAME(ServerListColumns) MENU_NAME(bg06)
}

const FMenuNames& MenuNames()
{
	static FMenuNames* Names = NULL;
	if( !Names )
		Names = new FMenuNames;
	return *Names;
}

/*-----------------------------------------------------------------------------
	Reflection: the natives find widgets through the menu class's properties.
-----------------------------------------------------------------------------*/

// TU 0x001fef60
UBOOL AMenuBase::IsMenuClass( UStructProperty* Prop, FName StructName )
{
	if( !Prop )
		return 0;
	for( UStruct* S=Prop->Struct; S; S=S->GetSuperStruct() )
		if( S->GetFName() == StructName )
			return 1;
	return 0;
}

// TU 0x001ffe40
UBOOL AMenuBase::IsMenuClass( void* Widget, FName StructName )
{
	return IsMenuClass( FindStructProperty(Widget), StructName );
}

// The innermost struct property whose element at Addr is, or contains, Widget (TU 0x001ff7a0).
static UStructProperty* FindStructPropertyIn( UStructProperty* Prop, BYTE* Addr, void* Widget )
{
	if( Addr == Widget )
		return Prop;
	for( TFieldIterator<UProperty> It(Prop->Struct); It; ++It )
	{
		if( UStructProperty* SP = Cast<UStructProperty>(*It) )
		{
			for( INT i=0; i<SP->ArrayDim; i++ )
				if( UStructProperty* Found = FindStructPropertyIn( SP, PropElement(Addr,SP,i), Widget ) )
					return Found;
		}
		else if( UArrayProperty* AP = Cast<UArrayProperty>(*It) )
		{
			UStructProperty* Inner = Cast<UStructProperty>(AP->Inner);
			if( !Inner )
				continue;
			for( INT i=0; i<AP->ArrayDim; i++ )
			{
				FArray* Array = (FArray*)PropElement(Addr,AP,i);
				for( INT j=0; j<Array->Num(); j++ )
					if( UStructProperty* Found = FindStructPropertyIn( Inner, (BYTE*)Array->GetData() + j*Inner->ElementSize, Widget ) )
						return Found;
			}
		}
	}
	return NULL;
}

// TU 0x001ff9f0
UStructProperty* AMenuBase::FindStructProperty( void* Widget )
{
	for( TFieldIterator<UStructProperty> It(GetClass()); It; ++It )
		for( INT i=0; i<It->ArrayDim; i++ )
			if( UStructProperty* Found = FindStructPropertyIn( *It, PropElement((BYTE*)this,*It,i), Widget ) )
				return Found;
	return NULL;
}

// Whether the element at Addr of Prop is, or contains, Widget (TU 0x001ffad0).
static UBOOL StructContains( UStructProperty* Prop, BYTE* Addr, void* Widget )
{
	if( Addr == Widget )
		return 1;
	for( TFieldIterator<UProperty> It(Prop->Struct); It; ++It )
	{
		if( UStructProperty* SP = Cast<UStructProperty>(*It) )
		{
			for( INT i=0; i<SP->ArrayDim; i++ )
				if( StructContains( SP, PropElement(Addr,SP,i), Widget ) )
					return 1;
		}
		else if( UArrayProperty* AP = Cast<UArrayProperty>(*It) )
		{
			UStructProperty* Inner = Cast<UStructProperty>(AP->Inner);
			if( !Inner )
				continue;
			for( INT i=0; i<AP->ArrayDim; i++ )
			{
				FArray* Array = (FArray*)PropElement(Addr,AP,i);
				for( INT j=0; j<Array->Num(); j++ )
					if( StructContains( Inner, (BYTE*)Array->GetData() + j*Inner->ElementSize, Widget ) )
						return 1;
			}
		}
	}
	return 0;
}

// The top-level widget element that contains Widget, e.g. the string list of a list item (TU 0x001ffd30).
BYTE* AMenuBase::FindTopLevelWidget( void* Widget )
{
	const FMenuNames& N = MenuNames();
	for( TFieldIterator<UStructProperty> It(GetClass()); It; ++It )
	{
		if( It->Category == N.MenuDefault )
			continue;
		for( INT i=0; i<It->ArrayDim; i++ )
		{
			BYTE* Element = PropElement( (BYTE*)this, *It, i );
			if( StructContains( *It, Element, Widget ) )
				return Element;
		}
	}
	return NULL;
}

// The first element of the widget property named PropertyName (TU 0x001ff4d0).
BYTE* AMenuBase::FindWidgetByName( FName PropertyName )
{
	for( TFieldIterator<UProperty> It(GetClass()); It; ++It )
	{
		if( It->GetFName() != PropertyName )
			continue;
		UStructProperty* SP = Cast<UStructProperty>(*It);
		if( SP && IsMenuClass( SP, MenuNames().MenuWidgetBase ) )
			return (BYTE*)this + SP->Offset;
		return NULL;
	}
	return NULL;
}

/*-----------------------------------------------------------------------------
	Callbacks: script functions found by name.
-----------------------------------------------------------------------------*/

// The explicit function name, else <StructName><Event> (TU 0x00207570).
UFunction* AMenuBase::ResolveHandler( FName Explicit, FName Event, FName StructName )
{
	if( Explicit != NAME_None )
	{
		UFunction* Function = FindFunction( Explicit );
		if( Function )
			return Function;
	}
	if( Event != NAME_None && StructName != NAME_None )
		return FindFunction( FName( *FString::Printf( TEXT("%s%s"), *StructName, *Event ), FNAME_Add ) );
	return NULL;
}

// Calls the handler with an int parameter; returns whether one was found (TU 0x00207680).
UBOOL AMenuBase::DispatchCallback( FName Explicit, FName Event, FName StructName, INT ContextID )
{
	UFunction* Function = ResolveHandler( Explicit, Event, StructName );
	if( !Function )
		return 0;
	ProcessEvent( Function, &ContextID );
	return 1;
}

// Calls the handler with a string parameter; returns whether one was found (TU 0x00208450).
UBOOL AMenuBase::DispatchCallback( FName Explicit, FName Event, FName StructName, const FString& Param )
{
	UFunction* Function = ResolveHandler( Explicit, Event, StructName );
	if( !Function )
		return 0;
	FString Parms = Param;
	ProcessEvent( Function, &Parms );
	return 1;
}

/*-----------------------------------------------------------------------------
	Sounds and the mouse.
-----------------------------------------------------------------------------*/

// Plays a menu sound to the menu owner's view target, in the interface slot (TU 0x0020ab50).
void AMenuBase::PlayMenuSound( USound* Sound, FLOAT Volume, FLOAT Pitch )
{
	guard(AMenuBase::PlayMenuSound);
	if( !Sound )
		return;
	UClient* Client = XLevel->Engine ? XLevel->Engine->Client : NULL;
	FLOAT Radius = Sound->GetRadius()==0.f ? 100.f : Sound->GetRadius();
	INT Id = GetIndex()*16 + SLOT_Interface*2;
	if( !Client )
		return;
	for( INT i=0; i<Client->Viewports.Num(); i++ )
	{
		APlayerController* PC = Client->Viewports(i)->Actor;
		if( Owner == PC && PC && PC->ViewTarget && PC->XLevel == XLevel )
			PC->CheckHearSound( PC->ViewTarget, Id, Sound, FVector(Volume,Radius,Pitch), Sound->GetRadius(), 0 );
	}
	unguard;
}

// Warps the owner's mouse with SETMOUSE (TU 0x00208560).
void AMenuBase::SetMouse( INT X, INT Y )
{
	APlayerController* PC = Cast<APlayerController>(Owner);
	if( PC && PC->Player )
	{
		FStringOutputDevice Ar;
		PC->Player->Exec( *FString::Printf( TEXT("SETMOUSE %d %d"), X, Y ), Ar );
		MouseX = X;
		MouseY = Y;
	}
}

/*-----------------------------------------------------------------------------
	AActor and UObject interface.
-----------------------------------------------------------------------------*/

// TU 0x001fef90
void AMenuBase::PostEditChange()
{
	guard(AMenuBase::PostEditChange);
	Super::PostEditChange();
	eventPostEditChange();
	unguard;
}

// Destroys the menus spawned for the class's MenuLayer widgets (TU 0x001ffe80).
void AMenuBase::PostScriptDestroyed()
{
	guard(AMenuBase::PostScriptDestroyed);
	for( TFieldIterator<UStructProperty> It(GetClass()); It; ++It )
	{
		if( !IsMenuClass( *It, MenuNames().MenuLayer ) )
			continue;
		for( INT i=0; i<It->ArrayDim; i++ )
		{
			FMenuLayer* Layer = (FMenuLayer*)PropElement( (BYTE*)this, *It, i );
			if( Layer->Layer )
			{
				XLevel->DestroyActor( Layer->Layer );
				Layer->Layer = NULL;
			}
		}
	}
	unguard;
}

// Marks the focused server of MenuMatchMakingAvailableMatches unreachable and refreshes the list (TU 0x002002a0).
// The Xbox also hands the index to its Xbox Live search results (TU 0x00013520), which this port does not have.
void AMenuBase::FixServerList( AMenuBase* Menu )
{
	guard(AMenuBase::FixServerList);
	const FMenuNames& N = MenuNames();
	INT Focused = 0;
	for( TFieldIterator<UProperty> It(Menu->GetClass()); It; ++It )
	{
		if( It->GetFName() != N.ServerListColumns )
			continue;
		// ServerListColumns[0].Items: the first item with focus.
		FMenuStringList* Column = (FMenuStringList*)((BYTE*)Menu + It->Offset);
		for( INT i=0; i<Column->Items.Num(); i++ )
			if( Column->Items(i).bHasFocus )
			{
				Focused = i;
				break;
			}
	}
	for( TFieldIterator<UArrayProperty> It(Menu->GetClass()); It; ++It )
	{
		if( It->GetFName() != N.Servers )
			continue;
		UStructProperty* Inner = Cast<UStructProperty>(It->Inner);
		if( !Inner )
			continue;
		for( INT i=0; i<It->ArrayDim; i++ )
		{
			FArray* Array = (FArray*)PropElement( (BYTE*)Menu, *It, i );
			for( INT j=0; j<Array->Num(); j++ )
				if( j == Focused )
					*(INT*)((BYTE*)Array->GetData() + j*Inner->ElementSize + 0x7c) = -1;	// ServerInfo.Ping
		}
	}
	UFunction* Function = Menu->FindFunction( N.RefreshServerList );
	if( Function )
		Menu->ProcessEvent( Function, NULL );
	unguard;
}

// The Title Update closes MenuConnectionFailed instead of running its script OnAButton when it was called from the
// match-making menus; the call's parameters are still evaluated. The rest is UObject::CallFunction (TU 0x00200580;
// the disc's AMenuBase inherits UObject::CallFunction).
void AMenuBase::CallFunction( FFrame& Stack, RESULT_DECL, UFunction* Function )
{
	guard(AMenuBase::CallFunction);
	const FMenuNames& N = MenuNames();
	UBOOL Skip = 0;
	if( GTitleUpdate && MenuNamed(this,N.MenuConnectionFailed) && Function->GetFName() == N.OnAButton && PreviousMenu )
	{
		if( MenuNamed(PreviousMenu,N.MenuMatchMakingMatchDetails) )
			Skip = 1;
		else if( MenuNamed(PreviousMenu,N.MenuMatchMakingAvailableMatches) )
		{
			if( AMenuBase* Prev = Cast<AMenuBase>(PreviousMenu) )
				FixServerList( Prev );
			Skip = 1;
		}
		if( Skip )
			CloseMenu();
	}
	if( !Skip || Function->iNative || (Function->FunctionFlags & FUNC_Native) )
	{
		Super::CallFunction( Stack, Result, Function );
		return;
	}
	// A skipped script function: evaluate its parameters as the call would, without running it.
	if( Function->PropertiesSize == 0 )
	{
		Stack.Code++;
		return;
	}
	BYTE* Frame = (BYTE*)appAlloca( Function->PropertiesSize );
	appMemzero( Frame, Function->PropertiesSize );
	struct { UProperty* Property; BYTE* PropAddr; } Outs[MAX_FUNC_PARMS], *Out = Outs;
	for( UProperty* Property=(UProperty*)Function->Children; *Stack.Code!=EX_EndFunctionParms; Property=(UProperty*)Property->Next )
	{
		GPropAddr = NULL;
		GPropObject = NULL;
		Stack.Step( Stack.Object, Frame + Property->Offset );
		if( (Property->PropertyFlags & CPF_OutParm) && GPropAddr )
		{
			Out->PropAddr = GPropAddr;
			Out->Property = Property;
			Out++;
			if( GPropObject )
				GPropObject->NetDirty( GProperty );
		}
	}
	Stack.Code++;
	if( *Stack.Code == EX_DebugInfo )
		Stack.Step( Stack.Object, NULL );
	while( --Out >= Outs )
		Out->Property->CopyCompleteValue( Out->PropAddr, Frame + Out->Property->Offset );
	for( UProperty* Destruct=Function->ConstructorLink; Destruct; Destruct=Destruct->ConstructorLinkNext )
		Destruct->DestroyValue( Frame + Destruct->Offset );
	unguard;
}

/*-----------------------------------------------------------------------------
	CenterArray and FitBorderBox.
-----------------------------------------------------------------------------*/

// The vertical position of the widget types CenterArray and FitBorderBox work on: the Y of Sprite and Text, the
// Blurred Y of the buttons (written to Focused too).
static FLOAT* ArrayWidgetY( FName StructName, BYTE* W, FLOAT** FocusedY )
{
	const FMenuNames& N = MenuNames();
	*FocusedY = NULL;
	if( StructName == N.MenuButtonEnum || StructName == N.MenuButtonText )
	{
		*FocusedY = &((FMenuButtonText*)W)->Focused.PosY;
		return &((FMenuButtonText*)W)->Blurred.PosY;
	}
	if( StructName == N.MenuButtonSprite )
	{
		*FocusedY = &((FMenuButtonSprite*)W)->Focused.PosY;
		return &((FMenuButtonSprite*)W)->Blurred.PosY;
	}
	if( StructName == N.MenuSprite )
		return &((FMenuSprite*)W)->PosY;
	if( StructName == N.MenuText )
		return &((FMenuText*)W)->PosY;
	return NULL;
}

// native simulated function CenterArray( out MenuWidgetBase First, float Spacing, optional float Center )
// Spaces the visible elements of a static widget array evenly around Center (TU 0x001fff80; per type 0x001feaf0,
// 0x001febe0, 0x001fecd0, 0x001fedc0, 0x001fee90).
void AMenuBase::execCenterArray( FFrame& Stack, RESULT_DECL )
{
	guard(AMenuBase::execCenterArray);
	P_GET_WIDGET_REF(FMenuWidgetBase,First);
	P_GET_FLOAT(Spacing);
	P_GET_FLOAT_OPTX(Center,0.5f);
	P_FINISH;
	UStructProperty* Prop = FindStructProperty( First );
	if( !Prop )
		return;
	FLOAT* FocusedY;
	if( !ArrayWidgetY( Prop->Struct->GetFName(), (BYTE*)First, &FocusedY ) )
	{
		debugf( NAME_Warning, TEXT("CenterArray: unsupported widget type %s"), Prop->Struct->GetName() );
		return;
	}
	FLOAT Visible = 0.f;
	for( INT i=0; i<Prop->ArrayDim; i++ )
		if( ((FMenuWidgetBase*)((BYTE*)First + i*Prop->ElementSize))->bHidden == 0 )
			Visible += 1.f;
	FLOAT k = 0.f;
	for( INT i=0; i<Prop->ArrayDim; i++ )
	{
		BYTE* W = (BYTE*)First + i*Prop->ElementSize;
		if( ((FMenuWidgetBase*)W)->bHidden != 0 )
			continue;
		FLOAT Y = (k - (Visible - 1.f)*0.5f) * Spacing + Center;
		*ArrayWidgetY( Prop->Struct->GetFName(), W, &FocusedY ) = Y;
		if( FocusedY )
			*FocusedY = Y;
		k += 1.f;
	}
	unguardexec;
}

// native simulated function FitBorderBox( out MenuSprite BorderBox, out MenuWidgetBase First, optional float ExtraSpacing )
// Fits a border sprite vertically around the visible elements of a static widget array (TU 0x00200110; per type
// 0x001ff0d0, 0x001ff190, 0x001ff250, 0x001ff310, 0x001ff3b0).
void AMenuBase::execFitBorderBox( FFrame& Stack, RESULT_DECL )
{
	guard(AMenuBase::execFitBorderBox);
	P_GET_WIDGET_REF(FMenuSprite,BorderBox);
	P_GET_WIDGET_REF(FMenuWidgetBase,First);
	P_GET_FLOAT_OPTX(ExtraSpacing,-1.f);
	P_FINISH;
	UStructProperty* Prop = FindStructProperty( First );
	if( !Prop )
		return;
	FLOAT* FocusedY;
	if( !ArrayWidgetY( Prop->Struct->GetFName(), (BYTE*)First, &FocusedY ) )
	{
		debugf( NAME_Warning, TEXT("FitBorderBox: unsupported widget type %s"), Prop->Struct->GetName() );
		return;
	}
	BYTE* FirstVisible = NULL;
	BYTE* LastVisible = NULL;
	for( INT i=0; i<Prop->ArrayDim; i++ )
	{
		BYTE* W = (BYTE*)First + i*Prop->ElementSize;
		if( ((FMenuWidgetBase*)W)->bHidden == 0 )
		{
			if( !FirstVisible )
				FirstVisible = W;
			LastVisible = W;
		}
	}
	if( !LastVisible )
	{
		BorderBox->bHidden = 1;
		return;
	}
	BorderBox->bHidden = 0;
	FLOAT FirstY = *ArrayWidgetY( Prop->Struct->GetFName(), FirstVisible, &FocusedY );
	FLOAT LastY = *ArrayWidgetY( Prop->Struct->GetFName(), LastVisible, &FocusedY );
	BorderBox->PosY = (FirstY + LastY) * 0.5f;
	FLOAT Span = LastY - FirstY;
	if( Span < 0.f )
		Span = -Span;
	BorderBox->ScaleY = ExtraSpacing + ExtraSpacing + Span;
	unguardexec;
}
