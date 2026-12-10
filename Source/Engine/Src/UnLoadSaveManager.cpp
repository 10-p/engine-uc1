/*=============================================================================
	UnLoadSaveManager.cpp: UC1's profiles and single-player saved games, the LOADSAVE console verbs and the
	storage behind the AGameInfo.SaveGame* natives (xDataObject.cpp).

	Written from the Title Update XBE: the platform-neutral ULoadSaveManager (TU 0x000a4660..0x000a7880) with the
	semantics of the Xbox UXboxLoadSaveManager (TU 0x0002bfc0..0x0002e3f0), save containers replaced by directories.
=============================================================================*/

#include "EnginePrivate.h"

IMPLEMENT_CLASS(ULoadSaveManager);

ENGINE_API ULoadSaveManager* GLoadSaveManager = NULL;

// The saved-game package; one is loaded at a time.
#define SAVE_PACKAGE_NAME TEXT("SP_SAVE_GAME")

// Xbox storage units: 16 KB blocks on a hard disk of 16 KB clusters. A save container holds the package padded
// to 64 KB, a profile its 16 KB ini; both add a 4 KB icon and two clusters of directory and metadata.
static const INT BlockSize		= 0x4000;
static const INT ClusterSize	= 0x4000;
static const INT SaveFileSize	= 0x10000;
static const INT ProfileFileSize= 0x4000;
static const INT ImageFileSize	= 0x1000;
static const INT MaxDeviceBlocks= 50000;

static INT ClusterBytes( INT Size )
{
	return (Size+ClusterSize-1)/ClusterSize*ClusterSize;
}

// "..\<Dir>\" with the platform's separator.
static FString UpDir( const TCHAR* Dir )
{
	return FString(TEXT("..")) + PATH_SEPARATOR + Dir + PATH_SEPARATOR;
}

// The file part of a path.
static const TCHAR* FilePart( const TCHAR* Path )
{
	const TCHAR* Result = Path;
	for( const TCHAR* C=Path; *C; C++ )
		if( *C=='/' || *C=='\\' )
			Result = C+1;
	return Result;
}

// A name that can be a directory on every platform: not empty, not dots alone, no control character and none of
// \ / : * ? " < > |.
static UBOOL IsStorableName( const FString& Name )
{
	if( !Name.Len() )
		return 0;
	UBOOL bDots = 1;
	for( const TCHAR* C=*Name; *C; C++ )
	{
		if( *C<32 || appStrchr(TEXT("\\/:*?\"<>|"),*C) )
			return 0;
		if( *C!='.' )
			bDots = 0;
	}
	return !bDots;
}

// A profile ini the game accepts: present and no larger than the payload of the Xbox's signed 16 KB profile file.
static UBOOL IsProfileIniValid( const FString& Path )
{
	INT Size = GFileManager->FileSize( *Path );
	if( Size<0 )
		return 0;
	if( Size>ULoadSaveManager::MaxProfileIniSize )
	{
		debugf( NAME_Warning, TEXT("Profile ini %s is %i bytes, over the %i a profile holds"), *Path, Size, (INT)ULoadSaveManager::MaxProfileIniSize );
		return 0;
	}
	return 1;
}

// The directories under Root, once each (case-insensitively), sorted by name.
static TArray<FString> FindDirectories( const FString& Root )
{
	TArray<FString> Found = GFileManager->FindFiles( *(FString(Root) + TEXT("*")), 0, 1 );
	TArray<FString> Result;
	for( INT i=0; i<Found.Num(); i++ )
	{
		INT j;
		for( j=0; j<Result.Num() && appStricmp(*Result(j),*Found(i))<0; j++ );
		if( j<Result.Num() && appStricmp(*Result(j),*Found(i))==0 )
			continue;
		Result.InsertZeroed( j );
		Result(j) = Found(i);
	}
	return Result;
}

// Deletes the files of a directory, then the directory.
static UBOOL DeleteDirectoryFiles( FString Dir )
{
	if( !Dir.Len() )
		return 0;
	if( (*Dir)[Dir.Len()-1]!=PATH_SEPARATOR[0] )
		Dir += PATH_SEPARATOR;
	TArray<FString> Files = GFileManager->FindFiles( *(Dir + TEXT("*")), 1, 0 );
	for( INT i=0; i<Files.Num(); i++ )
		GFileManager->Delete( *(Dir + Files(i)), 0, 0 );
	return GFileManager->DeleteDirectory( *Dir, 0, 0 );
}

// TU 0x0002ffa0: the dashboard's date (English M/D/YYYY, Japanese YYYY/M/D, German D.M.YYYY, others D/M/YYYY)
// and time (English h:mm AM/PM, others H:mm), by the game's language.
static void FormatDateTime( INT Year, INT Month, INT Day, INT Hour, INT Minute, FString& Date, FString& Time )
{
	const TCHAR* Language = UObject::GetLanguage();
	UBOOL bEnglish = 0;
	if( appStricmp(Language,TEXT("jpt"))==0 )
		Date = FString::Printf( TEXT("%d/%d/%d"), Year, Month, Day );
	else if( appStricmp(Language,TEXT("det"))==0 )
		Date = FString::Printf( TEXT("%d.%d.%d"), Day, Month, Year );
	else if( appStricmp(Language,TEXT("frt"))==0 || appStricmp(Language,TEXT("est"))==0 || appStricmp(Language,TEXT("itt"))==0 )
		Date = FString::Printf( TEXT("%d/%d/%d"), Day, Month, Year );
	else
	{
		bEnglish = 1;
		Date = FString::Printf( TEXT("%d/%d/%d"), Month, Day, Year );
	}
	if( bEnglish )
		Time = FString::Printf( TEXT("%d:%2.2d%s"), Hour%12 ? Hour%12 : 12, Minute, Hour>=12 ? TEXT(" PM") : TEXT(" AM") );
	else
		Time = FString::Printf( TEXT("%d:%2.2d"), Hour, Minute );
}

