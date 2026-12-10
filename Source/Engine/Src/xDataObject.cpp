//=============================================================================
// UC1's save-game natives of GameInfo (Xbox save containers through the load-save manager).
//=============================================================================

#include "EnginePrivate.h"

// native final function Object SaveGameCreateObject(class objClass, string gameName)
void AGameInfo::execSaveGameCreateObject( FFrame& Stack, RESULT_DECL )
{
    guard(AGameInfo::execSaveGameCreateObject);
    P_GET_OBJECT(UClass,objClass);
    P_GET_STR(gameName);
    P_FINISH;
    UC1_NOT_PORTED( 0x001cb6b0, TEXT("AGameInfo::execSaveGameCreateObject") );
    *(UObject**)Result = NULL;
    unguardexec;
}

// native final function Manifest SaveGameGetManifest()
void AGameInfo::execSaveGameGetManifest( FFrame& Stack, RESULT_DECL )
{
    guard(AGameInfo::execSaveGameGetManifest);
    P_FINISH;
    UC1_NOT_PORTED( 0x001cb660, TEXT("AGameInfo::execSaveGameGetManifest") );
    *(UObject**)Result = NULL;
    unguardexec;
}

// native final function Object SaveGameLoadPackage(string saveGameName)
void AGameInfo::execSaveGameLoadPackage( FFrame& Stack, RESULT_DECL )
{
    guard(AGameInfo::execSaveGameLoadPackage);
    P_GET_STR(saveGameName);
    P_FINISH;
    UC1_NOT_PORTED( 0x001cb790, TEXT("AGameInfo::execSaveGameLoadPackage") );
    *(UObject**)Result = NULL;
    unguardexec;
}

// native final function bool SaveGameSavePackage(string saveGameName, bool bCreateNew, string teamSymbolName)
void AGameInfo::execSaveGameSavePackage( FFrame& Stack, RESULT_DECL )
{
    guard(AGameInfo::execSaveGameSavePackage);
    P_GET_STR(saveGameName);
    P_GET_UBOOL(bCreateNew);
    P_GET_STR(teamSymbolName);
    P_FINISH;
    UC1_NOT_PORTED( 0x001cb860, TEXT("AGameInfo::execSaveGameSavePackage") );
    *(DWORD*)Result = 0;
    unguardexec;
}

// native final function bool SaveGameUnloadPackage(string saveGameName)
void AGameInfo::execSaveGameUnloadPackage( FFrame& Stack, RESULT_DECL )
{
    guard(AGameInfo::execSaveGameUnloadPackage);
    P_GET_STR(saveGameName);
    P_FINISH;
    UC1_NOT_PORTED( 0x001cba20, TEXT("AGameInfo::execSaveGameUnloadPackage") );
    *(DWORD*)Result = 0;
    unguardexec;
}

// native final function bool SaveGameDeletePackage(string saveGameName, bool bNewGame)
void AGameInfo::execSaveGameDeletePackage( FFrame& Stack, RESULT_DECL )
{
    guard(AGameInfo::execSaveGameDeletePackage);
    P_GET_STR(saveGameName);
    P_GET_UBOOL(bNewGame);
    P_FINISH;
    UC1_NOT_PORTED( 0x001cbaf0, TEXT("AGameInfo::execSaveGameDeletePackage") );
    *(DWORD*)Result = 0;
    unguardexec;
}

// native final function bool SaveGameIsDirty(string saveGameName)
void AGameInfo::execSaveGameIsDirty( FFrame& Stack, RESULT_DECL )
{
    guard(AGameInfo::execSaveGameIsDirty);
    P_GET_STR(saveGameName);
    P_FINISH;
    UC1_NOT_PORTED( 0x001cbc30, TEXT("AGameInfo::execSaveGameIsDirty") );
    *(DWORD*)Result = 0;
    unguardexec;
}
