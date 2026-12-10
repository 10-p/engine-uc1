//=============================================================================
// Copyright 2001 Digital Extremes - All Rights Reserved.
// Confidential.
//=============================================================================

#include "Engine.h"
#include "XGame.h"

#define MAX_NAME_SIZE (INT)(512)

#define DECO_TEXT_MAX_SIZE (INT)(16 * 1024)
#define DECO_TEXT_MAX_COLUMNS (INT)(128 - 1)
#define DECO_TEXT_EOL_MARKER '|'

// TCHARs read from the [Public] section of one file.
#define CACHE_SECTION_SIZE (INT)(0x8000)

// Record parameters start zeroed (their strings are FStringNoInit) because Stack.Step copies into them.
#define P_GET_RECORD(typ,var)     typ var; appMemzero( &var, sizeof(var) ); Stack.Step( Stack.Object, &var );
#define P_GET_RECORD_REF(typ,var) typ var##T; appMemzero( &var##T, sizeof(var##T) ); GPropAddr=0; Stack.Step( Stack.Object, &var##T ); if( GPropObject )GPropObject->NetDirty(GProperty); typ* var = GPropAddr ? (typ*)GPropAddr : &var##T;

/*-----------------------------------------------------------------------------
	DecoText.
-----------------------------------------------------------------------------*/

// TU 0x00210a10
static void ParseDecoText( UDecoText* DecoText, const TCHAR* Text, INT ColumnCount )
{
    guard( ParseDecoText );

    TCHAR Line[DECO_TEXT_MAX_COLUMNS + 1];

    const TCHAR* LineStart;
    const TCHAR* WordStart;
    const TCHAR* WordEnd;
    const TCHAR* PrevWordEnd;

    if( ColumnCount > DECO_TEXT_MAX_COLUMNS )
        ColumnCount = DECO_TEXT_MAX_COLUMNS;
    else if( ColumnCount <= 0 )
        return;

    LineStart = Text;
    WordStart = Text;
    WordEnd = Text;
    PrevWordEnd = Text;

    for(;;)
    {
        // Get the next word:

        while( appIsSpace( *WordEnd ) )
            WordEnd++;

        while( !appIsSpace( *WordEnd ) && ( *WordEnd != '\0' ) && ( *WordEnd != DECO_TEXT_EOL_MARKER ) )
            WordEnd++;

        if( (WordEnd - WordStart) > ColumnCount ) // The word itself is too long:
        {
            // Flush line so-far:
            if( (PrevWordEnd - LineStart) > 0 )
            {
                appStrncpy( Line, LineStart, PrevWordEnd - LineStart + 1 );
                Line[PrevWordEnd - LineStart] = '\0';
                new(DecoText->Rows)FString(Line);
            }

            // Flush the word:
            appStrncpy( Line, WordStart, WordEnd - WordStart + 1 );
            Line[WordEnd - WordStart] = '\0';
            new(DecoText->Rows)FString(Line);

            // Start a new line:

            while( appIsSpace( *WordEnd ) )
                WordEnd++;

            LineStart = WordEnd;
        }
        else if( ( WordEnd - LineStart ) > ColumnCount )
        {
            // Flush line so-far:
            if( (PrevWordEnd - LineStart) > 0 )
            {
                appStrncpy( Line, LineStart, PrevWordEnd - LineStart + 1 );
                Line[PrevWordEnd - LineStart] = '\0';
                new(DecoText->Rows)FString(Line);
            }

            WordEnd = PrevWordEnd;

            while( appIsSpace( *WordEnd ) )
                WordEnd++;

            // Start a new line:
            LineStart = WordEnd;
        }
        else if( ( *WordEnd == DECO_TEXT_EOL_MARKER ) || ( *WordEnd == '\0' ) )
        {
            // Flush line to word end:

            appStrncpy( Line, LineStart, WordEnd - LineStart + 1 );
            Line[WordEnd - LineStart] = '\0';
            new(DecoText->Rows)FString(Line);

            if( *WordEnd == '\0' )
                break;

            WordEnd++;

            // Start a new line:
            LineStart = WordEnd;
        }

        PrevWordEnd = WordEnd;
        WordStart = WordEnd;
        WordEnd = WordEnd;
    }

    unguard;
}

// TU 0x00210d60
UDecoText* UxUtil::LoadDecoText( const TCHAR* TextName, INT ColumnCount )
{
    guard( UxUtil::LoadDecoText );

    TCHAR PackageName[MAX_NAME_SIZE];
    TCHAR KeyName[MAX_NAME_SIZE];

    TCHAR FileNames[2][MAX_NAME_SIZE];

    TCHAR Buffer[DECO_TEXT_MAX_SIZE];
    const TCHAR *BufferP;

    const TCHAR* p;
    TCHAR* q;
    INT i;

    // A name outside the packages that carry [DecoText] sections is the text itself.
    if
    (
        appStrPrefix( TextName, TEXT("XMaps.") ) &&
        appStrPrefix( TextName, TEXT("XGame.") ) &&
        appStrPrefix( TextName, TEXT("XInterfaceDeco.") ) &&
        appStrPrefix( TextName, TEXT("XPlayers.") )
    )
    {
        BufferP = TextName;
    }
    else
    {
        // Parse out the package and key name from TextName

        p = TextName;
        q = PackageName;
        i = ARRAY_COUNT(PackageName) - 1;

        while( *p != '.' )
        {
            if( *p == '\0' )
                return( NULL );

            if( i <= 0 )
                return( NULL );

            *q = *p;

            p++;
            q++;
            i--;
        }

        *q = '\0';
        p++;

        appStrncpy( KeyName, p, ARRAY_COUNT(KeyName) );

        if( !appStrlen( KeyName ) )
            return( NULL );

        // Find the key; the texts of downloaded content are merged into the System files.

        appSprintf( FileNames[0], TEXT("%s.%s"), PackageName, UObject::GetLanguage() );
        appSprintf( FileNames[1], TEXT("%s.%s"), PackageName, TEXT("int") );

        if( !GConfig->GetString( TEXT("DecoText"), KeyName, Buffer, ARRAY_COUNT( Buffer), FileNames[0] ) &&
            !GConfig->GetString( TEXT("DecoText"), KeyName, Buffer, ARRAY_COUNT( Buffer), FileNames[1] ) )
            return( NULL );

        BufferP = Buffer;
    }

    UDecoText* DecoText = CastChecked<UDecoText>( UObject::StaticConstructObject( UDecoText::StaticClass(), UObject::GetTransientPackage(), NAME_None, RF_Public | RF_Transient ) );
    DecoText->TextName = TextName;

    ParseDecoText( DecoText, BufferP, ColumnCount );

    return( DecoText );

    unguard;
}

