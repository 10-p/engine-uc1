/*=============================================================================
	AMasterServerClient.h: the C++ declarations inside class AMasterServerClient.
=============================================================================*/
	// AActor interface
	void Destroy();
	void PostScriptDestroyed();
	// MasterServerLink interface
	UBOOL Poll( INT WaitTime );
	// ServerQueryClient interface
	void Init();
