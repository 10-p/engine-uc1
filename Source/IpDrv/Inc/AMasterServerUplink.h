/*=============================================================================
	AMasterServerUplink.h: the C++ declarations inside class AMasterServerUplink.
=============================================================================*/
	// AActor interface
	void Destroy();
	void PostScriptDestroyed();
	// AServerQueryLink interface
	UBOOL Poll( INT WaitTime );