/*-----------------------------------------------------------------------------
	Record caches.
-----------------------------------------------------------------------------*/

// Built on first use and kept in the root set.
static UCacheGameTypes* GCacheGameTypes = NULL;
static UCacheMaps*      GCacheMaps      = NULL;
static UCachePlayers*   GCachePlayers   = NULL;
static UCacheWeapons*   GCacheWeapons   = NULL;
static UCacheMutators*  GCacheMutators  = NULL;

// File names sort case-insensitively, maps by LongName.
static inline INT Compare( const FString& A, const FString& B )
{
    return appStricmp( *A, *B );
}
static inline INT Compare( const FMapRecord& A, const FMapRecord& B )
{
    return appStricmp( *A.LongName, *B.LongName );
}

// The index of Value among the names of xUtil's enum EnumName, the name count when it is none of them.
// TU 0x002113d0
static BYTE FindEnumValue( const TCHAR* Value, const TCHAR* EnumName )
{
    guard(FindEnumValue);

    UEnum* Enum = FindObject<UEnum>( UxUtil::StaticClass(), EnumName );
    INT i = 0;
    if( Enum )
        for( ; i<Enum->Names.Num(); i++ )
            if( appStricmp( Value, *Enum->Names(i) ) == 0 )
                break;
    return i;

    unguard;
}

// TU 0x00212e00
static void CacheParseLine( UCacheGameTypes& Cache, const TCHAR* Key, const TCHAR* Value, const TCHAR* FileName )
{
    guard(CacheParseLine);

    if( appStricmp( Key, TEXT("GameType") ) != 0 )
        return;

    FGameTypeRecord Record;
    appMemzero( &Record, sizeof( Record ) );

    Parse( Value, TEXT("GameName="), Record.GameName );
    Parse( Value, TEXT("ClassName="), Record.ClassName );
    Parse( Value, TEXT("MapPrefix="), Record.MapPrefix );
    Parse( Value, TEXT("Acronym="), Record.Acronym );
    Parse( Value, TEXT("MapListType="), Record.MapListType );
    Parse( Value, TEXT("Screenshot="), Record.ScreenshotName );
    Parse( Value, TEXT("DecoTextName="), Record.DecoTextName );
    Parse( Value, TEXT("DefaultGoalScore="), Record.DefaultGoalScore );
    Parse( Value, TEXT("MinGoalScore="), Record.MinGoalScore );
    Parse( Value, TEXT("DefaultTimeLimit="), Record.DefaultTimeLimit );
    Parse( Value, TEXT("DefaultMaxLives="), Record.DefaultMaxLives );
    Parse( Value, TEXT("DefaultRemainingRounds="), Record.DefaultRemainingRounds );
    Parse( Value, TEXT("bTeamGame="), Record.bTeamGame );

    Cache.Records( Cache.Records.AddZeroed() ) = Record;

    unguard;
}