/*-----------------------------------------------------------------------------
	ULoadSaveManager.
-----------------------------------------------------------------------------*/

// TU 0x000a6590
ULoadSaveManager::ULoadSaveManager()
:	Manifest( NULL )
,	Engine( NULL )
,	Client( NULL )
,	GameProfileClass( NULL )
,	CurrentDevice( 0 )
,	bUsingDefaultProfile( 0 )
,	bEnumerated( 0 )
{}

void ULoadSaveManager::Serialize( FArchive& Ar )
{
	guard(ULoadSaveManager::Serialize);
	Super::Serialize( Ar );
	Ar << Manifest << GameProfileClass;
	unguard;
}

void ULoadSaveManager::Destroy()
{
	guard(ULoadSaveManager::Destroy);
	if( GLoadSaveManager==this )
		GLoadSaveManager = NULL;
	Super::Destroy();
	unguard;
}

// TU 0x000a48a0
void ULoadSaveManager::Init( UEngine* InEngine )
{
	guard(ULoadSaveManager::Init);
	Engine = InEngine;
	Client = InEngine ? InEngine->Client : NULL;
	Manifest = ConstructObject<UManifest>( UManifest::StaticClass(), GetTransientPackage() );
	GameProfileClass = StaticLoadClass( UObject::StaticClass(), NULL, TEXT("Engine.GameProfile"), NULL, LOAD_NoWarn, NULL );
	GLoadSaveManager = this;
	unguard;
}

/*-----------------------------------------------------------------------------
	Paths.
-----------------------------------------------------------------------------*/

// TU 0x000a5350: ..\Saves\ (the Xbox's is the user region U:\, TU 0x0002cb20).
FString ULoadSaveManager::GetSaveRoot()
{
	return UpDir( TEXT("Saves") );
}

// TU 0x000a5410: ..\Saves\<GameName> (the Xbox's is the save container, TU 0x0002ca30).
FString ULoadSaveManager::GetSaveDir( const FString& GameName )
{
	return GetSaveRoot() + GameName;
}

// TU 0x000a5290: ..\Saves\<GameName>\SP_SAVE_GAME.
FString ULoadSaveManager::GetSavePackagePath( const FString& GameName )
{
	return GetSaveDir( GameName ) + PATH_SEPARATOR + SAVE_PACKAGE_NAME;
}

// TU 0x000a4d10: ..\Profiles\.
FString ULoadSaveManager::GetProfileRoot()
{
	return UpDir( TEXT("Profiles") );
}

// TU 0x000a55d0: ..\Profiles\<Name>\ (the Xbox's is the profile's save container, TU 0x0002cf20).
FString ULoadSaveManager::GetProfileDir( const FString& Name )
{
	return GetProfileRoot() + Name + PATH_SEPARATOR;
}

// TU 0x000a5490: ..\System\<Name>.ini. A name that is one of the engine's own inis keeps its working copy in its
// profile directory, as Work.ini.
FString ULoadSaveManager::GetWorkIni( const FString& Name )
{
	static const TCHAR* EngineInis[] =
	{
		TEXT("Default"), TEXT("DefUser"), TEXT("DefaultXbox"), TEXT("DefUserXbox"), TEXT("Build"), TEXT("Split"),
		TEXT("UnrealEd"), TEXT("Detected"), TEXT("Running"), TEXT("Manifest"), TEXT("User"),
	};
	FString File = FString(Name) + TEXT(".ini");
	UBOOL bEngineIni = appStricmp(*File,FilePart(GIni))==0 || appStricmp(*File,FilePart(GUserIni))==0;
	for( INT i=0; i<(INT)ARRAY_COUNT(EngineInis) && !bEngineIni; i++ )
		bEngineIni = appStricmp(*Name,EngineInis[i])==0;
	if( bEngineIni )
		return GetProfileDir( Name ) + TEXT("Work.ini");
	return UpDir( TEXT("System") ) + File;
}

// TU 0x000a47c0
UBOOL ULoadSaveManager::Copy( const FString& Dest, const FString& Src )
{
	guard(ULoadSaveManager::Copy);
	return GFileManager->Copy( *Dest, *Src, 1, 0, 0, FILECOPY_Normal, NULL )==COPY_OK;
	unguard;
}

/*-----------------------------------------------------------------------------
	Enumeration and the manifest.
-----------------------------------------------------------------------------*/

// TU 0x0002d6a0 (the Xbox's, which also picks the current profile; the base is TU 0x000a5f30)
UManifest* ULoadSaveManager::GetManifest()
{
	guard(ULoadSaveManager::GetManifest);
	if( !bEnumerated )
	{
		bEnumerated = 1;
		Enumerate();
	}
	return Manifest;
	unguard;
}

