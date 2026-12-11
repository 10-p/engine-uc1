/*=============================================================================
	AMenuVirtualKeyboard.cpp: the native of the on-screen keyboard that edits a MenuEditBox. Selecting an edit box
	spawns the keyboard and hands it the box (AMenuBase::EditBoxSelect).
=============================================================================*/

#include "AMenuPrivate.h"
#include "UnPaste.h"

// native function UpdateEditBox(): copies the keyboard's text to the edit box it was opened for (TU 0x0020b630).
void AMenuVirtualKeyboard::execUpdateEditBox( FFrame& Stack, RESULT_DECL )
{
	guard(AMenuVirtualKeyboard::execUpdateEditBox);
	P_FINISH;
	FMenuEditBox* EditBox = (FMenuEditBox*)pEditBox;
	if( EditBox )
	{
		EditBox->Blurred.Text = InputText.Text;
		EditBox->Focused.Text = InputText.Text;
	}
	unguardexec;
}

/*-----------------------------------------------------------------------------
	Paste (PC and web only: the Xbox has no clipboard; Engine/Inc/UnPaste.h).
-----------------------------------------------------------------------------*/

//
// The on-screen key that types C: a shown, enabled key whose label is that one character (Init gave the labels in
// capitals, so a letter's key types it in either case), or for a space the key that runs OnSpace. -1: none.
//
static INT VirtualKeyFor( AMenuVirtualKeyboard* K, TCHAR C )
{
	static FName NAME_OnSpace( TEXT("OnSpace"), FNAME_Keep );
	static FName NAME_Buttons( TEXT("Buttons"), FNAME_Keep );
	TCHAR Upper = (C >= 'a' && C <= 'z') ? C - ('a' - 'A') : C;
	for( INT i=0; i<ARRAY_COUNT(K->Buttons); i++ )
	{
		FMenuButtonText& B = K->Buttons[i];
		if( B.bHidden || B.bDisabled )
			continue;
		if( C == ' ' )
		{
			UFunction* F = K->ResolveHandler( B.OnSelect, MenuNames().OnSelect, NAME_Buttons );
			if( F && F->GetFName() == NAME_OnSpace )
				return i;
			continue;
		}
		const FString& Label = K->KeyboardLayout[i].Label;
		if( Label.Len() == 1 && (*Label)[0] == Upper )
			return i;
	}
	return -1;
}

//
// A paste into this menu. The on-screen keyboard types each character by selecting its key, as A on the key does,
// so the keyboard's own rules hold: its MaxLength, no digits or no space where the field forbids them (their keys
// are hidden), no leading or doubled space (OnSpace). A character without a key is left out; a full field ends the
// paste. Another menu types into its edit box as the keyboard's typed characters do (EditBoxChar: MaxLength,
// bNoSpaces, FilterMode).
//
UBOOL AMenuBase::PasteText( const TCHAR* Text )
{
	guard(AMenuBase::PasteText);
	if( !bAcceptInput )
		return 0;
	AMenuVirtualKeyboard* Keyboard = Cast<AMenuVirtualKeyboard>( this );
	if( Keyboard )
	{
		for( const TCHAR* P = Text; P && *P; P++ )
		{
			if( Keyboard->MaxLength > 0 && Keyboard->InputText.Text.Len() >= Keyboard->MaxLength )
				break;
			INT i = VirtualKeyFor( Keyboard, *P );
			if( i >= 0 )
				Select( &Keyboard->Buttons[i], NULL );
		}
		return 1;
	}
	FMenuEditBox* Box = TypingEditBox();
	for( const TCHAR* P = Text; Box && P && *P; P++ )
	{
		if( Box->MaxLength != 0 && Box->Blurred.Text.Len() >= Box->MaxLength )
			break;
		EditBoxChar( Box, (BYTE)*P );
	}
	return Box != NULL;
	unguard;
}

//
// Engine's GMenuPaste: the menu Viewport's console shows.
//
static UBOOL MenuPaste( UViewport* Viewport, const TCHAR* Text )
{
	guard(MenuPaste);
	UConsole* Console = Viewport ? Cast<UConsole>( Viewport->Console ) : NULL;
	AMenuBase* Menu = Console ? Cast<AMenuBase>( Console->CurMenu ) : NULL;
	return Menu && !Menu->bDeleteMe && Menu->PasteText( Text );
	unguard;
}

// UnPaste.h's hook, set when this module loads.
static struct FMenuPasteHook { FMenuPasteHook() { GMenuPaste = MenuPaste; } } GMenuPasteHook;