// The first record of a map file name is kept; MapIndex is the record's place in load order.
// TU 0x002132b0
static void CacheParseLine( UCacheMaps& Cache, const TCHAR* Key, const TCHAR* Value, const TCHAR* FileName )
{
    guard(CacheParseLine);

    if( appStricmp( Key, TEXT("Map") ) != 0 )
        return;

    TCHAR MapFilename[MAX_NAME_SIZE] = TEXT("");
    TCHAR LongName[MAX_NAME_SIZE] = TEXT("");
    TCHAR Screenshot[MAX_NAME_SIZE] = TEXT("");
    TCHAR Text[MAX_NAME_SIZE] = TEXT("");
    TCHAR Tmp[MAX_NAME_SIZE] = TEXT("");

    if( !Parse( Value, TEXT("Filename="), MapFilename, ARRAY_COUNT(MapFilename) ) )
        return;

    for( INT i=0; i<Cache.Records.Num(); i++ )
        if( appStricmp( *Cache.Records(i).Filename, MapFilename ) == 0 )
            return;

    if( !Parse( Value, TEXT("LongName="), LongName, ARRAY_COUNT(LongName) ) )
        appStrcpy( LongName, MapFilename );
    Parse( Value, TEXT("Screenshot="), Screenshot, ARRAY_COUNT(Screenshot) );
    if( !Parse( Value, TEXT("Text="), Text, ARRAY_COUNT(Text) ) )
        appStrcpy( Text, TEXT("XMaps.Default") );

    FMapRecord Record;
    appMemzero( &Record, sizeof( Record ) );

    Record.IdealPlayerCountMin    = Parse( Value, TEXT("IdealPlayerCountMin="), Tmp, ARRAY_COUNT(Tmp) ) ? appAtoi( Tmp ) : 0;
    Record.IdealPlayerCountMax    = Parse( Value, TEXT("IdealPlayerCountMax="), Tmp, ARRAY_COUNT(Tmp) ) ? appAtoi( Tmp ) : 0;
    Record.GoalScore              = Parse( Value, TEXT("GoalScore="), Tmp, ARRAY_COUNT(Tmp) ) ? appAtoi( Tmp ) : 5;
    Record.TimeLimit              = Parse( Value, TEXT("TimeLimit="), Tmp, ARRAY_COUNT(Tmp) ) ? appAtoi( Tmp ) : 20;
    Record.FragLimit              = Parse( Value, TEXT("FragLimit="), Tmp, ARRAY_COUNT(Tmp) ) ? appAtoi( Tmp ) : 0;
    Record.SinglePlayerTeamSize   = Parse( Value, TEXT("SinglePlayerTeamSize="), Tmp, ARRAY_COUNT(Tmp) ) ? appAtoi( Tmp ) : 0;
    Record.SinglePlayerDifficulty = Parse( Value, TEXT("SinglePlayerDifficulty="), Tmp, ARRAY_COUNT(Tmp) ) ? appAtoi( Tmp ) : 0;
    Record.bSinglePlayerMap       = Parse( Value, TEXT("SinglePlayerMap="), Tmp, ARRAY_COUNT(Tmp) ) ? appAtoi( Tmp ) : 0;
    Record.bSurvivalMap           = Parse( Value, TEXT("bSurvivalMap="), Tmp, ARRAY_COUNT(Tmp) ) ? appAtoi( Tmp ) : 0;

    Record.ScreenshotName = Screenshot;
    Record.TextName = Text;
    Record.LongName = LongName;
    Record.Filename = MapFilename;
    Record.MapIndex = Cache.Records.Num();

    Cache.Records( Cache.Records.AddZeroed() ) = Record;

    unguard;
}

// Source is the bit of the file's place in LeaguePlayerRecords (L1=0x01, L2=0x02, L3=0x04), 0x08 for any other file.
// TU 0x00213900
static void CacheParseLine( UCachePlayers& Cache, const TCHAR* Key, const TCHAR* Value, const TCHAR* FileName )
{
    guard(CacheParseLine);

    if( appStricmp( Key, TEXT("Player") ) != 0 )
        return;

    FPlayerRecord Record;
    appMemzero( &Record, sizeof( Record ) );

    TCHAR Tmp[MAX_NAME_SIZE];

    if( !Parse( Value, TEXT("DefaultName="), Tmp, ARRAY_COUNT(Tmp) ) )
        appStrcpy( Tmp, TEXT("Player") );
    Record.DefaultName = Tmp;

    if( Parse( Value, TEXT("Species="), Tmp, ARRAY_COUNT(Tmp) ) )
        Record.Species = FindEnumValue( Tmp, TEXT("ESpecies") );

    Parse( Value, TEXT("Mesh="), Record.MeshName );
    Parse( Value, TEXT("SkeletonMesh="), Record.SkeletonMeshName );
    Parse( Value, TEXT("BodySkin="), Record.BodySkinName );
    Parse( Value, TEXT("FaceSkin="), Record.FaceSkinName );
    Parse( Value, TEXT("SoundGroup="), Record.SoundGroupClassName );
    Parse( Value, TEXT("GibGroup="), Record.GibGroupClassName );
    Parse( Value, TEXT("Voice="), Record.VoiceClassName );

    // The affinity's own keys are looked up in the whole line.
    if( Parse( Value, TEXT("WepAffinity="), Tmp, ARRAY_COUNT(Tmp) ) )
    {
        Parse( Value, TEXT("WepString="), Record.WepAffinity.WepString );
        if( Parse( Value, TEXT("Type="), Tmp, ARRAY_COUNT(Tmp) ) )
            Record.WepAffinity.Type = FindEnumValue( Tmp, TEXT("EWepAffinityType") );
        if( Parse( Value, TEXT("Value="), Tmp, ARRAY_COUNT(Tmp) ) )
            Record.WepAffinity.Value = appAtof( Tmp );
    }

    Parse( Value, TEXT("Portrait="), Record.PortraitName );

    if( !Parse( Value, TEXT("Text="), Tmp, ARRAY_COUNT(Tmp) ) )
        appStrcpy( Tmp, TEXT("XPlayers.Default") );
    Record.TextName = Tmp;

    Parse( Value, TEXT("ClassName="), Record.ClassName );

    UxUtil* Defaults = CastChecked<UxUtil>( UxUtil::StaticClass()->GetDefaultObject() );
    INT League;
    for( League=0; League<ARRAY_COUNT(Defaults->LeaguePlayerRecords); League++ )
        if( appStricmp( *Defaults->LeaguePlayerRecords[League], FileName ) == 0 )
            break;
    Record.Source = 1 << League;

    INT Index = Cache.Records.AddZeroed();
    Record.RecordIndex = Index;
    Cache.Records( Index ) = Record;

    unguard;
}

// Priority and ExchangeFireModes are the player's settings, read from the weapon class's section of the user ini.
// TU 0x002127c0
static void CacheParseLine( UCacheWeapons& Cache, const TCHAR* Key, const TCHAR* Value, const TCHAR* FileName )
{
    guard(CacheParseLine);

    if( appStricmp( Key, TEXT("Weapon") ) != 0 )
        return;

    FWeaponRecord Record;
    appMemzero( &Record, sizeof( Record ) );

    Parse( Value, TEXT("WeaponClassName="), Record.WeaponClassName );
    Parse( Value, TEXT("FriendlyName="), Record.FriendlyName );
    Parse( Value, TEXT("AttachmentMeshName="), Record.AttachmentMeshName );
    Parse( Value, TEXT("AttachmentDrawScale="), Record.AttachmentDrawScale );
    Parse( Value, TEXT("PickupMeshName="), Record.PickupMeshName );

    FString Setting;
    GConfig->GetString( *Record.WeaponClassName, TEXT("Priority"), Setting, GUserIni );
    Record.Priority = appAtoi( *Setting );
    GConfig->GetString( *Record.WeaponClassName, TEXT("ExchangeFireModes"), Setting, GUserIni );
    Record.ExchangeFireModes = appAtoi( *Setting );

    Cache.Records( Cache.Records.AddZeroed() ) = Record;

    unguard;
}

