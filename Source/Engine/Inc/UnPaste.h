/*=============================================================================
	UnPaste.h: pasted text, typed into the text field that has the keyboard.

	The client hands over the text of a paste (SDL2Drv: Ctrl+V or Shift+Insert with the system clipboard; on
	the web the page's paste event). It goes only to a text field, as typed characters go there: the console's
	line while the console takes typing, else the text field of the menu on screen (XInterface's part,
	GMenuPaste: a menu's edit box, or the on-screen keyboard's keys). With neither, nothing is typed.
	The Xbox has no clipboard: this is the PC and web port's own, and the pad's path does not pass here.
=============================================================================*/

// The most characters one paste types: more than any text field of the game holds, and a bound on the work a
// clipboard of any size can cause.
#define PASTE_MAX_CHARACTERS 1024

// Where a paste goes.
enum EPasteTarget
{
	PASTE_None		= 0,	// no text field takes typing
	PASTE_Console	= 1,	// the console's line (Console.uc state Typing, ExtendedConsole.uc state ConsoleVisible)
	PASTE_Menu		= 2,	// the text field of the menu on screen
};

// XInterface: whether the menu on Viewport's screen has a text field that takes typing; with Text, types it there.
// NULL until XInterface is loaded.
typedef UBOOL (*FMenuPasteFunc)( UViewport* Viewport, const TCHAR* Text );
ENGINE_API extern FMenuPasteFunc GMenuPaste;

// Whether the console's line takes typed characters (Console.uc's state Typing, ExtendedConsole's ConsoleVisible).
ENGINE_API UBOOL ConsoleTyping( UConsole* Console );
// Where a paste on Viewport would go now.
ENGINE_API EPasteTarget PasteTarget( UViewport* Viewport );
// Types Text there (characters the keyboard types: the client converts) and says where it went.
ENGINE_API EPasteTarget PasteText( UViewport* Viewport, const TCHAR* Text );

/*-----------------------------------------------------------------------------
	The End.
-----------------------------------------------------------------------------*/
