/*=============================================================================
	AMenuTravel.cpp: menu travel. The natives link the menus and start their fades; the script Console switches
	its current menu, calls MenuClosed and destroys menus that have faded out.
=============================================================================*/

#include "AMenuPrivate.h"

// A new menu fades in, takes over the mouse position from a mouse user or defers its focus, then runs Init (shared
// by TU 0x0020ae10, 0x0020af20 and 0x0020b120).
void AMenuBase::PrepareNewMenu( AMenu* NewMenu, const FString& InArgs )
{
	AMenuBase* New = Cast<AMenuBase>(NewMenu);
	if( !New )
		return;
	if( LastInputSource == MENU_IS_Mouse )
	{
		New->bDeferAutoFocus = 0;
		New->MouseX = MouseX;
		New->MouseY = MouseY;
	}
	else
	{
		New->bDeferAutoFocus = 1;
		New->bDeferAutoFocusMouseMove = 1;
		New->MouseX = 0.f;
		New->MouseY = 0.f;
	}
	New->CrossFadeDir = MENU_TD_In;
	New->CrossFadeLevel = 0.f;
	New->eventInit( InArgs );
}

// Opens a menu over this one, which dims (TU 0x0020ae10).
void AMenuBase::OverlayMenu( AMenu* NewMenu, const FString& InArgs )
{
	guard(AMenuBase::OverlayMenu);
	if( !NewMenu )
		return;
	NewMenu->UnderlayMenu = this;
	TravelMenu = NewMenu;
	ModulateDir = MENU_TD_Out;
	PrepareNewMenu( NewMenu, InArgs );
	MouseRepeatDelayCurrent = 0.f;
	PlayMenuSound( SoundTweenIn );
	unguard;
}

// Replaces this menu; the new one returns to this one's previous menu (TU 0x0020af20). A MenuLiveSignIn reached from
// MenuLivePasscode during an automatic update is ignored; the Title Update also closes MenuConnectionFailed instead
// of leaving it when it was called from another menu (disc 0x00208140 has no such case).
void AMenuBase::GotoMenu( AMenu* NewMenu, const FString& InArgs )
{
	guard(AMenuBase::GotoMenu);
	if( !NewMenu )
		return;
	const FMenuNames& N = MenuNames();
	if( TravelMenu )
	{
		if( MenuNamed( this, N.MenuLivePasscode ) )
		{
			if( MenuNamed( TravelMenu, N.MenuLiveAutoUpdate ) && MenuNamed( NewMenu, N.MenuLiveSignIn ) )
				return;
		}
		else if( GTitleUpdate && MenuNamed( this, N.MenuConnectionFailed ) && PreviousMenu )
		{
			XLevel->DestroyActor( NewMenu );
			CloseMenu();
			return;
		}
	}
	TravelMenu = NewMenu;
	NewMenu->PreviousMenu = PreviousMenu;
	PrepareNewMenu( NewMenu, InArgs );
	CrossFadeDir = MENU_TD_Out;
	MouseRepeatDelayCurrent = 0.f;
	PlayMenuSound( SoundTweenIn );
	unguard;
}

// Opens a menu that returns to this one when it closes (TU 0x0020b120).
void AMenuBase::CallMenu( AMenu* NewMenu, const FString& InArgs )
{
	guard(AMenuBase::CallMenu);
	if( !NewMenu )
		return;
	TravelMenu = NewMenu;
	NewMenu->PreviousMenu = this;
	PrepareNewMenu( NewMenu, InArgs );
	CrossFadeDir = MENU_TD_Out;
	MouseRepeatDelayCurrent = 0.f;
	PlayMenuSound( SoundTweenIn );
	unguard;
}

// Closes this menu: an underlay brightens again, else the previous menu fades back in (TU 0x0020ac70).
void AMenuBase::CloseMenu()
{
	guard(AMenuBase::CloseMenu);
	TravelMenu = NULL;
	CrossFadeDir = MENU_TD_Out;
	if( AMenuBase* Underlay = Cast<AMenuBase>(UnderlayMenu) )
	{
		Underlay->ModulateDir = MENU_TD_In;
		if( LastInputSource == MENU_IS_Mouse )
		{
			Underlay->bDeferAutoFocus = 0;
			Underlay->MouseX = MouseX;
			Underlay->MouseY = MouseY;
		}
		else
		{
			Underlay->bDeferAutoFocus = 1;
			Underlay->bDeferAutoFocusMouseMove = 0;
		}
	}
	else if( AMenuBase* Previous = Cast<AMenuBase>(PreviousMenu) )
	{
		Previous->CrossFadeDir = MENU_TD_In;
		if( LastInputSource == MENU_IS_Mouse )
		{
			Previous->bDeferAutoFocus = 0;
			Previous->MouseX = MouseX;
			Previous->MouseY = MouseY;
		}
		else
		{
			Previous->bDeferAutoFocus = 1;
			Previous->bDeferAutoFocusMouseMove = 1;
		}
	}
	MouseRepeatDelayCurrent = 0.f;
	PlayMenuSound( SoundTweenOut );
	unguard;
}

// native simulated event OverlayMenu( Menu InOverlayMenu, optional String Args ) (TU 0x0020b230)
void AMenuBase::execOverlayMenu( FFrame& Stack, RESULT_DECL )
{
	guard(AMenuBase::execOverlayMenu);
	P_GET_OBJECT(AMenu,InMenu);
	P_GET_STR_OPTX(InArgs,TEXT(""));
	P_FINISH;
	OverlayMenu( InMenu, InArgs );
	unguardexec;
}

// native simulated event GotoMenu( Menu InTravelMenu, optional String Args ) (TU 0x0020b300)
void AMenuBase::execGotoMenu( FFrame& Stack, RESULT_DECL )
{
	guard(AMenuBase::execGotoMenu);
	P_GET_OBJECT(AMenu,InMenu);
	P_GET_STR_OPTX(InArgs,TEXT(""));
	P_FINISH;
	GotoMenu( InMenu, InArgs );
	unguardexec;
}

// native simulated event CallMenu( Menu InTravelMenu, optional String Args ) (TU 0x0020b3d0)
void AMenuBase::execCallMenu( FFrame& Stack, RESULT_DECL )
{
	guard(AMenuBase::execCallMenu);
	P_GET_OBJECT(AMenu,InMenu);
	P_GET_STR_OPTX(InArgs,TEXT(""));
	P_FINISH;
	CallMenu( InMenu, InArgs );
	unguardexec;
}

// native simulated event CloseMenu() (TU 0x0020ade0)
void AMenuBase::execCloseMenu( FFrame& Stack, RESULT_DECL )
{
	guard(AMenuBase::execCloseMenu);
	P_FINISH;
	CloseMenu();
	unguardexec;
}
