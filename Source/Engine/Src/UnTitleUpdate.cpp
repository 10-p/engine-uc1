/*=============================================================================
	UnTitleUpdate.cpp: the changes UC1's Xbox Live Title Update made to the disc 1.0 game's native code.

	[Engine.GameEngine] TitleUpdate=True (the default) runs them, False runs the disc 1.0 XBE's behaviour. Here:
	the switch, the per-map exploit fixes, the game's bot-count and team-balance hooks, TEAMS UNBALANCED, the
	team a player without one joins, the weapon, projectile and flag fixes, the auto-aim tag of a System Link host
	and the join reservations. The hooks in the engine's own functions (MoveActor, FindSpot, the reach tests, the
	net handshake) carry their addresses where they are.

	The Xbox started the game afresh for every map, so the Title Update's function statics lived for one map; here
	they are reset when a level loads.
=============================================================================*/

#include "EnginePrivate.h"
#include "UnNet.h"

UBOOL GTitleUpdate = 1;

void UC1ReadTitleUpdateSwitch()
{
	guard(UC1ReadTitleUpdateSwitch);
	UBOOL Value = 1;
	GConfig->GetBool( TEXT("Engine.GameEngine"), TEXT("TitleUpdate"), Value );
	GTitleUpdate = Value;
	debugf( NAME_Log, TEXT("Title Update: %s"), GTitleUpdate ? TEXT("on") : TEXT("off (disc 1.0 behaviour)") );
	unguard;
}

/*-----------------------------------------------------------------------------
	Per-map state.
-----------------------------------------------------------------------------*/

// What the Title Update kept in function statics.
static struct FTitleUpdateMapState
{
	UBOOL	bTooManyBotsIdeal;		// TU 0x00529880
	INT		TooManyBotsIdeal;		// TU 0x00529884
	UBOOL	bNeedPlayersIdeal;		// TU 0x00529888
	INT		NeedPlayersIdeal;		// TU 0x0052988c
	FLOAT	TeamsCountTime;			// TU 0x00529ac4
	INT		RedCount;				// TU 0x00529ac0
	INT		BlueCount;				// TU 0x00529abc
	UBOOL	bShowTeamsUnbalanced;	// TU 0x00529ab8
	FLOAT	TeamsUnbalancedTime;	// TU 0x00529ab4
} GTUMap;

/*-----------------------------------------------------------------------------
	Map exploit fixes (TU 0x000f1800).
-----------------------------------------------------------------------------*/

// The first actor named Name gets a copy: a StaticMeshActor with its mesh and skins, spawned at the origin and moved
// to Location (TU 0x000f15f0).
static void CloneStaticMesh( ULevel* Level, const TCHAR* Name, FVector Location, FRotator Rotation, FVector Scale3D, UBOOL bHidden )
{
	guard(CloneStaticMesh);
	for( INT i=0; i<Level->Actors.Num(); i++ )
	{
		AActor* Source = Level->Actors(i);
		if( !Source || appStricmp( Source->GetName(), Name ) )
			continue;
		AActor* Clone = Level->SpawnActor( AStaticMeshActor::StaticClass() );
		if( !Clone )
			return;
		Clone->StaticMesh = Source->StaticMesh;
		Clone->Skins = Source->Skins;
		Clone->DrawScale = 1.f;
		Clone->SetDrawScale3D( Scale3D );
		FCheckResult Hit(1.f);
		Level->MoveActor( Clone, Location, Rotation, Hit );
		Clone->bHidden = bHidden;
		Clone->bNoDelete = 1;
		debugf( NAME_Log, TEXT("Title Update: %s copied to %s at (%g,%g,%g) scale (%g,%g,%g)%s"), Name, Clone->GetName(),
			Clone->Location.X, Clone->Location.Y, Clone->Location.Z, Scale3D.X, Scale3D.Y, Scale3D.Z, bHidden ? TEXT(" hidden") : TEXT("") );
		return;
	}
	unguard;
}

// An invisible cylinder that blocks players and actors (TU 0x000f1a4d, 0x000f2139).
static void SpawnBlocker( ULevel* Level, FLOAT Radius, FLOAT Height, FVector Location )
{
	guard(SpawnBlocker);
	AActor* Blocker = Level->SpawnActor( ATrigger::StaticClass() );
	if( !Blocker )
		return;
	Blocker->bUseCylinderCollision = 1;
	Blocker->bHidden = 1;
	Blocker->CollisionHeight = Height;
	Blocker->CollisionRadius = Radius;
	Blocker->bCollideWorld = 0;
	Blocker->bCollideActors = 1;
	Blocker->bBlockActors = 1;
	Blocker->bBlockPlayers = 1;
	Level->FarMoveActor( Blocker, Location, 0, 1, 0 );
	debugf( NAME_Log, TEXT("Title Update: blocker %s radius %g height %g at (%g,%g,%g)"), Blocker->GetName(), Radius, Height,
		Blocker->Location.X, Blocker->Location.Y, Blocker->Location.Z );
	unguard;
}

static void SetKillZ( ULevel* Level, FLOAT KillZ, INT KillZType )
{
	ALevelInfo* Info = Level->GetLevelInfo();
	Info->KillZ = KillZ;
	if( KillZType >= 0 )
		Info->KillZType = KillZType;
	debugf( NAME_Log, TEXT("Title Update: KillZ %g, KillZType %i"), Info->KillZ, Info->KillZType );
}

