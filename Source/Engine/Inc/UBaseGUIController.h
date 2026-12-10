/*=============================================================================
	UBaseGUIController.h: the C++ declarations inside class UBaseGUIController.
=============================================================================*/
    NO_DEFAULT_CONSTRUCTOR(UBaseGUIController)

	// The viewport changed size, or lost its input state: a GUI that keeps either resets it here.
	virtual void ResolutionChanged(int ResX, int ResY) {}
	virtual void ResetInput() {}
	// A page waits for a raw key press (a key binding): a game pad's own keys go to it, not the menu.
	virtual UBOOL RequiresRawJoystick() { return 0; }