// TU 0x0002d210 and 0x000a5f52: each directory under ..\Profiles\ is a profile, each directory under the saves
// root a saved game. The primary player then gets the profile User.ini names, or the default profile.
void ULoadSaveManager::Enumerate()
{
	guard(ULoadSaveManager::Enumerate);
	TArray<FString> Names = FindDirectories( GetProfileRoot() );
	for( INT i=0; i<Names.Num(); i++ )
		AddProfile( Names(i), 1 );

	GFileManager->MakeDirectory( *GetSaveRoot() );
	Names = FindDirectories( GetSaveRoot() );
	for( INT i=0; i<Names.Num(); i++ )
		new(SavedGames)FString( Names(i) );

	// A dedicated server has no player, so no current profile.
	if( Client )
	{
		INT Index = FindProfile( GetCurrentPlayer() );
		if( Index<0 || !VerifyProfile(Index) )
			SwitchToDefaultProfile();
		else
			LoadProfile( Index, -1 );
	}

	for( INT i=0; i<Names.Num(); i++ )
	{
		INT Index = Manifest->ManifestEntries.AddZeroed();
		FillManifestEntry( Index, Names(i) );
	}
	debugf( NAME_Init, TEXT("Load-save manager: %i profile(s), %i saved game(s)"), Profiles.Num(), SavedGames.Num() );
	unguard;
}

// TU 0x000a4a00: the entry's index, or Num when there is none.
INT ULoadSaveManager::FindManifestEntry( const FString& GameName )
{
	guard(ULoadSaveManager::FindManifestEntry);
	UManifest* M = GetManifest();
	INT i;
	for( i=0; i<M->ManifestEntries.Num(); i++ )
		if( appStricmp(*GameName,*M->ManifestEntries(i).GameName)==0 )
			break;
	return i;
	unguard;
}

// TU 0x0002c140 (the base's, TU 0x000a61d0, writes placeholder dates): loads the saved game to fill the entry,
// size in 16 KB blocks and the package's date, then unloads it. A package that does not load marks the entry Corrupt.
void ULoadSaveManager::FillManifestEntry( INT Index, const FString& GameName )
{
	guard(ULoadSaveManager::FillManifestEntry);
	UManifest* M = GetManifest();
	if( Index<0 || Index>=M->ManifestEntries.Num() )
		return;
	if( GameName.Len() )
	{
		M->ManifestEntries(Index).GameName = GameName;
		LoadSavePackage( GameName );
	}
	FManifestEntry& Entry = M->ManifestEntries(Index);
	if( !Entry.gProfile )
	{
		Entry.Corrupt = 1;
		return;
	}
	FString Path = GetSavePackagePath( Entry.GameName );
	Entry.Size = (Max(GFileManager->FileSize(*Path),0)+BlockSize-1)/BlockSize + 1;
	DWORD Hour=0, Minute=0, Second=0, Day=0, Month=0, Year=0;
	if( GFileManager->GetFileLastModTime( *Path, Hour, Minute, Second, Day, Month, Year ) )
		FormatDateTime( Year, Month, Day, Hour, Minute, Entry.Date, Entry.Time );
	else
	{
		Entry.Date = TEXT("");
		Entry.Time = TEXT("");
	}
	M->eventFillSavedGameInfo( Index );
	UnloadSavePackageObjects( Index );
	unguard;
}

/*-----------------------------------------------------------------------------
	Saved games.
-----------------------------------------------------------------------------*/

// TU 0x000a5d80: an object of the saved game being made. The first one creates the package and its manifest entry.
UObject* ULoadSaveManager::CreateSaveObject( UClass* ObjClass, const FString& GameName )
{
	guard(ULoadSaveManager::CreateSaveObject);
	UManifest* M = GetManifest();
	if( !ObjClass )
		return NULL;
	UPackage* Package = FindObject<UPackage>( ANY_PACKAGE, SAVE_PACKAGE_NAME );
	if( Package )
		return StaticConstructObject( ObjClass, Package, NAME_None, RF_Public|RF_Standalone );
	Package = CreatePackage( NULL, SAVE_PACKAGE_NAME );
	ResetLoaders( Package, 0, 1 );
	UObject* Object = StaticConstructObject( ObjClass, Package, NAME_None, RF_Public|RF_Standalone );
	INT Index = M->ManifestEntries.AddZeroed();
	M->ManifestEntries(Index).gProfile = Object;
	M->ManifestEntries(Index).GameName = GameName;
	M->eventFillSavedGameInfo( Index );
	return Object;
	unguard;
}

// TU 0x0002c630 and 0x000a4f80: the GameProfile of a saved game, loading its package unless one is loaded already.
// A package loaded here without a GameProfile in it (or one that failed to load) is not kept.
UObject* ULoadSaveManager::LoadSavePackage( const FString& GameName )
{
	guard(ULoadSaveManager::LoadSavePackage);
	FString Path = GetSavePackagePath( GameName );
	if( GFileManager->FileSize(*Path)<0 )
		return NULL;
	INT Index = FindManifestEntry( GameName );
	UObject* Package = FindObject<UPackage>( ANY_PACKAGE, SAVE_PACKAGE_NAME );
	UBOOL bLoaded = 0;
	if( !Package )
	{
		Package = LoadPackage( NULL, *Path, LOAD_NoWarn|LOAD_Quiet );
		bLoaded = 1;
	}
	UObject* Profile = NULL;
	if( Package )
		for( FObjectIterator It; It; ++It )
			if( It->IsIn(Package) && (!GameProfileClass || It->IsA(GameProfileClass)) )
			{
				Profile = *It;
				break;
			}
	if( bLoaded && !Profile )
	{
		debugf( NAME_Warning, TEXT("Saved game %s has no GameProfile in %s"), *GameName, *Path );
		UnloadSavePackageObjects( INDEX_NONE );
	}
	if( Index<Manifest->ManifestEntries.Num() )
		Manifest->ManifestEntries(Index).gProfile = Profile;
	return Profile;
	unguard;
}

