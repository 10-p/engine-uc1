/*=============================================================================
	UnPaste.cpp: pasted text, typed into the text field that has the keyboard (UnPaste.h).
=============================================================================*/

#include "EnginePrivate.h"
#include "UnPaste.h"

ENGINE_API FMenuPasteFunc GMenuPaste = NULL;

//
// Whether the console's line takes typed characters: Console.uc's Typing state (bTyping) or the console window of
// ExtendedConsole (state ConsoleVisible, which leaves bTyping alone). Its KeyType then takes them before a menu's.
//
ENGINE_API UBOOL ConsoleTyping( UConsole* Console )
{
	if( !Console )
		return 0;
	if( Console->bTyping )
		return 1;
	static FName NAME_ConsoleVisible( TEXT("ConsoleVisible"), FNAME_Keep );
	FStateFrame* State = Console->GetStateFrame();
	return State && State->StateNode && State->StateNode->GetFName() == NAME_ConsoleVisible;
}

ENGINE_API EPasteTarget PasteTarget( UViewport* Viewport )
{
	guard(PasteTarget);
	if( !Viewport )
		return PASTE_None;
	if( ConsoleTyping( Cast<UConsole>( Viewport->Console ) ) )
		return PASTE_Console;
	return GMenuPaste && GMenuPaste( Viewport, NULL ) ? PASTE_Menu : PASTE_None;
	unguard;
}

ENGINE_API EPasteTarget PasteText( UViewport* Viewport, const TCHAR* Text )
{
	guard(PasteText);
	EPasteTarget Target = PasteTarget( Viewport );
	if( Target == PASTE_Console )
	{
		// Each character as SDL2Drv delivers a typed one: the console's KeyType appends it to its line.
		UEngine* Engine = Viewport->GetOuterUClient()->Engine;
		for( const TCHAR* P = Text; *P; P++ )
			Engine->Key( Viewport, (EInputKey)(BYTE)*P, *P );
	}
	else if( Target == PASTE_Menu )
		GMenuPaste( Viewport, Text );
	return Target;
	unguard;
}

/*-----------------------------------------------------------------------------
	The End.
-----------------------------------------------------------------------------*/