// The fixes of 14 maps' exploits, found by the level's name, and a crush damage of 1 for every mover that had none,
// so a player who holds a lift or a door takes damage (TU 0x000f1800, from 0x000f339c; the disc's 0x000f1b60 has no
// such call).
static void ApplyMapFixes( ULevel* Level )
{
	guard(ApplyMapFixes);
	// SpawnActor refuses a class whose default is static: StaticMeshActor's is cleared around the edits.
	AActor* StaticMeshDefault = AStaticMeshActor::StaticClass()->GetDefaultActor();
	StaticMeshDefault->bStatic = 0;
	FString Name = Level->GetFullName();
	if( Name == TEXT("Level CTF-OtarosRun.MyLevel") )
	{
		CloneStaticMesh( Level, TEXT("StaticMeshActor66"), FVector(-2626,3601,-1726), FRotator(0,0,0), FVector(1,1,1), 1 );		// TU 0x000f18ee
		CloneStaticMesh( Level, TEXT("StaticMeshActor66"), FVector(3008,-3998,-1645), FRotator(0,11264,6144), FVector(1,1,1), 1 );	// TU 0x000f1977
	}
	else if( Name == TEXT("Level CTF-Smote.MyLevel") )
	{
		CloneStaticMesh( Level, TEXT("StaticMeshActor752"), FVector(-5203,-5358,1869), FRotator(0,0,0), FVector(2,8,3), 1 );		// TU 0x000f1a20
	}
	else if( Name == TEXT("Level CTF-LostFaith.MyLevel") )
	{
		SpawnBlocker( Level, 2048.f, 64.f, FVector(-2296,426,1555) );																// TU 0x000f1a97
		CloneStaticMesh( Level, TEXT("StaticMeshActor14"), FVector(-865,-3697,1218), FRotator(-6144,27648,-15360), FVector(1,1,1), 0 );	// TU 0x000f1bb9
		CloneStaticMesh( Level, TEXT("StaticMeshActor14"), FVector(4204,3026,1218), FRotator(-6144,37888,-15360), FVector(1,1,1), 0 );	// TU 0x000f1c45
	}
	else if( Name == TEXT("Level BR-Endagra.MyLevel") )
	{
		CloneStaticMesh( Level, TEXT("StaticMeshActor684"), FVector(-9858,13199,300), FRotator(0,18432,0), FVector(1,1.25f,1.75f), 1 );	// TU 0x000f1cf1
		CloneStaticMesh( Level, TEXT("StaticMeshActor684"), FVector(6740,5667,-418), FRotator(0,43008,0), FVector(1,0.5f,0.5f), 1 );	// TU 0x000f1d77
		// Two teleporters get a smaller radius, written without moving them in the collision hash (TU 0x000f1dee).
		for( INT i=0; i<Level->Actors.Num(); i++ )
		{
			AActor* Actor = Level->Actors(i);
			if( Actor && (!appStricmp( Actor->GetName(), TEXT("Teleporter2") ) || !appStricmp( Actor->GetName(), TEXT("Teleporter8") )) )
			{
				Actor->CollisionRadius = 70.f;
				debugf( NAME_Log, TEXT("Title Update: %s CollisionRadius 70"), Actor->GetName() );
			}
		}
	}
	else if( Name == TEXT("Level BR-EyeOfJahan.MyLevel") )
	{
		// The Title Update tests for this map and changes nothing (TU 0x000f1e25).
	}
	else if( Name == TEXT("Level BR-Anubis.MyLevel") )
	{
		CloneStaticMesh( Level, TEXT("StaticMeshActor169"), FVector(-8942,-9646,1052), FRotator(0,0,16384), FVector(7,1,1.35f), 1 );	// TU 0x000f1ecd
	}
	else if( Name == TEXT("Level BR-Disclosure.MyLevel") )
	{
		CloneStaticMesh( Level, TEXT("StaticMeshActor1717"), FVector(4264,912,1098), FRotator(-32768,0,0), FVector(5.35f,9,5), 0 );	// TU 0x000f1f7a
		CloneStaticMesh( Level, TEXT("StaticMeshActor1717"), FVector(4264,-547,1098), FRotator(-32768,0,0), FVector(5.35f,9,5), 0 );	// TU 0x000f1fff
	}
	else if( Name == TEXT("Level CTF-Geothermal.MyLevel") )
	{
		CloneStaticMesh( Level, TEXT("StaticMeshActor22"), FVector(-2144,-6105,720), FRotator(0,0,0), FVector(1.5f,0.5f,1.5f), 0 );	// TU 0x000f20a7
		CloneStaticMesh( Level, TEXT("StaticMeshActor22"), FVector(880,-807,720), FRotator(0,0,0), FVector(1.5f,0.5f,1.5f), 0 );		// TU 0x000f2129
	}
	else if( Name == TEXT("Level DM-Asbestos.MyLevel") )
	{
		SpawnBlocker( Level, 1500.f, 100.f, FVector(455,3931,1743) );																// TU 0x000f21a0
	}
	else if( Name == TEXT("Level BR-Kalendra.MyLevel") )
	{
		SetKillZ( Level, -100.f, KILLZ_Suicide );																					// TU 0x000f226e
		CloneStaticMesh( Level, TEXT("StaticMeshActor163"), FVector(-66,-21,1056), FRotator(0,0,0), FVector(1,1,1), 0 );			// TU 0x000f2307
	}
	else if( Name == TEXT("Level CTF-Maul.MyLevel") )
	{
		SetKillZ( Level, -2600.f, KILLZ_Suicide );																					// TU 0x000f233f
		CloneStaticMesh( Level, TEXT("StaticMeshActor5"), FVector(-1584,1728,-1708), FRotator(0,0,0), FVector(1,1,1), 0 );			// TU 0x000f23d8
	}
	else if( Name == TEXT("Level BR-Adrift.MyLevel") )
	{
		SetKillZ( Level, -1600.f, -1 );																							// TU 0x000f2446
		CloneStaticMesh( Level, TEXT("StaticMeshActor347"), FVector(165,-1355,640), FRotator(0,-81920,16384), FVector(2,1,1), 1 );	// TU 0x000f249e
	}
	else if( Name == TEXT("Level CTF-Orbital2.MyLevel") )
	{
		CloneStaticMesh( Level, TEXT("StaticMeshActor814"), FVector(1.2f,14035,145), FRotator(16384,0,0), FVector(7,7,7), 1 );		// TU 0x000f2546
		CloneStaticMesh( Level, TEXT("StaticMeshActor814"), FVector(2.2f,-993,145), FRotator(16384,0,0), FVector(7,7,7), 1 );		// TU 0x000f25cc
	}
	else if( Name == TEXT("Level DM-Inferno.MyLevel") )
	{
		CloneStaticMesh( Level, TEXT("StaticMeshActor48"), FVector(479,-3635,-778), FRotator(0,11264,-12288), FVector(30,33,10), 1 );	// TU 0x000f267b
		CloneStaticMesh( Level, TEXT("StaticMeshActor48"), FVector(-136,-1834,-465), FRotator(-24,-16404,-10792), FVector(7,12.6f,7), 1 );	// TU 0x000f2707
		// An occlusion volume shrinks (TU 0x000f2776).
		for( INT i=0; i<Level->Actors.Num(); i++ )
		{
			AActor* Actor = Level->Actors(i);
			if( Actor && !appStricmp( Actor->GetName(), TEXT("AntiPortalActor7") ) )
			{
				Actor->SetDrawScale3D( FVector(0.7f,1,1) );
				debugf( NAME_Log, TEXT("Title Update: %s DrawScale3D (0.7,1,1)"), Actor->GetName() );
			}
		}
	}
	StaticMeshDefault->bStatic = 1;

	// TU 0x000f27c5..0x000f2818.
	INT Movers = 0;
	for( INT i=0; i<Level->Actors.Num(); i++ )
	{
		AMover* Mover = Level->Actors(i) ? Level->Actors(i)->GetAMover() : NULL;
		if( Mover && Mover->EncroachDamage == 0 )
		{
			Mover->EncroachDamage = 1;
			Movers++;
		}
	}
	if( Movers )
		debugf( NAME_Log, TEXT("Title Update: %i mover(s) EncroachDamage 0 -> 1"), Movers );
	unguard;
}