// TU 0x0002c710 and 0x000a5100: saves the loaded package as the entry's game. A new game first gets its directory
// and the entry its name; the team symbol names the save's dashboard icon on the Xbox, which has no PC counterpart.
// A failed save removes the entry, and the files of a game saved before.
UBOOL ULoadSaveManager::SaveSavePackage( INT Index, UBOOL bCreateNew, const FString& GameName, const FString& TeamSymbol )
{
	guard(ULoadSaveManager::SaveSavePackage);
	UManifest* M = GetManifest();
	if( Index<0 || Index>=M->ManifestEntries.Num() )
		return 0;
	UBOOL bNewDir = 0;
	if( bCreateNew )
	{
		if( !IsStorableName(GameName) || !GFileManager->MakeDirectory(*GetSaveRoot()) || !GFileManager->MakeDirectory(*GetSaveDir(GameName)) )
			return 0;
		INT i;
		for( i=0; i<SavedGames.Num() && appStricmp(*SavedGames(i),*GameName)!=0; i++ );
		if( i==SavedGames.Num() )
		{
			new(SavedGames)FString( GameName );
			bNewDir = 1;
		}
		M->ManifestEntries(Index).GameName = GameName;
	}
	FString Name = M->ManifestEntries(Index).GameName;
	UPackage* Package = FindObject<UPackage>( ANY_PACKAGE, SAVE_PACKAGE_NAME );
	if( Package && GFileManager->MakeDirectory(*GetSaveDir(Name))
	&&	SavePackage( Package, NULL, RF_Standalone, *GetSavePackagePath(Name), GWarn ) )
		return 1;
	RemoveSaveGame( Index, bCreateNew );
	if( bNewDir )
	{
		// The directory made above goes with the new game.
		DeleteDirectoryFiles( GetSaveDir(Name) );
		for( INT i=SavedGames.Num()-1; i>=0; i-- )
			if( appStricmp(*SavedGames(i),*Name)==0 )
				SavedGames.Remove( i );
	}
	return 0;
	unguard;
}

// TU 0x0002c9d0 and 0x000a6300: unloads the saved game and removes its entry; unless bKeepFiles, deletes its
// package and directory (the Xbox's save container).
UBOOL ULoadSaveManager::RemoveSaveGame( INT Index, UBOOL bKeepFiles )
{
	guard(ULoadSaveManager::RemoveSaveGame);
	UManifest* M = GetManifest();
	UnloadSavePackageObjects( Index );
	if( Index>=0 && Index<M->ManifestEntries.Num() )
	{
		if( !bKeepFiles )
		{
			FString Name = M->ManifestEntries(Index).GameName;
			GFileManager->Delete( *GetSavePackagePath(Name), 0, 0 );
			DeleteDirectoryFiles( GetSaveDir(Name) );
			for( INT i=SavedGames.Num()-1; i>=0; i-- )
				if( appStricmp(*SavedGames(i),*Name)==0 )
				{
					SavedGames.Remove( i );
					break;
				}
		}
		M->ManifestEntries.Remove( Index );
	}
	return 1;
	unguard;
}

// TU 0x000a5b90: forgets the entry's GameProfile and deletes the saved-game package and every object in it (no
// entry keeps one of them). Returns whether a package was loaded.
UBOOL ULoadSaveManager::UnloadSavePackageObjects( INT Index )
{
	guard(ULoadSaveManager::UnloadSavePackageObjects);
	UManifest* M = GetManifest();
	if( Index>=0 && Index<M->ManifestEntries.Num() )
		M->ManifestEntries(Index).gProfile = NULL;
	UPackage* Package = FindObject<UPackage>( ANY_PACKAGE, SAVE_PACKAGE_NAME );
	if( !Package )
		return 0;
	for( INT i=0; i<M->ManifestEntries.Num(); i++ )
		if( M->ManifestEntries(i).gProfile && M->ManifestEntries(i).gProfile->IsIn(Package) )
			M->ManifestEntries(i).gProfile = NULL;
	// Deepest objects first (an object goes before its outer), the last made first among equals.
	TArray<INT> Inside, Depths;
	for( FObjectIterator It; It; ++It )
		if( It->IsIn(Package) )
		{
			INT Depth = 0;
			for( UObject* Parent=It->GetOuter(); Parent && Parent!=Package; Parent=Parent->GetOuter() )
				Depth++;
			INT j;
			for( j=0; j<Depths.Num() && Depths(j)>Depth; j++ );
			Inside.Insert( j );
			Inside(j) = It->GetIndex();
			Depths.Insert( j );
			Depths(j) = Depth;
		}
	for( INT i=0; i<Inside.Num(); i++ )
	{
		UObject* Object = GetIndexedObject( Inside(i) );
		if( Object && Object->IsIn(Package) )
			delete Object;
	}
	ResetLoaders( Package, 0, 1 );
	delete Package;
	return 1;
	unguard;
}

/*-----------------------------------------------------------------------------
	Profiles.
-----------------------------------------------------------------------------*/

// TU 0x000a4810: the profile's index (case-insensitive), -1 if none.
INT ULoadSaveManager::FindProfile( const FString& Name )
{
	guard(ULoadSaveManager::FindProfile);
	if( !Name.Len() )
		return -1;
	for( INT i=0; i<Profiles.Num(); i++ )
		if( appStricmp(*Name,*Profiles(i).Name)==0 )
			return i;
	return -1;
	unguard;
}