// TU 0x00212970
static void CacheParseLine( UCacheMutators& Cache, const TCHAR* Key, const TCHAR* Value, const TCHAR* FileName )
{
    guard(CacheParseLine);

    if( appStricmp( Key, TEXT("Mutator") ) != 0 )
        return;

    FMutatorRecord Record;
    appMemzero( &Record, sizeof( Record ) );

    Parse( Value, TEXT("ClassName="), Record.ClassName );
    Parse( Value, TEXT("IconMaterialName="), Record.IconMaterialName );
    Parse( Value, TEXT("ConfigMenuClassName="), Record.ConfigMenuClassName );
    Parse( Value, TEXT("GroupName="), Record.GroupName );
    Parse( Value, TEXT("SinglePlayerOnly="), Record.SinglePlayerOnly );
    Parse( Value, TEXT("OnByDefault="), Record.OnByDefault );
    Parse( Value, TEXT("Description="), Record.Description );
    Parse( Value, TEXT("FriendlyName="), Record.FriendlyName );

    Cache.Records( Cache.Records.AddZeroed() ) = Record;

    unguard;
}

// Fills a cache from the [Public] section of every *.int file on GSys->Paths, read from the file's variant in the
// current language or else from the .int itself: one record per "Key=(...)" line the cache's parser accepts.
// The files are taken in name order (XPlayersL1, L2, L3: GetRandPlayerRecord's League 1 third relies on it).
// TU 0x002140e0 (game types; maps 0x00214730, players 0x00214d80, weapons 0x002153d0, mutators 0x00215a20)
template<class CacheClass> void CacheLoad( CacheClass& Cache )
{
    guard(CacheLoad);

    TCHAR Filename[1024];
    TCHAR IniName[1024];
    TArray<FString> Files;
    TArray<TCHAR> Section;
    FString Dir;

    DOUBLE Time = appSeconds();

    Section.Add( CACHE_SECTION_SIZE );
    TCHAR* Buffer = &Section(0);

    Cache.Records.Empty();

    for( INT i = 0; i < GSys->Paths.Num(); i++ )
    {
        appSprintf( Filename, TEXT("%s%s"), appBaseDir(), *GSys->Paths(i) );
        TCHAR* Wildcard = appStrstr( Filename, TEXT("*.") );

        if( !Wildcard )
            continue;

        appSprintf( Wildcard, TEXT("*.int") );

        Files = GFileManager->FindFiles( Filename, 1, 0 );
        if( Files.Num() )
            Sort( &Files(0), Files.Num() );

        // A path holding a drive letter names its files' directory; the others are read from the base directory.
        UBOOL HasDrive = appStrstr( Filename, TEXT(":") ) != NULL;
        if( HasDrive )
            Dir = FString( Filename ).LeftChop( 5 );

        for( INT j = 0; j < Files.Num(); j++ )
        {
            Files(j) = Files(j).LeftChop(4);
            appSprintf( IniName, TEXT("%s%s"), HasDrive ? *Dir : appBaseDir(), *Files(j) );

            TCHAR* Ext = IniName + appStrlen( IniName );
            appSprintf( Ext, TEXT(".%s"), UObject::GetLanguage() );

            if( !GConfig->GetSection( TEXT("Public"), Buffer, CACHE_SECTION_SIZE, IniName ) )
            {
                if( appStrcmp( UObject::GetLanguage(), TEXT("int") ) == 0 )
                    continue;

                appSprintf( Ext, TEXT(".int") );

                if( !GConfig->GetSection( TEXT("Public"), Buffer, CACHE_SECTION_SIZE, IniName ) )
                    continue;
            }

            TCHAR* Next;
            for( TCHAR* Key = Buffer; *Key; Key = Next )
            {
                Next = Key + appStrlen(Key) + 1;
                TCHAR* Value = appStrstr( Key, TEXT("=") );

                if( !Value )
                    continue;

                *Value++ = 0;
                if( *Value=='(' )
                    *Value++ = 0;
                if( *Value && Value[appStrlen(Value)-1]==')' )
                    Value[appStrlen(Value)-1] = 0;

                CacheParseLine( Cache, Key, Value, *Files(j) );
            }
        }
    }

    debugf( NAME_Log, TEXT("xUtil::CacheLoad %s (%f seconds)"), Cache.GetName(), appSeconds() - Time );

    unguard;
}

// A new cache in the root set, filled by CacheLoad.
// TU 0x00216590 (game types; maps 0x00216600, players 0x00216670, weapons 0x002166e0, mutators 0x00216750)
template<class CacheClass> CacheClass* CacheGet()
{
    guard(CacheGet);

    CacheClass* Cache = CastChecked<CacheClass>( UObject::StaticConstructObject( CacheClass::StaticClass(), UObject::GetTransientPackage(), NAME_None, RF_Public | RF_Transient ) );
    Cache->AddToRoot();
    CacheLoad( *Cache );

    return( Cache );

    unguard;
}