void UC1TitleUpdateLevelLoaded( ULevel* Level )
{
	guard(UC1TitleUpdateLevelLoaded);
	appMemzero( &GTUMap, sizeof(GTUMap) );
	if( GTitleUpdate && Level && !GIsEditor )
		ApplyMapFixes( Level );
	unguard;
}

/*-----------------------------------------------------------------------------
	The game's bot count and team balance (TU 0x0017dd10).
-----------------------------------------------------------------------------*/

// The number of players the game fills with bots: DeathMatch.GetMinPlayers in C++, or none when the URL says
// bAutoNumBots=False (TU 0x001011d0). The Xbox read the option from the command line, which was the map's URL.
static INT IdealPlayers( ALevelInfo* Level, AGameInfo* Game )
{
	if( Game->CurrentGameProfile )
		return Level->SinglePlayerTeamSize * 2;
	if( Level->XLevel )
	{
		FString URL = Level->XLevel->URL.String();
		const TCHAR* Option = appStrfind( *URL, TEXT("bAutoNumBots=") );
		if( Option && !appStrnicmp( Option + appStrlen(TEXT("bAutoNumBots=")), TEXT("False"), 5 ) )
		{
			debugf( NAME_Log, TEXT("Title Update: %s adds no bots (bAutoNumBots=False)"), Game->GetName() );
			return 0;
		}
	}
	INT Ideal = (Level->IdealPlayerCountMin + Level->IdealPlayerCountMax) / 2;
	if( Game->bTeamGame && (Ideal & 1) )
		Ideal++;
	if( Ideal < 2 )
		Ideal = 2;
	Ideal = Min( Ideal, Game->MaxPlayers );
	debugf( NAME_Log, TEXT("Title Update: %s fills to %i player(s) (map %i-%i, MaxPlayers %i)"), Game->GetName(), Ideal,
		Level->IdealPlayerCountMin, Level->IdealPlayerCountMax, Game->MaxPlayers );
	return Ideal;
}

// Replaces TeamGame.TooManyBots: a bot goes when the game has more players than its ideal count and the bot's team
// is the bigger one (TU 0x00101280). The Xbox reads the teams without checking them.
static UBOOL TooManyBots( AController* C )
{
	if( !C || !C->PlayerReplicationInfo )
		return 0;
	ALevelInfo* Level = C->Level;
	AGameInfo* Game = Level ? Level->Game : NULL;
	if( !Game || Game->CurrentGameProfile )
		return 0;
	AGameReplicationInfo* GRI = Game->GameReplicationInfo;
	if( !GRI )
		return 0;
	ATeamInfo* Mine = C->PlayerReplicationInfo->Team;
	ATeamInfo* Other = Mine == GRI->Teams[0] ? GRI->Teams[1] : GRI->Teams[0];
	if( !GTUMap.bTooManyBotsIdeal )
	{
		GTUMap.TooManyBotsIdeal = IdealPlayers( Level, Game );
		GTUMap.bTooManyBotsIdeal = 1;
	}
	if( Game->NumBots + Game->NumPlayers <= GTUMap.TooManyBotsIdeal || !Mine || !Other || Mine->Size <= Other->Size )
		return 0;
	debugf( NAME_Log, TEXT("Title Update: %s is one bot too many (team %i, %i/%i)"), *C->PlayerReplicationInfo->PlayerName,
		Mine->TeamIndex, Mine->Size, Other->Size );
	return 1;
}

// Replaces DeathMatch.NeedPlayers: the game wants a bot while it has fewer players than its ideal count, a lone
// player counted in a standalone game (TU 0x00101380).
static UBOOL NeedPlayers( AGameInfo* Game )
{
	if( !Game || !Game->Level )
		return 0;
	if( !GTUMap.bNeedPlayersIdeal )
	{
		GTUMap.NeedPlayersIdeal = IdealPlayers( Game->Level, Game );
		GTUMap.bNeedPlayersIdeal = 1;
	}
	if( Game->Level->NetMode != NM_Standalone )
		return Game->NumBots + Game->NumPlayers < GTUMap.NeedPlayersIdeal;
	return Game->NumBots + Max( 1, Game->NumPlayers ) < GTUMap.NeedPlayersIdeal;
}

