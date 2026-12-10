/*=============================================================================
	AServerQueryClient.h: the C++ declarations inside class AServerQueryClient.
=============================================================================*/
	// AActor interface
	void Destroy();
	void PostScriptDestroyed();
	// MasterServerLink interface
	UBOOL Poll( INT WaitTime );
	// ServerQueryClient interface
	void Init();
