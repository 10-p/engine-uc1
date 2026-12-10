/*=============================================================================
	APreCacheGame.cpp: the native of PreCacheGame, the game type that loads packages ahead of a level.
=============================================================================*/

#include "XInterface.h"

IMPLEMENT_CLASS(APreCacheGame);

// native function CachePackageList(): loads every package of PackageList and keeps its objects in Cache
// (TU 0x0020c3a0).
void APreCacheGame::execCachePackageList( FFrame& Stack, RESULT_DECL )
{
	guard(APreCacheGame::execCachePackageList);
	P_FINISH;
	for( INT i=0; i<PackageList.Num(); i++ )
	{
		UObject* Pkg = UObject::LoadPackage( NULL, *PackageList(i), LOAD_NoWarn );
		if( !Cast<UPackage>(Pkg) )
			continue;
		for( FObjectIterator It; It; ++It )
			if( It->IsIn(Pkg) )
				Cache.AddItem( *It );
	}
	unguardexec;
}