// TU 0x0002c400 and 0x000a5670: a profile entry. With bMakeWorkIni the working ini is made from the store copy,
// or deleted when the store copy is unusable.
INT ULoadSaveManager::AddProfile( const FString& Name, UBOOL bMakeWorkIni )
{
	guard(ULoadSaveManager::AddProfile);
	INT Index = Profiles.AddZeroed();
	FProfileEntry& Profile = Profiles(Index);
	Profile.Name = Name;
	Profile.ProfileDir = GetProfileDir( Name );
	Profile.StoreIni = Profile.ProfileDir + TEXT("User.ini");
	Profile.WorkIni = GetWorkIni( Name );
	if( bMakeWorkIni && (!Copy(Profile.WorkIni,Profile.StoreIni) || !IsProfileIniValid(Profile.WorkIni)) )
		GFileManager->Delete( *Profile.WorkIni, 0, 0 );
	return Index;
	unguard;
}

// TU 0x0002c3b0: whether the profile's store copy is usable (the Xbox checks its signature).
UBOOL ULoadSaveManager::VerifyProfile( INT Index )
{
	guard(ULoadSaveManager::VerifyProfile);
	if( Index<0 || Index>=Profiles.Num() )
		return 0;
	return IsProfileIniValid( Profiles(Index).StoreIni );
	unguard;
}

// TU 0x000a4a80: whether a local player's PlayerController.ProfileName is the profile.
UBOOL ULoadSaveManager::IsProfileInUse( INT Index )
{
	guard(ULoadSaveManager::IsProfileInUse);
	if( !Client || Index<0 || Index>=Profiles.Num() )
		return 0;
	for( INT i=0; i<Client->Viewports.Num(); i++ )
	{
		APlayerController* Actor = Client->Viewports(i) ? Client->Viewports(i)->Actor : NULL;
		if( Actor && appStricmp(*Actor->ProfileName,*Profiles(Index).Name)==0 )
			return 1;
	}
	return 0;
	unguard;
}

// TU 0x000a63c0: the profile names joined with commas; bUnique leaves out the ones a local player uses.
FString ULoadSaveManager::ListProfiles( UBOOL bUnique )
{
	guard(ULoadSaveManager::ListProfiles);
	FString Result;
	for( INT i=0; i<Profiles.Num(); i++ )
		if( !bUnique || !IsProfileInUse(i) )
		{
			if( Result.Len() )
				Result += TEXT(",");
			Result += Profiles(i).Name;
		}
	return Result;
	unguard;
}

// TU 0x000a4b00: [DefaultPlayer] of the ini into the URL, the URL's Name= and Character= set and saved back.
void ULoadSaveManager::WriteDefaultPlayer( FURL& URL, const FString& Ini, const FString& Name, const FString& Character )
{
	guard(ULoadSaveManager::WriteDefaultPlayer);
	URL.LoadURLConfig( TEXT("DefaultPlayer"), *Ini );
	URL.AddOption( *FString::Printf(TEXT("Name=%s"),*Name) );
	URL.AddOption( *FString::Printf(TEXT("Character=%s"),*Character) );
	URL.SaveURLConfig( TEXT("DefaultPlayer"), TEXT("Name"), *Ini );
	URL.SaveURLConfig( TEXT("DefaultPlayer"), TEXT("Character"), *Ini );
	unguard;
}

// TU 0x000a67a0: [DefaultPlayer] Name= of User.ini.
FString ULoadSaveManager::GetCurrentPlayer()
{
	guard(ULoadSaveManager::GetCurrentPlayer);
	FURL URL;
	URL.LoadURLConfig( TEXT("DefaultPlayer"), GUserIni );
	return URL.GetOption( TEXT("Name="), TEXT("") );
	unguard;
}

// TU 0x000a6890: [DefaultPlayer] Character= of User.ini (Default for the default profile).
FString ULoadSaveManager::GetCurrentCharacter()
{
	guard(ULoadSaveManager::GetCurrentCharacter);
	FURL URL;
	URL.LoadURLConfig( TEXT("DefaultPlayer"), GUserIni );
	return URL.GetOption( TEXT("Character="), TEXT("") );
	unguard;
}

// TU 0x000a6980: [DefaultPlayer] Character= of the profile's working ini.
FString ULoadSaveManager::GetProfileCharacter( INT Index )
{
	guard(ULoadSaveManager::GetProfileCharacter);
	FURL URL;
	URL.LoadURLConfig( TEXT("DefaultPlayer"), *Profiles(Index).WorkIni );
	return URL.GetOption( TEXT("Character="), TEXT("") );
	unguard;
}

// TU 0x0002d050: User.ini becomes DefUser.ini, and the game URL takes its player name and character.
void ULoadSaveManager::SwitchToDefaultProfile()
{
	guard(ULoadSaveManager::SwitchToDefaultProfile);
	Copy( GUserIni, UpDir(TEXT("System")) + TEXT("DefUser.ini") );
	GConfig->Flush( 1, GUserIni );
	UGameEngine* GameEngine = Cast<UGameEngine>( Engine );
	if( GameEngine )
		WriteDefaultPlayer( GameEngine->LastURL, GUserIni, GetCurrentPlayer(), GetCurrentCharacter() );
	unguard;
}