// When no bot is wanted and the teams differ by two or more, every bot of the bigger team that carries no flag dies
// (it then leaves through TooManyBots when it restarts); nothing while some bot is already one too many
// (TU 0x00104530).
static void BalanceTeams( AGameInfo* Game )
{
	if( !Game || !Game->Level )
		return;
	INT Count[2] = { 0, 0 };
	for( AController* C = Game->Level->ControllerList; C; C = C->nextController )
		if( C->PlayerReplicationInfo && C->PlayerReplicationInfo->Team )
		{
			INT Team = C->PlayerReplicationInfo->Team->TeamIndex;
			if( Team == 0 || Team == 1 )
				Count[Team]++;
			if( !C->GetAPlayerController() && TooManyBots( C ) )
				return;
		}
	if( Abs( Count[0] - Count[1] ) < 2 )
		return;
	INT Bigger = Count[0] < Count[1] ? 1 : 0;
	static FName NAME_Died( TEXT("Died"), FNAME_Keep );
	for( AController* C = Game->Level->ControllerList; C; C = C->nextController )
	{
		APlayerReplicationInfo* PRI = C->PlayerReplicationInfo;
		if( C->GetAPlayerController() || !PRI || !PRI->Team || PRI->Team->TeamIndex != Bigger || PRI->HasFlag )
			continue;
		if( !C->Pawn )
			return;
		debugf( NAME_Log, TEXT("Title Update: teams %i/%i, %s dies to balance them"), Count[0], Count[1], *PRI->PlayerName );
		struct { AController* Killer; UClass* DamageType; FVector HitLocation; } Parms;
		Parms.Killer = NULL;
		Parms.DamageType = ADamageType::StaticClass();
		Parms.HitLocation = C->Pawn->Location;
		UFunction* Died = C->Pawn->FindFunction( NAME_Died );
		if( Died )
			C->Pawn->ProcessEvent( Died, &Parms );
	}
}

// A copy of UObject::CallFunction that runs the Title Update's rules instead of TeamGame.TooManyBots and
// DeathMatch.NeedPlayers (outside the tutorial and the ending scene), sets the ending scene's EndMessageCounter to 2
// before its NextState, and tags the beacon text of a host without auto-aim (TU 0x0017dd10; the disc's AGameInfo
// inherits UObject::CallFunction, disc 0x0005ba50).
void AGameInfo::CallFunction( FFrame& Stack, RESULT_DECL, UFunction* Function )
{
	guard(AGameInfo::CallFunction);
	enum { HOOK_None, HOOK_TooManyBots, HOOK_NeedPlayers, HOOK_BeaconText };
	INT Hook = HOOK_None;
	if( GTitleUpdate && !Function->iNative && !(Function->FunctionFlags & FUNC_Native) )
	{
		static FName NAME_xEndScene( TEXT("xEndScene"), FNAME_Keep ), NAME_NextState( TEXT("NextState"), FNAME_Keep ),
			NAME_TooManyBots( TEXT("TooManyBots"), FNAME_Keep ), NAME_NeedPlayers( TEXT("NeedPlayers"), FNAME_Keep ),
			NAME_TeamGame( TEXT("TeamGame"), FNAME_Keep ), NAME_DeathMatch( TEXT("DeathMatch"), FNAME_Keep ),
			NAME_xTutGame( TEXT("xTutGame"), FNAME_Keep ), NAME_GetBeaconText( TEXT("GetBeaconText"), FNAME_Keep );
		FName ClassName = GetClass()->GetFName();
		FName FunctionName = Function->GetFName();
		if( Function->PropertiesSize == 0 )
		{
			// TU 0x0017de2b
			if( ClassName == NAME_xEndScene && FunctionName == NAME_NextState )
				if( UIntProperty* Counter = FindField<UIntProperty>( GetClass(), TEXT("EndMessageCounter") ) )
					*(INT*)((BYTE*)this + Counter->Offset) = 2;
		}
		else if( FunctionName == NAME_TooManyBots )
		{
			// TU 0x0017dee9
			if( Function->GetOuter()->GetFName() == NAME_TeamGame && ClassName != NAME_xEndScene )
				Hook = HOOK_TooManyBots;
		}
		else if( FunctionName == NAME_NeedPlayers )
		{
			// TU 0x0017df4c
			if( Function->GetOuter()->GetFName() == NAME_DeathMatch && ClassName != NAME_xTutGame && ClassName != NAME_xEndScene )
				Hook = HOOK_NeedPlayers;
		}
		else if( FunctionName == NAME_GetBeaconText )
			Hook = HOOK_BeaconText;
	}
	if( Hook == HOOK_None )
	{
		Super::CallFunction( Stack, Result, Function );
		return;
	}
	if( Hook == HOOK_BeaconText )
	{
		Super::CallFunction( Stack, Result, Function );
		*(FString*)Result = UC1TitleUpdateBeaconText( this, *(FString*)Result );
		return;
	}

	// The parameters are evaluated as the call would; the native rule gives the result.
	BYTE* Frame = (BYTE*)appAlloca( Function->PropertiesSize );
	appMemzero( Frame, Function->PropertiesSize );
	struct { UProperty* Property; BYTE* PropAddr; } Outs[MAX_FUNC_PARMS], *Out = Outs;
	for( UProperty* Property=(UProperty*)Function->Children; *Stack.Code!=EX_EndFunctionParms; Property=(UProperty*)Property->Next )
	{
		GPropAddr = NULL;
		GPropObject = NULL;
		Stack.Step( Stack.Object, Frame + Property->Offset );
		if( (Property->PropertyFlags & CPF_OutParm) && GPropAddr )
		{
			Out->PropAddr = GPropAddr;
			Out->Property = Property;
			Out++;
			if( GPropObject )
				GPropObject->NetDirty( GProperty );
		}
	}
	Stack.Code++;
	if( *Stack.Code == EX_DebugInfo )
		Stack.Step( Stack.Object, NULL );

	if( Hook == HOOK_TooManyBots )
	{
		// TU 0x0017e0da: the first parameter is the bot.
		*(UBOOL*)Result = TooManyBots( *(AController**)(Frame + ((UProperty*)Function->Children)->Offset) );
	}
	else
	{
		// TU 0x0017e0fe; the Xbox passes the calling object, which is the game itself in every UC1 call.
		UBOOL Need = NeedPlayers( this );
		if( !Need )
			BalanceTeams( this );
		*(UBOOL*)Result = Need;
	}

	while( --Out >= Outs )
		Out->Property->CopyCompleteValue( Out->PropAddr, Frame + Out->Property->Offset );
	for( UProperty* Destruct=Function->ConstructorLink; Destruct; Destruct=Destruct->ConstructorLinkNext )
		Destruct->DestroyValue( Frame + Destruct->Offset );
	unguard;
}