// Moves the records of files outside LeaguePlayerRecords (Source above 0x04) behind the others; only the moved
// records get a new RecordIndex.
// TU 0x00216070
static void MoveExtraPlayerRecords( UCachePlayers* Cache )
{
    guard(MoveExtraPlayerRecords);

    INT Count = Cache->Records.Num();
    for( INT i = 0; i < Count; i++ )
    {
        if( Cache->Records(i).Source > 4 )
        {
            FPlayerRecord Record = Cache->Records(i);
            Cache->Records.Remove( i, 1 );
            i--;
            Count--;
            Record.RecordIndex = Cache->Records.AddZeroed();
            Cache->Records( Record.RecordIndex ) = Record;
        }
    }

    unguard;
}

static UCacheGameTypes* GetGameTypeCache()
{
    if( !GCacheGameTypes )
        GCacheGameTypes = CacheGet<UCacheGameTypes>();
    return GCacheGameTypes;
}

// The maps are sorted by LongName. Downloaded content needs no extra path: its files are in System.
// TU 0x00216d80
static UCacheMaps* GetMapCache()
{
    if( !GCacheMaps )
    {
        GCacheMaps = CacheGet<UCacheMaps>();
        if( GCacheMaps->Records.Num() )
            Sort( &GCacheMaps->Records(0), GCacheMaps->Records.Num() );
    }
    return GCacheMaps;
}

// TU 0x00217400
static UCachePlayers* GetPlayerCache()
{
    if( !GCachePlayers )
    {
        GCachePlayers = CacheGet<UCachePlayers>();
        MoveExtraPlayerRecords( GCachePlayers );
    }
    return GCachePlayers;
}

static UCacheWeapons* GetWeaponCache()
{
    if( !GCacheWeapons )
        GCacheWeapons = CacheGet<UCacheWeapons>();
    return GCacheWeapons;
}

static UCacheMutators* GetMutatorCache()
{
    if( !GCacheMutators )
        GCacheMutators = CacheGet<UCacheMutators>();
    return GCacheMutators;
}

// Copies Source into Dest, or an empty record when Source is NULL.
template<class T> static void CopyRecord( T* Dest, const T* Source )
{
    if( Source )
    {
        *Dest = *Source;
    }
    else
    {
        T Empty;
        appMemzero( &Empty, sizeof( Empty ) );
        *Dest = Empty;
    }
}

// A record's screenshot by name, MapThumbnails.ShotDefault when that fails and bDefault is set.
static UMaterial* LoadScreenshot( const FString& Name, UBOOL bDefault )
{
    UMaterial* Screenshot = Cast<UMaterial>( UObject::StaticLoadObject( UMaterial::StaticClass(), NULL, *Name, NULL, LOAD_NoWarn, NULL ) );
    if( !Screenshot && bDefault )
        Screenshot = Cast<UMaterial>( UObject::StaticLoadObject( UMaterial::StaticClass(), NULL, TEXT("MapThumbnails.ShotDefault"), NULL, 0, NULL ) );
    return Screenshot;
}

// The number of differences between two characters' meshes, body skins and voices; a species difference counts 5.
// TU 0x00210550
static INT PlayerRecordDistance( const FPlayerRecord& Loaded, const FPlayerRecord& Record )
{
    INT Distance = 0;
    if( appStricmp( *Record.BodySkinName, *Loaded.BodySkinName ) != 0 )
        Distance++;
    if( appStricmp( *Record.SkeletonMeshName, *Loaded.SkeletonMeshName ) != 0 )
        Distance++;
    if( appStricmp( *Record.MeshName, *Loaded.MeshName ) != 0 )
        Distance++;
    if( appStricmp( *Record.VoiceClassName, *Loaded.VoiceClassName ) != 0 )
        Distance++;
    if( Record.Species != Loaded.Species )
        Distance += 5;
    return Distance;
}

// Gives the cached record the look and voice of an already loaded one.
// TU 0x00211770
static void SubstitutePlayerRecord( FPlayerRecord& Record, const FPlayerRecord& Loaded )
{
    Record.BodySkinName = Loaded.BodySkinName;
    Record.FaceSkinName = Loaded.FaceSkinName;
    Record.SkeletonMeshName = Loaded.SkeletonMeshName;
    Record.MeshName = Loaded.MeshName;
    Record.VoiceClassName = Loaded.VoiceClassName;
}

// TU 0x002118f0
static FWeaponRecord* FindCachedWeaponRecord( const FString& WeaponName )
{
    for( INT i = 0; i < GCacheWeapons->Records.Num(); i++ )
        if( appStricmp( *WeaponName, *GCacheWeapons->Records(i).WeaponClassName ) == 0 )
            return &GCacheWeapons->Records(i);
    return NULL;
}

/*-----------------------------------------------------------------------------
	UxUtil.
-----------------------------------------------------------------------------*/

// The weapon and mutator records carry localised names: a language change rebuilds them on next use.
// TU 0x00210050
void UxUtil::LanguageChange()
{
    guard(UxUtil::LanguageChange);

    if( GCacheWeapons )
    {
        GCacheWeapons->RemoveFromRoot();
        delete GCacheWeapons;
    }
    GCacheWeapons = NULL;

    if( GCacheMutators )
    {
        GCacheMutators->RemoveFromRoot();
        delete GCacheMutators;
    }
    GCacheMutators = NULL;

    unguard;
}

// TU 0x002167c0
void UxUtil::execGetGameTypeList( FFrame& Stack, RESULT_DECL )
{
    guard(UxUtil::execGetGameTypeList);

    P_GET_TARRAY_REF( GameTypeRecords, FGameTypeRecord );
    P_FINISH;

    UCacheGameTypes* Cache = GetGameTypeCache();

    for( INT i = 0; i < Cache->Records.Num(); i++ )
        if( !Cache->Records(i).Screenshot )
            Cache->Records(i).Screenshot = LoadScreenshot( Cache->Records(i).ScreenshotName, 1 );

    *GameTypeRecords = Cache->Records;

    unguard;
}

