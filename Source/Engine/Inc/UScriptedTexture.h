/*=============================================================================
	UScriptedTexture.h: the C++ declarations inside class UScriptedTexture.
=============================================================================*/
	void Render(FRenderInterface* RI);

	virtual UBitmapMaterial* Get(FTime Time,UViewport* Viewport);
	virtual FBaseTexture* GetRenderInterface();
	virtual void Destroy();
	virtual void PostEditChange();
