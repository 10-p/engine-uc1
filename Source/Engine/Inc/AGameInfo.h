/*=============================================================================
	AGameInfo.h: Class functions residing in the AGameInfo class.
=============================================================================*/

	NO_DEFAULT_CONSTRUCTOR(AGameInfo)

	// The Title Update intercepts some script calls of a game (TU 0x0017dd10).
	virtual void CallFunction( FFrame& Stack, RESULT_DECL, UFunction* Function );