// GameTypeName is the game type's class name.
// TU 0x00216a30
void UxUtil::execGetGameTypeRecord( FFrame& Stack, RESULT_DECL )
{
    guard(UxUtil::execGetGameTypeRecord);

    P_GET_RECORD_REF( FGameTypeRecord, Record );
    P_GET_STR( GameTypeName );
    P_GET_UBOOL_OPTX( LoadResources, 1 );
    P_FINISH;

    UCacheGameTypes* Cache = GetGameTypeCache();

    FGameTypeRecord* Found = NULL;
    for( INT i = 0; i < Cache->Records.Num() && !Found; i++ )
        if( appStricmp( *Cache->Records(i).ClassName, *GameTypeName ) == 0 )
            Found = &Cache->Records(i);

    if( Found && LoadResources && !Found->Screenshot )
        Found->Screenshot = LoadScreenshot( Found->ScreenshotName, 1 );

    CopyRecord( Record, Found );

    unguard;
}

// TU 0x00216d80
void UxUtil::execGetMapList( FFrame& Stack, RESULT_DECL )
{
    guard(UxUtil::execGetMapList);

    P_GET_TARRAY_REF( MapRecords, FMapRecord );
    P_GET_STR_OPTX( FileNamePrefix, TEXT("") );
    P_GET_UBOOL_OPTX( SinglePlayerOnly, 0 );
    P_GET_INT_OPTX( MapIndex, -1 );
    P_FINISH;

    UCacheMaps* Cache = GetMapCache();
    INT PrefixLen = FileNamePrefix.Len();

    MapRecords->Empty();

    for( INT i = 0; i < Cache->Records.Num(); i++ )
    {
        FMapRecord& MapRecord = Cache->Records(i);

        if( MapIndex >= 0 && MapRecord.MapIndex != MapIndex )
            continue;
        if( PrefixLen && appStrnicmp( *MapRecord.Filename, *FileNamePrefix, PrefixLen ) != 0 )
            continue;
        if( SinglePlayerOnly && !MapRecord.bSinglePlayerMap )
            continue;

        if( !MapRecord.Screenshot )
            MapRecord.Screenshot = LoadScreenshot( MapRecord.ScreenshotName, 0 );

        (*MapRecords)( MapRecords->AddZeroed() ) = MapRecord;
    }

    unguard;
}

// MapName is the map's file name.
// TU 0x002170a0
void UxUtil::execGetMapRecord( FFrame& Stack, RESULT_DECL )
{
    guard(UxUtil::execGetMapRecord);

    P_GET_RECORD_REF( FMapRecord, Record );
    P_GET_STR( MapName );
    P_GET_UBOOL_OPTX( LoadResources, 1 );
    P_FINISH;

    UCacheMaps* Cache = GetMapCache();

    FMapRecord* Found = NULL;
    for( INT i = 0; i < Cache->Records.Num() && !Found; i++ )
        if( appStricmp( *Cache->Records(i).Filename, *MapName ) == 0 )
            Found = &Cache->Records(i);

    if( Found && LoadResources && !Found->Screenshot )
        Found->Screenshot = LoadScreenshot( Found->ScreenshotName, 1 );

    CopyRecord( Record, Found );

    unguard;
}

// TU 0x00217400
void UxUtil::execGetPlayerList( FFrame& Stack, RESULT_DECL )
{
    guard(UxUtil::execGetPlayerList);

    P_GET_TARRAY_REF( PlayerRecords, FPlayerRecord );
    P_FINISH;

    *PlayerRecords = GetPlayerCache()->Records;

    unguard;
}

// An index outside the list gives an empty record.
// TU 0x00217880
void UxUtil::execGetPlayerRecord( FFrame& Stack, RESULT_DECL )
{
    guard(UxUtil::execGetPlayerRecord);

    P_GET_INT( Index );
    P_FINISH;

    UCachePlayers* Cache = GetPlayerCache();

    CopyRecord( (FPlayerRecord*)Result, Cache->Records.IsValidIndex(Index) ? &Cache->Records(Index) : NULL );

    unguard;
}

// bL1Only draws from the first third of the list, the League 1 records.
// TU 0x002179b0
void UxUtil::execGetRandPlayerRecord( FFrame& Stack, RESULT_DECL )
{
    guard(UxUtil::execGetRandPlayerRecord);

    P_GET_UBOOL_OPTX( bL1Only, 0 );
    P_FINISH;

    UCachePlayers* Cache = GetPlayerCache();

    if( Cache->Records.Num() == 0 )
    {
        CopyRecord( (FPlayerRecord*)Result, (FPlayerRecord*)NULL );
        return;
    }

    INT Count = Cache->Records.Num();
    if( bL1Only )
        Count /= 3;

    CopyRecord( (FPlayerRecord*)Result, &Cache->Records( appRand() % Max( Count, 1 ) ) );

    unguard;
}

// TU 0x00217b00
void UxUtil::execFindPlayerRecord( FFrame& Stack, RESULT_DECL )
{
    guard(UxUtil::execFindPlayerRecord);

    P_GET_STR( CharName );
    P_FINISH;

    UCachePlayers* Cache = GetPlayerCache();

    FPlayerRecord* Found = NULL;
    for( INT i = 0; i < Cache->Records.Num() && !Found; i++ )
        if( appStricmp( *CharName, *Cache->Records(i).DefaultName ) == 0 )
            Found = &Cache->Records(i);

    CopyRecord( (FPlayerRecord*)Result, Found );

    unguard;
}