// TU 0x0002cbf0 and 0x000a65d0: a profile directory with a store copy made from DefUser.ini with the name and
// character. FACE names the portrait the Xbox renders into the profile's dashboard icon (SAVETEXTURE), which has no
// PC counterpart. An existing profile of that name is reset.
UBOOL ULoadSaveManager::NewProfile( const FString& Name, const FString& Character, const FString& Face )
{
	guard(ULoadSaveManager::NewProfile);
	if( !IsStorableName(Name) )
		return 0;
	INT Index = FindProfile( Name );
	if( Index<0 )
		Index = AddProfile( Name, 0 );
	FProfileEntry Profile = Profiles(Index);
	UBOOL bMade = GFileManager->MakeDirectory( *GetProfileRoot() ) && GFileManager->MakeDirectory( *Profile.ProfileDir );
	if( bMade )
	{
		GConfig->UnloadFile( *Profile.WorkIni );
		bMade = Copy( Profile.WorkIni, UpDir(TEXT("System")) + TEXT("DefUser.ini") );
	}
	if( bMade )
	{
		FURL URL;
		WriteDefaultPlayer( URL, Profile.WorkIni, Name, Character );
		GConfig->Flush( 0, *Profile.WorkIni );
		bMade = Copy( Profile.StoreIni, Profile.WorkIni );
	}
	if( !bMade )
		DeleteProfile( Index, 0 );
	return bMade;
	unguard;
}

// TU 0x0002d540 and 0x000a7790: with a usable store copy, the profile's working ini becomes User.ini (primary
// player, GamePadIndex -1) and is applied; otherwise the default profile is.
UBOOL ULoadSaveManager::LoadProfile( INT Index, INT GamePadIndex )
{
	guard(ULoadSaveManager::LoadProfile);
	if( !VerifyProfile(Index) )
	{
		SwitchToDefaultProfile();
		return 0;
	}
	GConfig->Flush( 1 );
	if( GamePadIndex==-1 && !Copy(GUserIni,Profiles(Index).WorkIni) )
		return 0;
	return ApplyProfile( Index, GamePadIndex );
	unguard;
}

// TU 0x000a7230: the primary player's profile goes into the game URL and the config of every object, then into
// the player (PlayerController.UpdatePlayer); a split-screen player's into its controller, input objects and player.
UBOOL ULoadSaveManager::ApplyProfile( INT Index, INT GamePadIndex )
{
	guard(ULoadSaveManager::ApplyProfile);
	FString WorkIni = Profiles(Index).WorkIni;
	FString Name = Profiles(Index).Name;
	FString Character = GetProfileCharacter( Index );
	if( GamePadIndex==-1 )
	{
		GConfig->Flush( 1, *WorkIni );
		UGameEngine* GameEngine = Cast<UGameEngine>( Engine );
		if( GameEngine )
			WriteDefaultPlayer( GameEngine->LastURL, WorkIni, Name, Character );
		for( FObjectIterator It; It; ++It )
			It->LoadConfig( 0, NULL, *WorkIni );
		if( Client && Client->Viewports.Num() && Client->Viewports(0)->Actor )
			Client->Viewports(0)->Actor->eventUpdatePlayer( Name, Character );
	}
	else if( Client )
	{
		for( INT i=0; i<Client->Viewports.Num(); i++ )
		{
			UViewport* Viewport = Client->Viewports(i);
			if( !Viewport || Viewport->GamePadIndex!=GamePadIndex )
				continue;
			if( Viewport->Actor && Viewport->Input )
			{
				GConfig->Flush( 1, *WorkIni );
				Viewport->Actor->LoadConfig( 0, NULL, *WorkIni );
				if( Viewport->Actor->PlayerInput )
					Viewport->Actor->PlayerInput->LoadConfig( 0, NULL, *WorkIni );
				Viewport->Input->LoadConfig( 0, NULL, *WorkIni );
				Viewport->Actor->eventUpdatePlayer( Name, Character );
			}
			break;
		}
	}
	return 1;
	unguard;
}

// TU 0x0002ce50 and 0x000a74f0: the settings of the local player using the profile (its controller and input
// objects) saved into the working ini, then copied to the store copy, and to User.ini for the primary player.
// Refused while the default profile is in use, for the default character, or without a usable store copy.
UBOOL ULoadSaveManager::SaveProfile( INT Index )
{
	guard(ULoadSaveManager::SaveProfile);
	if( bUsingDefaultProfile || !VerifyProfile(Index) || !Client )
		return 0;
	for( INT i=0; i<Client->Viewports.Num(); i++ )
	{
		UViewport* Viewport = Client->Viewports(i);
		APlayerController* Actor = Viewport ? Viewport->Actor : NULL;
		if( !Actor || appStricmp(*Actor->ProfileName,*Profiles(Index).Name)!=0 )
			continue;
		if( appStricmp(*GetCurrentCharacter(),TEXT("Default"))==0 )
			return 0;
		FString WorkIni = Profiles(Index).WorkIni;
		Actor->SaveConfig( CPF_Config, *WorkIni );
		if( Viewport->Input )
			Viewport->Input->SaveConfig( CPF_Config, *WorkIni );
		if( Actor->PlayerInput )
			Actor->PlayerInput->SaveConfig( CPF_Config, *WorkIni );
		GConfig->Flush( 0, *WorkIni );
		if( !Copy(Profiles(Index).StoreIni,WorkIni) )
			return 0;
		if( Viewport==Client->Viewports(0) && !Copy(GUserIni,WorkIni) )
			return 0;
		return VerifyProfile( Index );
	}
	return 0;
	unguard;
}