// The Title Update named an Xbox Live match NoAA-<host> when the host's player has auto-aim off; auto-aim is the
// server's setting for every player (TU 0x000237af, in the Live session attributes 0x000235d0; disc 0x00022ce0 has
// none). System Link has no session name: the host's name in the beacon text carries the tag instead.
FString UC1TitleUpdateBeaconText( AGameInfo* Game, const FString& BeaconText )
{
	guard(UC1TitleUpdateBeaconText);
	if( !GTitleUpdate || !Game || !Game->XLevel || !Game->XLevel->Engine )
		return BeaconText;
	UClient* Client = Game->XLevel->Engine->Client;
	APlayerController* PC = Client && Client->Viewports.Num() ? Client->Viewports(0)->Actor : NULL;
	INT Quote = BeaconText.InStr( TEXT("\"") );
	if( !PC || PC->bAutoAim || Quote < 0 )
		return BeaconText;
	return BeaconText.Left( Quote+1 ) + TEXT("NoAA-") + BeaconText.Mid( Quote+1 );
	unguard;
}

/*-----------------------------------------------------------------------------
	Multisampling (TU 0x001e1870; disc 0x001df1c0).
-----------------------------------------------------------------------------*/

// Both sticks clicked during a movie (TU 0x0002fbdf) make the boot append -FSAA to the engine's command line
// (TU 0x000398c3), and the relaunches keep it.
UBOOL GMovieFSAA = 0;

// The disc multisamples every client and never a listen or dedicated server (disc 0x001df1e3); the Title Update
// multisamples only with -FSAA (TU 0x001e18a0, 0x001e1939), here also when the ini asks for it.
INT UC1MultisampleCount( INT Configured )
{
	guard(UC1MultisampleCount);
	const TCHAR* CmdLine = appCmdLine();
	UBOOL bServer = appStrfind( CmdLine, TEXT("?LISTEN") ) || ParseParam( CmdLine, TEXT("SERVER") );
	UBOOL bFSAA = GMovieFSAA || ParseParam( CmdLine, TEXT("FSAA") );
	if( Configured > 1 || bServer || (GTitleUpdate && !bFSAA) )
		return Configured;
	return 2;
	unguard;
}

/*-----------------------------------------------------------------------------
	A joining player's team (TU 0x00106899).
-----------------------------------------------------------------------------*/

// A login that asks for no team (Team=255 or none) gets the team with fewer human players, red on a tie; the disc
// leaves it to the game (disc 0x001046a0).
void UC1TitleUpdatePickTeam( ULevel* Level, FURL& LoginURL )
{
	guard(UC1TitleUpdatePickTeam);
	if( appStrncmp( LoginURL.GetOption( TEXT("Team="), TEXT("255") ), TEXT("255"), 3 ) )
		return;
	INT Count[2] = { 0, 0 };
	for( AController* C = Level->GetLevelInfo()->ControllerList; C; C = C->nextController )
		if( C->GetAPlayerController() && C->PlayerReplicationInfo && C->PlayerReplicationInfo->Team )
		{
			INT Team = C->PlayerReplicationInfo->Team->TeamIndex;
			if( Team == 0 || Team == 1 )
				Count[Team]++;
		}
	LoginURL.AddOption( Count[0] > Count[1] ? TEXT("Team=1") : TEXT("Team=0") );
	unguard;
}

/*-----------------------------------------------------------------------------
	Weapons, projectiles and flags.
-----------------------------------------------------------------------------*/

// The weapon's script property of that name, looked up once per class.
template<class T> static T* WeaponProperty( AWeapon* Weapon, const TCHAR* Name, UClass*& CachedClass, T*& Cached )
{
	if( Weapon->GetClass() != CachedClass )
	{
		CachedClass = Weapon->GetClass();
		Cached = FindField<T>( CachedClass, Name );
	}
	return Cached;
}

// The Link Gun's link count never goes below zero, and a Rocket Launcher firing faster than normal loses its lock
// (TU 0x0010afb0; disc 0x00108270 has neither). The weapons are told apart by their BarIndex: 6 is the Link Gun,
// 9 the Rocket Launcher.
void UC1TitleUpdateWeaponTick( AWeapon* Weapon )
{
	guard(UC1TitleUpdateWeaponTick);
	if( Weapon->BarIndex == 6 )
	{
		static UClass* LinksClass = NULL;
		static UIntProperty* Links = NULL;
		if( WeaponProperty( Weapon, TEXT("Links"), LinksClass, Links ) )
		{
			INT& Value = *(INT*)((BYTE*)Weapon + Links->Offset);
			if( Value < 0 )
				Value = 0;
		}
	}
	APawn* Instigator = Weapon->Instigator;
	if( Weapon->BarIndex == 9 && Instigator && !Instigator->bDeleteMe && Instigator->Controller && !Instigator->Controller->bDeleteMe
	&&	Instigator->Weapon == Weapon && Weapon->FireRateAtten < 1.f && Weapon->FireMode[0] && Weapon->FireMode[0]->bIsFiring )
	{
		static UClass* BreakClass = NULL, *LockedClass = NULL;
		static UBoolProperty* BreakLock = NULL, *LockedOn = NULL;
		if( WeaponProperty( Weapon, TEXT("bBreakLock"), BreakClass, BreakLock )
		&&	(*(BITFIELD*)((BYTE*)Weapon + BreakLock->Offset) & BreakLock->BitMask)
		&&	WeaponProperty( Weapon, TEXT("bLockedOn"), LockedClass, LockedOn ) )
			*(BITFIELD*)((BYTE*)Weapon + LockedOn->Offset) &= ~LockedOn->BitMask;
	}
	unguard;
}

// A translocator beacon that comes to rest on a player is destroyed (TU 0x00101450; the disc's AProjectile inherits
// AActor::setPhysics).
void AProjectile::setPhysics( BYTE NewPhysics, AActor* NewFloor, FVector NewFloorV )
{
	guard(AProjectile::setPhysics);
	AActor::setPhysics( NewPhysics, NewFloor, NewFloorV );
	static FName NAME_TransBeacon( TEXT("TransBeacon"), FNAME_Keep );
	if( GTitleUpdate && Role == ROLE_Authority && Physics == PHYS_None && GetClass()->GetFName() == NAME_TransBeacon
	&&	Base && Base->IsA( APawn::StaticClass() ) )
		LifeSpan = 0.01f;
	unguard;
}