// Keeps the number of distinct characters a level loads within Info.MaxLoadedPlayerRecords. A record not loaded yet
// outside a profile game is either added to Info.LoadedPlayerRecords or, when the slots are full or must stay free for
// the species not loaded yet, given the look of the closest loaded record (the first at the smallest distance; the
// cached record changes). The TU returns the empty record for an empty cache only and reads any other index
// unchecked; here every index out of range gets it.
// TU 0x002174f0
void UxUtil::execCheckLoadLimits( FFrame& Stack, RESULT_DECL )
{
    guard(UxUtil::execCheckLoadLimits);

    P_GET_OBJECT( ALevelInfo, Info );
    P_GET_INT( Index );
    P_FINISH;

    UCachePlayers* Cache = GetPlayerCache();

    if( !Cache->Records.IsValidIndex(Index) )	// TU 0x002175bc
    {
        CopyRecord( (FPlayerRecord*)Result, (FPlayerRecord*)NULL );
        return;
    }

    FPlayerRecord& Record = Cache->Records(Index);
    UBOOL bProfileGame = Info && Info->Game && Info->Game->CurrentGameProfile;

    if( Info && !Record.bLoaded && !bProfileGame )
    {
        INT SpeciesCount[6] = { 0, 0, 0, 0, 0, 0 };
        INT Closest = Index;
        INT ClosestDistance = 9999;

        for( INT i = 0; i < Info->LoadedPlayerRecords.Num(); i++ )
        {
            INT LoadedIndex = Info->LoadedPlayerRecords(i);
            const FPlayerRecord& Loaded = Cache->Records(LoadedIndex);

            SpeciesCount[ Min<INT>( Loaded.Species, 5 ) ]++;

            INT Distance = PlayerRecordDistance( Loaded, Record );
            if( Distance < ClosestDistance )
            {
                ClosestDistance = Distance;
                Closest = LoadedIndex;
            }
        }

        // TU 0x002176fe
        if( Info->NumLoadedPlayerRecords == Info->MaxLoadedPlayerRecords )
        {
            SubstitutePlayerRecord( Record, Cache->Records(Closest) );
        }
        else
        {
            UBOOL bSpeciesLoaded = 0;
            UBOOL bAllSpeciesLoaded = 1;
            INT MissingSpecies = 0;

            for( INT Species = 0; Species < 6; Species++ )
            {
                if( SpeciesCount[Species] )
                {
                    if( Record.Species == Species )
                        bSpeciesLoaded = 1;
                }
                else
                {
                    MissingSpecies++;
                    bAllSpeciesLoaded = 0;
                }
            }

            // TU 0x002177c5
            if( !bAllSpeciesLoaded && bSpeciesLoaded && Info->MaxLoadedPlayerRecords - Info->NumLoadedPlayerRecords <= MissingSpecies )
            {
                SubstitutePlayerRecord( Record, Cache->Records(Closest) );
            }
            else
            {
                Info->LoadedPlayerRecords.AddItem( Record.RecordIndex );
                Info->NumLoadedPlayerRecords++;
            }
        }
    }

    CopyRecord( (FPlayerRecord*)Result, &Record );

    unguard;
}

// TU 0x00217cd0
void UxUtil::execLoadPlayerRecordResources( FFrame& Stack, RESULT_DECL )
{
    guard(UxUtil::execLoadPlayerRecordResources);

    P_GET_INT( Index );
    P_FINISH;

    UCachePlayers* Cache = GetPlayerCache();

    if( !Cache->Records.IsValidIndex(Index) )
        return;

    FPlayerRecord& Record = Cache->Records(Index);

    if( Record.bLoaded )
        return;

    UObject::StaticLoadObject( UMesh::StaticClass(), NULL, *Record.MeshName, NULL, 0, NULL );
    if( Record.SkeletonMeshName.Len() > 0 )
        UObject::StaticLoadObject( UMesh::StaticClass(), NULL, *Record.SkeletonMeshName, NULL, 0, NULL );
    UObject::StaticLoadObject( UMaterial::StaticClass(), NULL, *Record.BodySkinName, NULL, 0, NULL );
    UObject::StaticLoadObject( UMaterial::StaticClass(), NULL, *Record.FaceSkinName, NULL, 0, NULL );
    UObject::StaticLoadObject( UClass::StaticClass(), NULL, *Record.SoundGroupClassName, NULL, 0, NULL );
    UObject::StaticLoadObject( UClass::StaticClass(), NULL, *Record.GibGroupClassName, NULL, 0, NULL );
    UObject::StaticLoadObject( UClass::StaticClass(), NULL, *Record.VoiceClassName, NULL, 0, NULL );
    UObject::StaticLoadObject( UClass::StaticClass(), NULL, *Record.WepAffinity.WepString, NULL, 0, NULL );

    Record.bLoaded = 1;

    unguard;
}

// TU 0x00217fd0
void UxUtil::execGetWeaponList( FFrame& Stack, RESULT_DECL )
{
    guard(UxUtil::execGetWeaponList);

    P_GET_TARRAY_REF( WeaponRecords, FWeaponRecord );
    P_FINISH;

    *WeaponRecords = GetWeaponCache()->Records;

    unguard;
}

// WeaponName is the weapon's class name.
// TU 0x002180b0
void UxUtil::execFindWeaponRecord( FFrame& Stack, RESULT_DECL )
{
    guard(UxUtil::execFindWeaponRecord);

    P_GET_STR( WeaponName );
    P_FINISH;

    GetWeaponCache();

    CopyRecord( (FWeaponRecord*)Result, FindCachedWeaponRecord( WeaponName ) );

    unguard;
}

