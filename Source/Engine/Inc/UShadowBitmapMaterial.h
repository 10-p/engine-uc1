/*=============================================================================
	UShadowBitmapMaterial.h: the C++ declarations inside class UShadowBitmapMaterial.
=============================================================================*/
	virtual void Destroy();

	virtual FBaseTexture* GetRenderInterface();
	virtual UBitmapMaterial* Get(FTime Time,UViewport* Viewport);