// When a game object is sent home but ends in another state (a flag touched at its base on the way), it stays
// visible and its base's flag stays hidden (TU 0x001055b0; the disc's ADecoration inherits UObject::GotoState). The
// Xbox does not check the HomeBase.
EGotoState ADecoration::GotoState( FName NewState )
{
	guard(ADecoration::GotoState);
	static FName NAME_Home( TEXT("Home"), FNAME_Keep );
	EGotoState Result = Super::GotoState( NewState );
	FStateFrame* Frame = GetStateFrame();
	if( GTitleUpdate && Role == ROLE_Authority && (NewState == NAME_Auto || NewState == NAME_Home)
	&&	Frame && Frame->StateNode
	&&	Frame->StateNode->GetFName() != NAME_Auto && Frame->StateNode->GetFName() != NAME_Home )
	{
		UObjectProperty* Property = FindField<UObjectProperty>( GetClass(), TEXT("HomeBase") );
		if( Property )
		{
			AActor* HomeBase = Cast<AActor>( *(UObject**)((BYTE*)this + Property->Offset) );
			bHidden = 0;
			if( HomeBase )
				HomeBase->bHidden = 1;
		}
	}
	return Result;
	unguard;
}

/*-----------------------------------------------------------------------------
	TEAMS UNBALANCED (TU 0x001534f7..0x00153804, 0x000efa61..0x000efb66).
-----------------------------------------------------------------------------*/

// The notice in the game's language; the Xbox has it for these five only.
static const TCHAR* TeamsUnbalancedText()
{
	const TCHAR* Language = UObject::GetLanguage();
	if( !appStricmp( Language, TEXT("int") ) ) return TEXT("TEAMS UNBALANCED");
	if( !appStricmp( Language, TEXT("frt") ) ) return TEXT("EQUIPES D\u00C9S\u00C9QUILIBR\u00C9ES");
	if( !appStricmp( Language, TEXT("det") ) ) return TEXT("VERSCHIEDEN GRO\u00DFE TEAMS");
	if( !appStricmp( Language, TEXT("itt") ) ) return TEXT("SQUADRE SBILANCIATE");
	if( !appStricmp( Language, TEXT("est") ) ) return TEXT("EQUIPOS DESCOMPENSADOS");
	return NULL;
}

// The Xbox drew in a 640x480 frame: positions and text scales grow with the window.
static FLOAT FrameScale( UViewport* Viewport )
{
	INT FrameX, FrameY;
	Viewport->GetFrameSize( FrameX, FrameY );
	return FrameY > 0 ? FrameY / 480.f : 1.f;
}

// In a networked team game, the players of both teams (bots too) are counted every 3 seconds, every frame while
// the scoreboard is up; when the counts change and differ, a yellow notice shows below the screen's centre for 10
// seconds, not over the scoreboard or the personal stats nor to a spectator (TU 0x001534f7, after the HUD's
// PostRender in FPlayerSceneNode::Render; disc 0x00150530 has none).
void UC1DrawTeamsUnbalanced( FPlayerSceneNode* Node, UViewport* Viewport )
{
	guard(UC1DrawTeamsUnbalanced);
	APlayerController* PC = Viewport->Actor;
	AHUD* HUD = PC ? PC->myHUD : NULL;
	if( !GTitleUpdate || !HUD || HUD->bHideHUD )
		return;
	ALevelInfo* Level = PC->Level;
	AGameReplicationInfo* GRI = PC->GameReplicationInfo;
	if( !Level || (Level->NetMode != NM_ListenServer && Level->NetMode != NM_Client) || !GRI || !GRI->bTeamGame )
		return;
	if( GTUMap.TeamsCountTime + 3.f < Level->TimeSeconds || HUD->bShowScoreBoard )
	{
		GTUMap.TeamsCountTime = Level->TimeSeconds;
		INT Red = 0, Blue = 0;
		for( INT i=0; i<GRI->PRIArray.Num(); i++ )
		{
			APlayerReplicationInfo* PRI = GRI->PRIArray(i);
			if( PRI && PRI->Team )
			{
				if( PRI->Team->TeamIndex == 0 )
					Red++;
				else if( PRI->Team->TeamIndex == 1 )
					Blue++;
			}
		}
		if( Red != GTUMap.RedCount || Blue != GTUMap.BlueCount )
		{
			GTUMap.RedCount = Red;
			GTUMap.BlueCount = Blue;
			GTUMap.bShowTeamsUnbalanced = Red != Blue;
			debugf( NAME_Log, TEXT("Title Update: teams %i/%i%s"), Red, Blue, Red != Blue ? TEXT(", TEAMS UNBALANCED shown") : TEXT("") );
		}
	}
	Node->TeamsUnbalanced = GTUMap.RedCount != GTUMap.BlueCount;
	Node->TeamsUnbalancedText = TeamsUnbalancedText();
	if( !GTUMap.bShowTeamsUnbalanced || HUD->bShowScoreBoard || HUD->bShowPersonalStats || !Node->TeamsUnbalancedText )
		return;
	UBOOL bDraw = 1;
	if( GTUMap.TeamsUnbalancedTime == 0.f )
		GTUMap.TeamsUnbalancedTime = Level->TimeSeconds;
	else if( GTUMap.TeamsUnbalancedTime + 10.f < Level->TimeSeconds )
	{
		GTUMap.TeamsUnbalancedTime = 0.f;
		GTUMap.bShowTeamsUnbalanced = 0;
		bDraw = 0;
	}
	UCanvas* Canvas = Viewport->Canvas;
	FLOAT Scale = 1.15f * FrameScale( Viewport );
	INT XL = 0, YL = 0;
	Canvas->ClippedStrLen( Canvas->SmallFont, Scale, Scale, XL, YL, Node->TeamsUnbalancedText );
	Canvas->CurX = (Viewport->SizeX - XL) / 2;
	Canvas->CurY = (Viewport->SizeY - YL) / 2 + appRound( 32.f * FrameScale( Viewport ) );
	Canvas->Color = FColor( 255, 255, 0, 200 );
	if( bDraw && PC->PlayerReplicationInfo && !PC->PlayerReplicationInfo->bIsSpectator )
		Canvas->ClippedPrint( Canvas->SmallFont, Scale, Scale, 0, Node->TeamsUnbalancedText );
	if( Canvas->pCanvasUtil )
		Canvas->pCanvasUtil->Flush();
	unguard;
}

