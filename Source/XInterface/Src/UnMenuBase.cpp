/*=============================================================================
	UnMenuBase.cpp: the natives of UC1's menu system (AMenuBase and its classes) and PreCacheGame.
	Each logs UC1_NOT_PORTED with its Title Update address until the menu code is ported.
=============================================================================*/

#include "XInterface.h"

IMPLEMENT_CLASS(AMenuBase);
IMPLEMENT_CLASS(AMenuTemplate);
IMPLEMENT_CLASS(AMenuTemplateTitled);
IMPLEMENT_CLASS(AMenuTemplateTitledA);
IMPLEMENT_CLASS(AMenuTemplateTitledB);
IMPLEMENT_CLASS(AMenuTemplateTitledBA);
IMPLEMENT_CLASS(AMenuTemplateTitledBX);
IMPLEMENT_CLASS(AMenuTemplateTitledBXA);
IMPLEMENT_CLASS(AMenuVirtualKeyboard);
IMPLEMENT_CLASS(APreCacheGame);

// A menu native that takes no parameters.
#define MENU_NATIVE_0(Name,TUAddress) \
	void AMenuBase::exec##Name( FFrame& Stack, RESULT_DECL ) \
	{ \
		guard(AMenuBase::exec##Name); \
		P_FINISH; \
		UC1_NOT_PORTED( TUAddress, TEXT("AMenuBase::exec") TEXT(#Name) ); \
		unguardexec; \
	}

// A menu native whose one parameter is a widget struct (read in place, never copied).
#define MENU_NATIVE_WIDGET(Name,Type,TUAddress) \
	void AMenuBase::exec##Name( FFrame& Stack, RESULT_DECL ) \
	{ \
		guard(AMenuBase::exec##Name); \
		P_GET_WIDGET_REF(Type,Widget); \
		P_FINISH; \
		UC1_NOT_PORTED( TUAddress, TEXT("AMenuBase::exec") TEXT(#Name) ); \
		unguardexec; \
	}

// A menu native returning bool that takes no parameters: reports not handled.
#define MENU_NATIVE_BOOL_0(Name,TUAddress) \
	void AMenuBase::exec##Name( FFrame& Stack, RESULT_DECL ) \
	{ \
		guard(AMenuBase::exec##Name); \
		P_FINISH; \
		UC1_NOT_PORTED( TUAddress, TEXT("AMenuBase::exec") TEXT(#Name) ); \
		*(DWORD*)Result = 0; \
		unguardexec; \
	}

// A menu native returning bool that takes an input key: reports not handled.
#define MENU_NATIVE_BOOL_KEY(Name,TUAddress) \
	void AMenuBase::exec##Name( FFrame& Stack, RESULT_DECL ) \
	{ \
		guard(AMenuBase::exec##Name); \
		P_GET_BYTE(Key); \
		P_FINISH; \
		UC1_NOT_PORTED( TUAddress, TEXT("AMenuBase::exec") TEXT(#Name) ); \
		*(DWORD*)Result = 0; \
		unguardexec; \
	}

// A menu travel event: (Menu, optional String Args).
#define MENU_NATIVE_TRAVEL(Name,TUAddress) \
	void AMenuBase::exec##Name( FFrame& Stack, RESULT_DECL ) \
	{ \
		guard(AMenuBase::exec##Name); \
		P_GET_OBJECT(AMenu,InMenu); \
		P_GET_STR_OPTX(Args,TEXT("")); \
		P_FINISH; \
		UC1_NOT_PORTED( TUAddress, TEXT("AMenuBase::exec") TEXT(#Name) ); \
		unguardexec; \
	}

// native simulated event DrawMenu( Canvas C, bool HasFocus )
void AMenuBase::execDrawMenu( FFrame& Stack, RESULT_DECL )
{
	guard(AMenuBase::execDrawMenu);
	P_GET_OBJECT(UCanvas,C);
	P_GET_UBOOL(HasFocus);
	P_FINISH;
	UC1_NOT_PORTED( 0x00206ae0, TEXT("AMenuBase::execDrawMenu") );
	unguardexec;
}

MENU_NATIVE_0( HandleInputLeft, 0x00208f60 )
MENU_NATIVE_0( HandleInputRight, 0x00209060 )
MENU_NATIVE_0( HandleInputUp, 0x00209160 )
MENU_NATIVE_0( HandleInputDown, 0x00209380 )
MENU_NATIVE_0( HandleInputSelect, 0x00209a80 )
MENU_NATIVE_0( HandleInputStart, 0x00209a80 )
MENU_NATIVE_0( HandleInputBack, 0x00206f50 )
MENU_NATIVE_BOOL_KEY( HandleInputKey, 0x002087c0 )
MENU_NATIVE_BOOL_KEY( HandleInputKeyRaw, 0x00209d10 )
MENU_NATIVE_0( HandleInputMouseDown, 0x00209ee0 )
MENU_NATIVE_0( HandleInputMouseUp, 0x0020a010 )
// TU 0x00208360: empty on the Xbox.
void AMenuBase::execHandleInputMouseMove( FFrame& Stack, RESULT_DECL )
{
	P_FINISH;
}
MENU_NATIVE_BOOL_0( HandleInputWheelUp, 0x0020a0a0 )
MENU_NATIVE_BOOL_0( HandleInputWheelDown, 0x0020a1a0 )
MENU_NATIVE_0( FocusOnNothing, 0x0020a2a0 )
MENU_NATIVE_WIDGET( FocusOnWidget, FMenuActiveWidget, 0x002096c0 )
MENU_NATIVE_WIDGET( SelectWidget, FMenuActiveWidget, 0x0020a2e0 )
MENU_NATIVE_WIDGET( DeSelectCheckbox, FMenuCheckBox, 0x00208390 )
MENU_NATIVE_WIDGET( SetDefaultFocusWidget, FMenuActiveWidget, 0x0020a360 )
MENU_NATIVE_WIDGET( LayoutMenuStringList, FMenuStringList, 0x00206390 )
MENU_NATIVE_WIDGET( LayoutMenuDecoText, FMenuDecoText, 0x002037a0 )
MENU_NATIVE_WIDGET( LayoutMenuScrollBar, FMenuScrollBar, 0x00203bf0 )
MENU_NATIVE_TRAVEL( OverlayMenu, 0x0020b230 )
MENU_NATIVE_TRAVEL( GotoMenu, 0x0020b300 )
MENU_NATIVE_TRAVEL( CallMenu, 0x0020b3d0 )
MENU_NATIVE_0( CloseMenu, 0x0020ade0 )

// native simulated function LayoutMenuScrollBarEx( MenuScrollBar MenuScrollBar, MenuActiveWidget PageUpArea, MenuActiveWidget PageDownArea )
void AMenuBase::execLayoutMenuScrollBarEx( FFrame& Stack, RESULT_DECL )
{
	guard(AMenuBase::execLayoutMenuScrollBarEx);
	P_GET_WIDGET_REF(FMenuScrollBar,ScrollBar);
	P_GET_WIDGET_REF(FMenuActiveWidget,PageUpArea);
	P_GET_WIDGET_REF(FMenuActiveWidget,PageDownArea);
	P_FINISH;
	UC1_NOT_PORTED( 0x00203cf0, TEXT("AMenuBase::execLayoutMenuScrollBarEx") );
	unguardexec;
}

// native simulated function int GetWrappedTextHeight( Canvas C, MenuText MenuText )
void AMenuBase::execGetWrappedTextHeight( FFrame& Stack, RESULT_DECL )
{
	guard(AMenuBase::execGetWrappedTextHeight);
	P_GET_OBJECT(UCanvas,C);
	P_GET_WIDGET_REF(FMenuText,MenuText);
	P_FINISH;
	UC1_NOT_PORTED( 0x00204770, TEXT("AMenuBase::execGetWrappedTextHeight") );
	*(INT*)Result = 0;
	unguardexec;
}

// native simulated function CenterArray( out MenuWidgetBase First, float Spacing, optional float Center )
void AMenuBase::execCenterArray( FFrame& Stack, RESULT_DECL )
{
	guard(AMenuBase::execCenterArray);
	P_GET_WIDGET_REF(FMenuWidgetBase,First);
	P_GET_FLOAT(Spacing);
	P_GET_FLOAT_OPTX(Center,0.f);
	P_FINISH;
	UC1_NOT_PORTED( 0x001fff80, TEXT("AMenuBase::execCenterArray") );
	unguardexec;
}

// native simulated function FitBorderBox( out MenuSprite BorderBox, out MenuWidgetBase First, optional float ExtraSpacing )
void AMenuBase::execFitBorderBox( FFrame& Stack, RESULT_DECL )
{
	guard(AMenuBase::execFitBorderBox);
	P_GET_WIDGET_REF(FMenuSprite,BorderBox);
	P_GET_WIDGET_REF(FMenuWidgetBase,First);
	P_GET_FLOAT_OPTX(ExtraSpacing,0.f);
	P_FINISH;
	UC1_NOT_PORTED( 0x00200110, TEXT("AMenuBase::execFitBorderBox") );
	unguardexec;
}

// native function UpdateEditBox(): copies the keyboard's text to the edit box it was opened for.
void AMenuVirtualKeyboard::execUpdateEditBox( FFrame& Stack, RESULT_DECL )
{
	guard(AMenuVirtualKeyboard::execUpdateEditBox);
	P_FINISH;
	UC1_NOT_PORTED( 0x0020b630, TEXT("AMenuVirtualKeyboard::execUpdateEditBox") );
	unguardexec;
}

// native function CachePackageList(): loads every package of PackageList and keeps its objects in Cache
// (TU 0x0020c3a0).
void APreCacheGame::execCachePackageList( FFrame& Stack, RESULT_DECL )
{
	guard(APreCacheGame::execCachePackageList);
	P_FINISH;
	for( INT i=0; i<PackageList.Num(); i++ )
	{
		UObject* Pkg = UObject::LoadPackage( NULL, *PackageList(i), LOAD_NoWarn );
		if( !Cast<UPackage>(Pkg) )
			continue;
		for( FObjectIterator It; It; ++It )
			if( It->IsIn(Pkg) )
				Cache.AddItem( *It );
	}
	unguardexec;
}
