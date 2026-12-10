/*=============================================================================
	AMenuPrivate.h: names and helpers shared by the AMenuBase source files.
=============================================================================*/

#ifndef AMENUPRIVATE_H
#define AMENUPRIVATE_H

#include "XInterface.h"

// The names the menu natives compare struct, property and function names with.
struct FMenuNames
{
	// Widget struct names (UC1 registers them as hardcoded names 0x34b..0x35e).
	FName MenuWidgetBase, MenuSprite, MenuText, MenuDecoText, MenuActiveWidget, MenuButton, MenuButtonSprite,
		MenuButtonText, MenuButtonEnum, MenuCheckBox, MenuCheckBoxSprite, MenuCheckBoxText, MenuEditBox,
		MenuStringList, MenuDefault, MenuBindingBox, MenuLayer, MenuScrollBar, MenuActor, MenuScrollArea;
	// Callback events.
	FName OnFocus, OnBlur, OnSelect, OnDoubleClick, OnLeft, OnRight, OnUp, OnDown, OnToggle, OnScroll, OnAnim,
		ScrollHitTop, ScrollHitBottom, HandleInputBack, OnScrollTop, OnScrollPageUp, OnScrollLineUp,
		OnScrollLineDown, OnScrollPageDown, OnScrollBottom, OnScrollKey;
	// Property names.
	FName PosX, PosY, Blurred, Focused, SelectedBlurred, SelectedFocused, BackgroundBlurred, BackgroundFocused,
		BackgroundSelected, Platform, bLocked, bHidden, AnimationName;
	// Title Update fixes.
	FName OnAButton, MenuConnectionFailed, MenuMatchMakingMatchDetails, MenuMatchMakingAvailableMatches,
		MenuLivePasscode, MenuLiveAutoUpdate, MenuLiveSignIn, MenuSettingsInput, PingingServers, RefreshServerList,
		Servers, ServerListColumns, bg06;
	FMenuNames();
};
const FMenuNames& MenuNames();

// The address of element Index of a property inside the struct or object at Base.
inline BYTE* PropElement( BYTE* Base, UProperty* Prop, INT Index )
{
	return Base + Prop->Offset + Index * Prop->ElementSize;
}

// UC1 names a spawned actor after its class (TU 0x00077502), so the Title Update's checks of an instance name
// read the class name.
inline UBOOL MenuNamed( UObject* Object, FName Name )
{
	return Object && Object->GetClass()->GetFName() == Name;
}

// Iterates the fields of a struct from its root super struct down to the struct itself (TU 0x00204710, 0x00203df0).
template<class T> class TRootFirstFieldIterator
{
public:
	TRootFirstFieldIterator( UStruct* InLeaf )
	: Leaf( InLeaf ), Struct( InLeaf ), Field( NULL )
	{
		while( Struct && Struct->GetInheritanceSuper() )
			Struct = Struct->GetInheritanceSuper();
		Field = Struct ? Struct->Children : NULL;
		IterateToNext();
	}
	operator UBOOL() { return Field != NULL; }
	void operator++() { Field = Field->Next; IterateToNext(); }
	T* operator*() { return (T*)Field; }
	T* operator->() { return (T*)Field; }
protected:
	void IterateToNext()
	{
		while( Struct )
		{
			for( ; Field; Field = Field->Next )
				if( Field->IsA(T::StaticClass()) )
					return;
			UStruct* Child = NULL;
			if( Struct != Leaf )
			{
				Child = Leaf;
				while( Child->GetInheritanceSuper() != Struct )
					Child = Child->GetInheritanceSuper();
			}
			Struct = Child;
			Field = Struct ? Struct->Children : NULL;
		}
	}
	UStruct* Leaf;
	UStruct* Struct;
	UField* Field;
};

// Transition directions, input sources and help-text states.
enum { MENU_TD_None=0, MENU_TD_Out=1, MENU_TD_In=2 };
enum { MENU_IS_None=0, MENU_IS_Mouse=1, MENU_IS_Keyboard=2, MENU_IS_Controller=3 };
enum { MENU_NAV_Left=0, MENU_NAV_Right=1, MENU_NAV_Up=2, MENU_NAV_Down=3 };

// The Xbox build answers IsConsole() with 1 (TU 0x001d6480): menus hide PC widgets, open the virtual keyboard for
// edit boxes and draw no mouse cursor.
inline UBOOL MenuIsConsole() { return 1; }

XINTERFACE_API void MenuCalcPivot( BYTE DrawPivot, FLOAT& X, FLOAT& Y, FLOAT XL, FLOAT YL );

#endif