// While the counts differ and the scoreboard is up, the notice shows in white at the top right over a full-screen
// menu (TU 0x000efa61, in UGameEngine::Draw; disc 0x000eecb0 has none).
void UC1DrawTeamsUnbalancedOverMenu( FPlayerSceneNode* Node, UViewport* Viewport )
{
	guard(UC1DrawTeamsUnbalancedOverMenu);
	APlayerController* PC = Viewport->Actor;
	if( !GTitleUpdate || !Node->TeamsUnbalanced || !Node->TeamsUnbalancedText || !PC || !PC->myHUD || !PC->myHUD->bShowScoreBoard )
		return;
	UCanvas* Canvas = Viewport->Canvas;
	if( Canvas->pCanvasUtil )
		Canvas->pCanvasUtil->Flush();
	Canvas->Style = STY_Alpha;
	FLOAT Scale = 1.3f * FrameScale( Viewport );
	INT XL = 0, YL = 0;
	Canvas->ClippedStrLen( Canvas->SmallFont, Scale, Scale, XL, YL, Node->TeamsUnbalancedText );
	Canvas->CurX = Viewport->SizeX - XL - appRound( 45.f * FrameScale( Viewport ) );
	Canvas->CurY = 43.f * FrameScale( Viewport );
	Canvas->Color = FColor( 255, 255, 255, 255 );
	Canvas->ClippedPrint( Canvas->SmallFont, Scale, Scale, 0, Node->TeamsUnbalancedText );
	if( Canvas->pCanvasUtil )
		Canvas->pCanvasUtil->Flush();
	unguard;
}

/*-----------------------------------------------------------------------------
	Join reservations: server.
-----------------------------------------------------------------------------*/

// Whether a reservation finds the server full: the script's GameInfo.AtCapacity with the outstanding reservations
// taken from MaxPlayers (TU 0x0010cea0).
UBOOL ULevel::IsFullForReservation( UBOOL bSpectator, UBOOL bInvited )
{
	guard(ULevel::IsFullForReservation);
	AGameInfo* Game = GetLevelInfo()->Game;
	if( !Game )
		return 1;
	if( bSpectator )
		return Game->NumSpectators >= Game->MaxSpectators && (GetLevelInfo()->NetMode != NM_ListenServer || Game->NumPlayers > 0);
	INT Capacity = Game->MaxPlayers - Reservations.Num();
	INT PrivateFilled = Min( Game->NumInvitedPlayers, Game->NumReservedSlots );
	INT PublicFree = Capacity - (Game->NumReservedSlots + (Game->NumPlayers - PrivateFilled));
	if( bInvited )
		return Game->NumReservedSlots - PrivateFilled <= 0 && PublicFree <= 0;
	return PublicFree <= 0;
	unguard;
}

// TU 0x0010cfc0: the first reservation of that gamertag, compared case-sensitively.
void ULevel::RemoveReservation( const FString& Gamertag )
{
	guard(ULevel::RemoveReservation);
	if( !Gamertag.Len() )
		return;
	for( INT i=0; i<Reservations.Num(); i++ )
		if( appStrncmp( Reservations(i).Gamertag, *Gamertag, 128 ) == 0 )
		{
			debugf( NAME_DevNet, TEXT("Reservation of %s removed"), *Gamertag );
			Reservations.Remove( i );
			return;
		}
	unguard;
}

// Keeps a slot for 45 seconds, unless the server is full; a request without a gamertag is always accepted and
// keeps nothing (TU 0x0010d610).
UBOOL ULevel::AddReservation( const FString& Gamertag, UBOOL bSpectator, UBOOL bInvited )
{
	guard(ULevel::AddReservation);
	if( !Gamertag.Len() )
		return 1;
	RemoveReservation( Gamertag );
	if( IsFullForReservation( bSpectator, bInvited ) )
	{
		debugf( NAME_DevNet, TEXT("Reservation of %s refused: server full"), *Gamertag );
		return 0;
	}
	FUC1Reservation& Reservation = Reservations( Reservations.Add() );
	appStrncpy( Reservation.Gamertag, *Gamertag, ARRAY_COUNT(Reservation.Gamertag) );
	Reservation.TimeLeft = 45.f;
	debugf( NAME_DevNet, TEXT("Reservation of %s kept for 45 s"), *Gamertag );
	return 1;
	unguard;
}

// TU 0x0010cf40, first in ULevel::TickNetServer.
void ULevel::ExpireReservations( FLOAT DeltaSeconds )
{
	guard(ULevel::ExpireReservations);
	for( INT i=0; i<Reservations.Num(); i++ )
	{
		Reservations(i).TimeLeft -= DeltaSeconds;
		if( Reservations(i).TimeLeft <= 0.f )
			Reservations.Remove( i-- );
	}
	unguard;
}

/*-----------------------------------------------------------------------------
	Join reservations: client.
-----------------------------------------------------------------------------*/

// The client's reservation step (TU 0x005297e0 state, 0x005297e4 timer, 0x005297e8 probe level).
enum { RESERVE_Idle, RESERVE_Waiting, RESERVE_Proceed, RESERVE_Rejected };
static INT GReservationState = RESERVE_Idle;
static FLOAT GReservationTimer = 0.f;
static UNetPendingLevel* GReservationLevel = NULL;

// TU 0x000ee1c0 (SERVER_FULL).
void UC1JoinReservationRejected()
{
	if( GReservationState == RESERVE_Waiting )
		GReservationState = RESERVE_Rejected;
}

// TU 0x000ee1e0 (OK_TO_JOIN, a server that takes no reservations, a URL that needs none).
void UC1JoinReservationAccepted()
{
	if( GReservationState == RESERVE_Waiting || GReservationState == RESERVE_Idle )
		GReservationState = RESERVE_Proceed;
}

// Closes the probe connection as UGameEngine::CancelPending closes a pending level (TU 0x000f9d70, 0x000f9f7b).
static void CloseReservationLevel()
{
	if( GReservationLevel )
	{
		UNetDriver* Driver = GReservationLevel->NetDriver;
		if( Driver && Driver->ServerConnection && Driver->ServerConnection->Channels[0] )
		{
			Driver->ServerConnection->Channels[0]->Close();
			Driver->ServerConnection->FlushNet();
		}
		delete GReservationLevel;
	}
	GReservationLevel = NULL;
}

