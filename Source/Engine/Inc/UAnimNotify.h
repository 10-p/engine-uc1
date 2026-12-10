/*=============================================================================
	UAnimNotify.h: the C++ declarations inside class UAnimNotify.
=============================================================================*/
	// AnimNotify interface.
	virtual void Notify( UMeshInstance *Instance, AActor *Owner ) {};
	// UObject interface.
	virtual void PostEditChange();
