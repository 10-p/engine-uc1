/*=============================================================================
	UnComponents.h: Forward declarations of object components of actors
	Copyright 2001 Epic Games, Inc. All Rights Reserved.

	Revision history:
		* Created by Steven Polge
=============================================================================*/

#if SUPPORTS_PRAGMA_PACK
#pragma pack(push,4)
#endif

class ENGINE_API APlayerController;

enum ETestMoveResult
{
	TESTMOVE_Stopped = 0,
	TESTMOVE_Moved = 1,
	TESTMOVE_Fell = 2,
	TESTMOVE_HitGoal = 5,
};

#if SUPPORTS_PRAGMA_PACK
#pragma pack(pop)
#endif
