/*=============================================================================
	UnLoadSaveManager.h: UC1's profiles and single-player saved games.

	The LOADSAVE console verbs and the AGameInfo.SaveGame* natives work on plain files: a profile is a
	directory ..\Profiles\<NAME>\ holding its User.ini (the store copy) with a working copy ..\System\<NAME>.ini,
	a saved game is the Unreal package ..\Saves\<GAME>\SP_SAVE_GAME. Device 0 is the only storage device.
=============================================================================*/

#if SUPPORTS_PRAGMA_PACK
#pragma pack(push,4)
#endif

// One player profile.
struct ENGINE_API FProfileEntry
{
	FString Name;
	FString StoreIni;	// ProfileDir + "User.ini", the copy kept with the profile.
	FString ProfileDir;	// ..\Profiles\<Name>\ (with the trailing separator).
	FString WorkIni;	// ..\System\<Name>.ini, the copy the game loads and saves config from.
};

class ENGINE_API ULoadSaveManager : public USubsystem
{
	DECLARE_CLASS(ULoadSaveManager,USubsystem,CLASS_Transient,Engine)

	// Xbox limits the menus check: profiles, saved games, the name length of the pad keyboard, and the largest
	// profile ini (the payload of a signed 16 KB file).
	enum { MaxProfiles = 10 };
	enum { MaxSavedGames = 10 };
	enum { MaxNameLength = 15 };
	enum { MaxProfileIniSize = 0x3fe8 };

	UManifest*				Manifest;			// One entry per saved game, and one for a new game being made.
	UEngine*				Engine;
	UClient*				Client;				// NULL on a dedicated server.
	UClass*					GameProfileClass;	// Engine.GameProfile.
	TArray<FProfileEntry>	Profiles;
	TArray<FString>			SavedGames;			// The saved-game directories under ..\Saves\.
	INT						CurrentDevice;
	INT						bUsingDefaultProfile;
	UBOOL					bEnumerated;

	// Constructor.
	ULoadSaveManager();

	// UObject interface.
	void Serialize( FArchive& Ar );
	void Destroy();

	// FExec interface.
	UBOOL Exec( const TCHAR* Cmd, FOutputDevice& Ar );

	// ULoadSaveManager interface.
	virtual void Init( UEngine* InEngine );
	virtual UObject* CreateSaveObject( UClass* ObjClass, const FString& GameName );
	virtual UManifest* GetManifest();
	virtual void FillManifestEntry( INT Index, const FString& GameName );
	virtual UObject* LoadSavePackage( const FString& GameName );
	virtual UBOOL SaveSavePackage( INT Index, UBOOL bCreateNew, const FString& GameName, const FString& TeamSymbol );
	virtual UBOOL RemoveSaveGame( INT Index, UBOOL bKeepFiles );
	virtual FString GetSavePackagePath( const FString& GameName );
	virtual FString GetSaveRoot();
	virtual FString GetSaveDir( const FString& GameName );
	virtual UBOOL NewProfile( const FString& Name, const FString& Character, const FString& Face );
	virtual UBOOL LoadProfile( INT Index, INT GamePadIndex );
	virtual UBOOL SaveProfile( INT Index );
	virtual UBOOL DeleteProfile( INT Index, UBOOL bCurrent );
	virtual FString GetProfileRoot();
	virtual FString GetProfileDir( const FString& Name );
	virtual INT AddProfile( const FString& Name, UBOOL bMakeWorkIni );

	// Helpers.
	INT FindProfile( const FString& Name );
	INT FindManifestEntry( const FString& GameName );
	UBOOL IsProfileInUse( INT Index );
	UBOOL VerifyProfile( INT Index );
	UBOOL UnloadSavePackageObjects( INT Index );
	UBOOL ApplyProfile( INT Index, INT GamePadIndex );
	FString ListProfiles( UBOOL bUnique );
	FString GetCurrentPlayer();
	FString GetCurrentCharacter();
	FString GetProfileCharacter( INT Index );
	FString UniqueName( const FString& Name );
	UBOOL IsNameUnique( const FString& Name );
	void SwitchToDefaultProfile();
	void WriteDefaultPlayer( FURL& URL, const FString& Ini, const FString& Name, const FString& Character );
	UBOOL Copy( const FString& Dest, const FString& Src );
	FString GetWorkIni( const FString& Name );
	void Enumerate();
	UBOOL ExecDevice( const TCHAR* Str, FOutputDevice& Ar );
	UBOOL ExecProfile( const TCHAR* Str, FOutputDevice& Ar );
};

// The manager of the running game (made by UGameEngine::Init), NULL before it.
ENGINE_API extern ULoadSaveManager* GLoadSaveManager;

#if SUPPORTS_PRAGMA_PACK
#pragma pack(pop)
#endif

/*-----------------------------------------------------------------------------
	The End.
-----------------------------------------------------------------------------*/
