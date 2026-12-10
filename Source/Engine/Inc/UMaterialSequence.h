/*=============================================================================
	UMaterialSequence.h: the C++ declarations inside class UMaterialSequence.
=============================================================================*/
	virtual void PostEditChange();
	virtual UBOOL CheckCircularReferences( TArray<class UMaterial*>& History );
	virtual void PreSetMaterial(FLOAT TimeSeconds);
	virtual void Serialize(FArchive& Ar);
