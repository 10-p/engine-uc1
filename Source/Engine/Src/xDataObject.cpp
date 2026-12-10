//=============================================================================
// UC1's save-game natives of GameInfo, on the load-save manager (UnLoadSaveManager.cpp).
//=============================================================================

#include "EnginePrivate.h"

// TU 0x001cb6b0
// native final function Object SaveGameCreateObject(class objClass, string gameName)
void AGameInfo::execSaveGameCreateObject( FFrame& Stack, RESULT_DECL )
{
    guard(AGameInfo::execSaveGameCreateObject);
    P_GET_OBJECT(UClass,objClass);
    P_GET_STR(gameName);
    P_FINISH;
    *(UObject**)Result = GLoadSaveManager ? GLoadSaveManager->CreateSaveObject( objClass, gameName ) : NULL;
    unguardexec;
}

// TU 0x001cb660
// native final function Manifest SaveGameGetManifest()
void AGameInfo::execSaveGameGetManifest( FFrame& Stack, RESULT_DECL )
{
    guard(AGameInfo::execSaveGameGetManifest);
    P_FINISH;
    *(UObject**)Result = GLoadSaveManager ? GLoadSaveManager->GetManifest() : NULL;
    unguardexec;
}

// TU 0x001cb790
// native final function Object SaveGameLoadPackage(string saveGameName)
void AGameInfo::execSaveGameLoadPackage( FFrame& Stack, RESULT_DECL )
{
    guard(AGameInfo::execSaveGameLoadPackage);
    P_GET_STR(saveGameName);
    P_FINISH;
    *(UObject**)Result = NULL;
    if( GLoadSaveManager )
    {
        GLoadSaveManager->GetManifest();
        *(UObject**)Result = GLoadSaveManager->LoadSavePackage( saveGameName );
    }
    unguardexec;
}

// TU 0x001cb860: a new game is the entry #TEMP#, which the save renames. A saved game's entry is then refreshed,
// which unloads it.
// native final function bool SaveGameSavePackage(string saveGameName, bool bCreateNew, string teamSymbolName)
void AGameInfo::execSaveGameSavePackage( FFrame& Stack, RESULT_DECL )
{
    guard(AGameInfo::execSaveGameSavePackage);
    P_GET_STR(saveGameName);
    P_GET_UBOOL(bCreateNew);
    P_GET_STR(teamSymbolName);
    P_FINISH;
    *(DWORD*)Result = 0;
    if( GLoadSaveManager )
    {
        INT Index = GLoadSaveManager->FindManifestEntry( bCreateNew ? FString(TEXT("#TEMP#")) : saveGameName );
        UBOOL bSaved = GLoadSaveManager->SaveSavePackage( Index, bCreateNew, saveGameName, teamSymbolName );
        if( bSaved )
            GLoadSaveManager->FillManifestEntry( Index, TEXT("") );
        *(DWORD*)Result = bSaved;
    }
    unguardexec;
}

// TU 0x001cba20: true if the saved-game package was loaded.
// native final function bool SaveGameUnloadPackage(string saveGameName)
void AGameInfo::execSaveGameUnloadPackage( FFrame& Stack, RESULT_DECL )
{
    guard(AGameInfo::execSaveGameUnloadPackage);
    P_GET_STR(saveGameName);
    P_FINISH;
    *(DWORD*)Result = 0;
    if( GLoadSaveManager )
        *(DWORD*)Result = GLoadSaveManager->UnloadSavePackageObjects( GLoadSaveManager->FindManifestEntry(saveGameName) );
    unguardexec;
}

// TU 0x001cbaf0: a new game (#TEMP#) loses its entry, a saved game its files too. Always true.
// native final function bool SaveGameDeletePackage(string saveGameName, bool bNewGame)
void AGameInfo::execSaveGameDeletePackage( FFrame& Stack, RESULT_DECL )
{
    guard(AGameInfo::execSaveGameDeletePackage);
    P_GET_STR(saveGameName);
    P_GET_UBOOL(bNewGame);
    P_FINISH;
    *(DWORD*)Result = 1;
    if( GLoadSaveManager )
        *(DWORD*)Result = GLoadSaveManager->RemoveSaveGame( GLoadSaveManager->FindManifestEntry(bNewGame ? FString(TEXT("#TEMP#")) : saveGameName), bNewGame );
    unguardexec;
}

// TU 0x001cbc30 (and 0x000a47b0): always true.
// native final function bool SaveGameIsDirty(string saveGameName)
void AGameInfo::execSaveGameIsDirty( FFrame& Stack, RESULT_DECL )
{
    guard(AGameInfo::execSaveGameIsDirty);
    P_GET_STR(saveGameName);
    P_FINISH;
    if( GLoadSaveManager )
        GLoadSaveManager->FindManifestEntry( saveGameName );
    *(DWORD*)Result = 1;
    unguardexec;
}