// Opens a probe connection to the server the player travels to, which asks for a slot: GETMAPFILE, then
// RESERVE GAMERTAG="<tag>" SPECTATOR=<0|1> INVITED=<0|1> (TU 0x000f5d70). A local URL, or one that follows the
// server (XTRAVEL), needs none. The Xbox binds the probe to local port 2000 and, when the probe cannot start, never
// travels; here the probe takes any port and a probe that cannot start lets the travel go ahead.
static void BeginReservation( UGameEngine* Engine )
{
	guard(BeginReservation);
	if( GReservationLevel )
		return;
	UClient* Client = Engine->Client;
	if( !Client || !Client->Viewports.Num() || Client->Viewports(0)->TravelURL == TEXT("") )
		return;
	UViewport* Viewport = Client->Viewports(0);
	FURL URL( &Engine->LastURL, *Viewport->TravelURL, (ETravelType)Viewport->TravelType );
	if( URL.HasOption( TEXT("XTRAVEL") ) || URL.IsLocalInternal() )
	{
		UC1JoinReservationAccepted();
		return;
	}
	FString Gamertag;
	if( Viewport->Actor )
		Gamertag = Viewport->Actor->Gamertag;
	UBOOL bSpectator = FString( URL.GetOption( TEXT("SpectatorOnly="), TEXT("") ) ) == TEXT("true");
	UBOOL bInvited = FString( URL.GetOption( TEXT("WasInvited="), TEXT("") ) ) == TEXT("true");
	FString Reserve = FString::Printf( TEXT("RESERVE GAMERTAG=\"%s\" SPECTATOR=%d INVITED=%d"), *Gamertag, bSpectator, bInvited );
	URL.AddOption( TEXT("GETMAPFILE=1") );
	debugf( NAME_DevNet, TEXT("Reservation: asking %s for a slot (%s)"), *URL.Host, *Reserve );
	GReservationLevel = new UNetPendingLevel( Engine, URL, *Reserve );
	if( !GReservationLevel->NetDriver )
	{
		debugf( NAME_DevNet, TEXT("Reservation: no probe connection (%s); joining without one"), *GReservationLevel->Error );
		CloseReservationLevel();
		GReservationState = RESERVE_Proceed;
		return;
	}
	GReservationState = RESERVE_Waiting;
	GReservationTimer = 90.f;
	unguard;
}

// Ticks the probe; after 90 seconds without an answer the travel goes ahead (TU 0x000ee950). The Xbox does not look
// at the probe's connection; here a closed one ends the wait too.
static void TickReservation( FLOAT DeltaSeconds )
{
	GReservationLevel->Tick( DeltaSeconds );
	GReservationTimer -= DeltaSeconds;
	UNetDriver* Driver = GReservationLevel->NetDriver;
	UBOOL bClosed = !Driver || !Driver->ServerConnection || Driver->ServerConnection->State == USOCK_Closed;
	if( (GReservationTimer <= 0.f || bClosed) && (GReservationState == RESERVE_Waiting || GReservationState == RESERVE_Idle) )
	{
		debugf( NAME_DevNet, TEXT("Reservation: %s; joining anyway"), bClosed ? TEXT("probe connection closed") : TEXT("no answer in 90 s") );
		GReservationState = RESERVE_Proceed;
	}
}

// The failure screen over the current menu, replacing it when that one came from the Live match list
// (TU 0x000f02c0, through UXboxClient slot 36, TU 0x00029d10).
static void ShowConnectionFailedMenu( UGameEngine* Engine )
{
	guard(ShowConnectionFailedMenu);
	static const TCHAR* MenuClass = TEXT("XInterfaceCommon.MenuConnectionFailed");
	UClient* Client = Engine->Client;
	if( !Client || !Client->Viewports.Num() )
		return;
	APlayerController* PC = Client->Viewports(0)->Actor;
	if( !PC || !PC->Player )
		return;
	UConsole* Console = Cast<UConsole>( PC->Player->Console );
	AMenu* Menu = Console ? Console->CurMenu : NULL;
	if( Menu )
	{
		if( appStrstr( MenuClass, Menu->GetName() ) )
			return;
		UBOOL bGoto = Menu->PreviousMenu && Menu->PreviousMenu->GetFName() == FName(TEXT("MenuMatchMakingAvailableMatches"));
		UFunction* Function = Menu->FindFunction( FName( bGoto ? TEXT("GotoMenuClass") : TEXT("CallMenuClass") ) );
		if( Function )
		{
			struct { FString MenuClassName; FString Args; } Parms;
			Parms.MenuClassName = MenuClass;
			Menu->ProcessEvent( Function, &Parms );
		}
		return;
	}
	UClass* Class = UObject::StaticLoadClass( AMenu::StaticClass(), NULL, MenuClass, NULL, 0, NULL );
	if( Class )
		PC->eventMenuOpen( Class, TEXT("") );
	unguard;
}

// Before the client travels to a server it holds a reservation there: the travel waits for the server's answer
// (TU 0x000f9cda, in UGameEngine::Tick; the disc's 0x000f8290 travels at once). TRUE when the travel goes ahead now.
UBOOL UC1TickJoinReservation( UGameEngine* Engine, FLOAT DeltaSeconds )
{
	guard(UC1TickJoinReservation);
	if( Engine->GLevel && Engine->GLevel->GetLevelInfo()->NetMode != NM_Standalone )
		GReservationState = RESERVE_Proceed;
	switch( GReservationState )
	{
		case RESERVE_Idle:
			BeginReservation( Engine );
			return 0;
		case RESERVE_Waiting:
			TickReservation( DeltaSeconds );
			return 0;
		case RESERVE_Proceed:
			CloseReservationLevel();
			GReservationState = RESERVE_Idle;
			return 1;
		case RESERVE_Rejected:
			debugf( NAME_DevNet, TEXT("Reservation: SERVER_FULL") );
			CloseReservationLevel();
			Engine->Client->Viewports(0)->TravelURL = TEXT("");
			ShowConnectionFailedMenu( Engine );
			GReservationState = RESERVE_Idle;
			return 0;
	}
	return 0;
	unguard;
}

/*-----------------------------------------------------------------------------
	The End.
-----------------------------------------------------------------------------*/