// TU 0x0002d5b0 and 0x000a64e0: deletes the working ini, the store copy and the profile directory (the Xbox's save
// container); bCurrent then switches to the default profile.
UBOOL ULoadSaveManager::DeleteProfile( INT Index, UBOOL bCurrent )
{
	guard(ULoadSaveManager::DeleteProfile);
	if( Index<0 || Index>=Profiles.Num() )
		return 0;
	FProfileEntry Profile = Profiles(Index);
	if( VerifyProfile(Index) )
		GConfig->UnloadFile( *Profile.WorkIni );
	GFileManager->Delete( *Profile.WorkIni, 0, 0 );
	UBOOL bDeleted = GFileManager->Delete( *Profile.StoreIni, 0, 0 );
	Profiles.Remove( Index );
	if( !bDeleted )
		return 0;
	bDeleted = DeleteDirectoryFiles( Profile.ProfileDir );
	if( bCurrent )
		SwitchToDefaultProfile();
	return bDeleted;
	unguard;
}

// TU 0x0002c2e0: no saved game and no profile has the name.
UBOOL ULoadSaveManager::IsNameUnique( const FString& Name )
{
	guard(ULoadSaveManager::IsNameUnique);
	for( INT i=0; i<SavedGames.Num(); i++ )
		if( appStricmp(*Name,*SavedGames(i))==0 )
			return 0;
	for( INT i=0; i<Profiles.Num(); i++ )
		if( appStricmp(*Name,*Profiles(i).Name)==0 )
			return 0;
	return 1;
	unguard;
}

// TU 0x0002d7a0 and 0x0002d430: the name if it is unique, else the first unique name with a number 2, 3, ...
// appended (the name cut to keep 15 characters), else the name.
FString ULoadSaveManager::UniqueName( const FString& Name )
{
	guard(ULoadSaveManager::UniqueName);
	if( IsNameUnique(Name) )
		return Name;
	for( INT i=0; i<SavedGames.Num()+Profiles.Num(); i++ )
	{
		FString Number = appItoa( i+2 );
		FString Candidate = FString(Name) + Number;
		if( Candidate.Len()>MaxNameLength )
			Candidate = Name.Left( MaxNameLength-Number.Len() ) + Number;
		if( IsNameUnique(Candidate) )
			return Candidate;
	}
	return Name;
	unguard;
}

/*-----------------------------------------------------------------------------
	LOADSAVE verbs.
-----------------------------------------------------------------------------*/

// TU 0x0002c080: the verb, then Device= with a storage index 0..8.
static UBOOL ParseDeviceVerb( const TCHAR** Str, const TCHAR* Verb, INT& Device )
{
	return ParseCommand( Str, Verb ) && Parse( *Str, TEXT("Device="), Device ) && (DWORD)Device<9;
}

// TU 0x0002d930: the Xbox manager's verbs, the storage devices among them. Device 0 is a hard disk beyond the
// Xbox's 50000-block cap with nothing used; devices 1..8, the memory units, are never inserted (the Xbox never
// mounts one either).
UBOOL ULoadSaveManager::ExecDevice( const TCHAR* Str, FOutputDevice& Ar )
{
	guard(ULoadSaveManager::ExecDevice);
	INT Device = 0;
	FString Name;
	if( ParseCommand(&Str,TEXT("VERIFY_PROFILE")) )
	{
		if( !Parse(Str,TEXT("NAME="),Name) )
			return 0;
		INT Result = 0;
		INT Index = FindProfile( Name );
		if( Index>=0 )
		{
			Result = bUsingDefaultProfile;
			if( !Result )
				Result = VerifyProfile( Index );
		}
		Ar.Logf( TEXT("%d"), Result );
	}
	else if( ParseCommand(&Str,TEXT("USING_DEFAULT_PROFILE")) )
	{
		INT Set = 0;
		if( Parse(Str,TEXT("SET="),Set) )
			bUsingDefaultProfile = Set;
		else
			Ar.Logf( TEXT("%d"), bUsingDefaultProfile );
	}
	else if( ParseCommand(&Str,TEXT("CHECK_NAME")) )
	{
		if( !Parse(Str,TEXT("NAME="),Name) )
			return 0;
		Ar.Log( *UniqueName(Name) );
	}
	else if( ParseCommand(&Str,TEXT("REACHED_PROFILE_LIMIT")) )
	{
		if( !Parse(Str,TEXT("DEVICE="),Device) )
			return 0;
		Ar.Logf( TEXT("%d"), Profiles.Num()>=MaxProfiles );
	}
	else if( ParseCommand(&Str,TEXT("REACHED_SAVEGAME_LIMIT")) )
	{
		if( !Parse(Str,TEXT("DEVICE="),Device) )
			return 0;
		Ar.Logf( TEXT("%d"), SavedGames.Num()>=MaxSavedGames );
	}
	else if( ParseCommand(&Str,TEXT("NUM_SAVES")) )
	{
		if( !Parse(Str,TEXT("DEVICE="),Device) )
			return 0;
		Ar.Logf( TEXT("%d"), SavedGames.Num() );
	}
	else if( ParseCommand(&Str,TEXT("MAX_SAVED_GAMES")) )
	{
		if( !Parse(Str,TEXT("DEVICE="),Device) )
			return 0;
		Ar.Logf( TEXT("%d"), (INT)MaxSavedGames );
	}
	else if( ParseDeviceVerb(&Str,TEXT("STATUS"),Device) )
	{
		if( Device==0 )
			Ar.Logf( TEXT("%3.1f"), 0.f * 100.f );
		else
			Ar.Log( TEXT("NOT_INSERTED") );
	}
	else if( ParseDeviceVerb(&Str,TEXT("SPACE TOTAL"),Device) || ParseDeviceVerb(&Str,TEXT("SPACE FREE"),Device) )
		Ar.Logf( TEXT("%d"), Device==0 ? MaxDeviceBlocks : 0 );
	else if( ParseDeviceVerb(&Str,TEXT("SPACE SAVEGAME"),Device) )
		Ar.Logf( TEXT("%d"), (ClusterBytes(SaveFileSize) + ClusterBytes(ImageFileSize) + 2*ClusterSize) / BlockSize );
	else if( ParseDeviceVerb(&Str,TEXT("SPACE PROFILE"),Device) )
		Ar.Logf( TEXT("%d"), (ClusterBytes(ProfileFileSize) + ClusterBytes(ImageFileSize) + 2*ClusterSize) / BlockSize );
	else if( ParseDeviceVerb(&Str,TEXT("NAME"),Device) )
		Ar.Log( Device==0 ? TEXT("HARD_DISK") : TEXT("NOT_INSERTED") );
	else if( ParseDeviceVerb(&Str,TEXT("DRIVE_LETTER"),Device) )
		Ar.Log( Device==0 ? TEXT("U") : TEXT("") );
	else if( ParseDeviceVerb(&Str,TEXT("SETCURRENTDEVICE"),Device) )
	{
		if( Device==0 )
			CurrentDevice = Device;
		Ar.Log( Device==0 ? TEXT("1") : TEXT("0") );
	}
	else
		return ExecProfile( Str, Ar );
	return 1;
	unguard;
}

