/*=============================================================================
	AUdpLink.h: the C++ declarations inside class AUdpLink.
=============================================================================*/
	AUdpLink();
	void PostScriptDestroyed();
	UBOOL Tick( FLOAT DeltaTime, enum ELevelTick TickType );	
	FSocketData GetSocketData();
