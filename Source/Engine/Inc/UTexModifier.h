/*=============================================================================
	UTexModifier.h: the C++ declarations inside class UTexModifier.
=============================================================================*/
	// UTexModifier interface
	virtual FMatrix* GetMatrix(FLOAT TimeSeconds) { return NULL; }

	// Material interface.
	virtual INT MaterialUSize();
	virtual INT MaterialVSize();
	virtual BYTE RequiredUVStreams();
	virtual UBOOL RequiresNormal();
	virtual UBOOL GetValidated();
	virtual void SetValidated( UBOOL InValidated );