// TU 0x000a6af0: the PROFILE verbs (its CHECK_NAME, an echo, is shadowed by the Xbox's above).
UBOOL ULoadSaveManager::ExecProfile( const TCHAR* Str, FOutputDevice& Ar )
{
	guard(ULoadSaveManager::ExecProfile);
	if( !ParseCommand(&Str,TEXT("PROFILE")) )
		return 0;
	INT Device = 0, Value = 0;
	FString Name, Character, Face;
	if( ParseCommand(&Str,TEXT("LIST")) )
	{
		if( !Parse(Str,TEXT("DEVICE="),Device) || !Parse(Str,TEXT("UNIQUE="),Value) )
			return 0;
		Ar.Log( *ListProfiles(Value) );
	}
	else if( ParseCommand(&Str,TEXT("INUSE")) )
	{
		if( !Parse(Str,TEXT("DEVICE="),Device) || !Parse(Str,TEXT("NAME="),Name) )
			return 0;
		INT Index = FindProfile( Name );
		Ar.Logf( TEXT("%d"), Index>=0 ? IsProfileInUse(Index) : 0 );
	}
	else if( ParseCommand(&Str,TEXT("NEW")) )
	{
		if( !Parse(Str,TEXT("DEVICE="),Device) || !Parse(Str,TEXT("NAME="),Name)
		||	!Parse(Str,TEXT("CHARACTER="),Character) || !Parse(Str,TEXT("FACE="),Face) )
			return 0;
		Ar.Logf( TEXT("%d"), NewProfile(Name,Character,Face) );
	}
	else if( ParseCommand(&Str,TEXT("LOAD")) )
	{
		if( !Parse(Str,TEXT("DEVICE="),Device) || !Parse(Str,TEXT("NAME="),Name) )
			return 0;
		INT GamePadIndex = -1;
		if( !Parse(Str,TEXT("GAMEPADINDEX="),GamePadIndex) )
			GamePadIndex = -1;
		INT Index = FindProfile( Name );
		Ar.Logf( TEXT("%d"), Index>=0 ? LoadProfile(Index,GamePadIndex) : 0 );
	}
	else if( ParseCommand(&Str,TEXT("UPDATENAMED")) )
	{
		if( !Parse(Str,TEXT("NAME="),Name) )
			return 0;
		INT Index = FindProfile( Name );
		Ar.Logf( TEXT("%d"), Index>=0 ? SaveProfile(Index) : 0 );
	}
	else if( ParseCommand(&Str,TEXT("DELETE")) )
	{
		if( !Parse(Str,TEXT("DEVICE="),Device) || !Parse(Str,TEXT("NAME="),Name) || !Parse(Str,TEXT("CURRENT="),Value) )
			return 0;
		INT Index = FindProfile( Name );
		Ar.Logf( TEXT("%d"), Index>=0 ? DeleteProfile(Index,Value) : 0 );
	}
	else if( ParseCommand(&Str,TEXT("GETCURRENTPLAYER")) )
	{
		if( !Parse(Str,TEXT("DEVICE="),Device) )
			return 0;
		Ar.Log( *GetCurrentPlayer() );
	}
	else if( ParseCommand(&Str,TEXT("GETCURRENTCHARACTER")) )
	{
		if( !Parse(Str,TEXT("DEVICE="),Device) )
			return 0;
		Ar.Log( *GetCurrentCharacter() );
	}
	else if( ParseCommand(&Str,TEXT("GETCHARACTER")) )
	{
		if( !Parse(Str,TEXT("DEVICE="),Device) || !Parse(Str,TEXT("NAME="),Name) )
			return 0;
		INT Index = FindProfile( Name );
		Ar.Log( Index>=0 ? *GetProfileCharacter(Index) : TEXT("") );
	}
	else
		return 0;
	return 1;
	unguard;
}

// TU 0x0002d930: LOADSAVE <verb> ...; the reply is what the verb logs to Ar. A verb missing a key it needs is not
// handled.
UBOOL ULoadSaveManager::Exec( const TCHAR* Cmd, FOutputDevice& Ar )
{
	guard(ULoadSaveManager::Exec);
	const TCHAR* Str = Cmd;
	if( !ParseCommand(&Str,TEXT("LOADSAVE")) )
		return 0;
	GetManifest();
	return ExecDevice( Str, Ar );
	unguard;
}

/*-----------------------------------------------------------------------------
	The End.
-----------------------------------------------------------------------------*/