// Stores the record in the weapon cache, when built, and its Priority and ExchangeFireModes in the user ini.
// TU 0x00211a00
void UxUtil::execUpdateWeaponRecord( FFrame& Stack, RESULT_DECL )
{
    guard(UxUtil::execUpdateWeaponRecord);

    P_GET_RECORD( FWeaponRecord, Record );
    P_FINISH;

    FWeaponRecord* Cached = GCacheWeapons ? FindCachedWeaponRecord( Record.WeaponClassName ) : NULL;
    if( Cached )
        *Cached = Record;

    TCHAR Setting[1024];

    appSprintf( Setting, TEXT("%i"), Record.Priority );
    GConfig->SetString( *Record.WeaponClassName, TEXT("Priority"), Setting, GUserIni );

    appSprintf( Setting, TEXT("%i"), Record.ExchangeFireModes );
    GConfig->SetString( *Record.WeaponClassName, TEXT("ExchangeFireModes"), Setting, GUserIni );

    unguard;
}

// TU 0x002181d0
void UxUtil::execGetMutatorList( FFrame& Stack, RESULT_DECL )
{
    guard(UxUtil::execGetMutatorList);

    P_GET_TARRAY_REF( MutatorRecords, FMutatorRecord );
    P_FINISH;

    *MutatorRecords = GetMutatorCache()->Records;

    unguard;
}

// Inside |X| < Ratio*Limit the miss is squeezed into [0, Inner] (a hit); beyond, it is stretched so Limit stays Limit.
// TU 0x002100b0
static FLOAT AutoAimRemap( FLOAT X, FLOAT Inner, FLOAT Ratio, FLOAT Limit )
{
    FLOAT Zone = Ratio * Limit;
    if( Abs(X) < Zone )
        return X / Zone * Inner;
    FLOAT Scale = (Limit - Inner) / (Limit - Zone);
    return X >= 0.f ? (X - Zone) * Scale + Inner : -((-X - Zone) * Scale + Inner);
}

// The aim assist: where the fire line crosses the target's vertical plane, a miss within maxHoffset/maxVoffset of
// aimSpot is pulled into the target's collision cylinder: newAim becomes a direction from start. Otherwise newAim is
// aimSpot and the result false.
// TU 0x00210120
void UxUtil::execCorrectAutoAim( FFrame& Stack, RESULT_DECL )
{
    guard(UxUtil::execCorrectAutoAim);

    P_GET_VECTOR_REF( NewAim );
    P_GET_VECTOR( Start );
    P_GET_VECTOR( FireDir );
    P_GET_OBJECT( APawn, Target );
    P_GET_VECTOR( AimSpot );
    P_GET_FLOAT( MaxHOffset );
    P_GET_FLOAT( MaxVOffset );
    P_GET_FLOAT( HitOffsetRatio );
    P_FINISH;

    if( !Target )
    {
        *NewAim = AimSpot;
        *(DWORD*)Result = 0;
        return;
    }

    FVector Right = FireDir ^ FVector(0.f,0.f,1.f);
    FLOAT Radius = Target->CollisionRadius;
    FLOAT Height = Target->CollisionHeight;
    FVector Location = Target->Location;

    FPlane Plane( Location, Location + FVector(0.f,0.f,1.f) * Height, Location + Right * Radius );
    FVector Cross = FLinePlaneIntersection( Start, Start + FireDir, Plane );
    FVector Miss = Cross - AimSpot;
    FLOAT HMiss = Miss | Right;
    FLOAT VMiss = Miss | FVector(0.f,0.f,1.f);

    if( Abs(HMiss) > MaxHOffset || Abs(VMiss) > MaxVOffset )
    {
        *NewAim = AimSpot;
        *(DWORD*)Result = 0;
        return;
    }

    FLOAT HAim = AutoAimRemap( HMiss, Radius, HitOffsetRatio, MaxHOffset );
    FLOAT VAim = AutoAimRemap( VMiss, Height, HitOffsetRatio, MaxVOffset );

    *NewAim = AimSpot + Right * HAim + FVector(0.f,0.f,1.f) * VAim - Start;
    *(DWORD*)Result = 1;

    unguard;
}

// Reads the player's name and character from iniFileName's [DefaultPlayer] section and the config of the
// PlayerController, its PlayerInput and its viewport's input from that file.
// TU 0x00216170
void UxUtil::execLoadUserINI( FFrame& Stack, RESULT_DECL )
{
    guard(UxUtil::execLoadUserINI);

    P_GET_OBJECT( APlayerController, PC );
    P_GET_STR( IniFileName );
    P_GET_STR_REF( PlayerName );
    P_GET_STR_REF( CharacterName );
    P_FINISH;

    *(DWORD*)Result = 0;

    if( !PC || !PC->PlayerInput )
        return;

    UViewport* Viewport = Cast<UViewport>( PC->Player );
    if( !Viewport || !Viewport->Input )
        return;

    FURL URL( NULL );
    URL.LoadURLConfig( TEXT("DefaultPlayer"), *IniFileName );
    *PlayerName = URL.GetOption( TEXT("Name="), TEXT("") );
    *CharacterName = URL.GetOption( TEXT("Character="), TEXT("") );

    PC->LoadConfig( 0, NULL, *IniFileName );
    PC->PlayerInput->LoadConfig( 0, NULL, *IniFileName );
    Viewport->Input->LoadConfig( 0, NULL, *IniFileName );

    *(DWORD*)Result = 1;

    unguard;
}

/*-----------------------------------------------------------------------------
	UCacheUpdater.
-----------------------------------------------------------------------------*/

// Created does no native work: the call only finishes its empty parameter list.
// TU 0x00208360
void UCacheUpdater::execCreated( FFrame& Stack, RESULT_DECL )
{
    guard(UCacheUpdater::execCreated);

    P_FINISH;

    unguard;
}
