/*=============================================================================
	UnUC1Natives.cpp: the script natives UC1 added to Engine classes.
=============================================================================*/

#include "EnginePrivate.h"

// Removes every option named Key (Key or Key=Value) from a URL.
static void RemoveURLOption( FURL& URL, const TCHAR* Key )
{
	INT Len = appStrlen(Key);
	for( INT i=URL.Op.Num()-1; i>=0; i-- )
		if( appStrnicmp( *URL.Op(i), Key, Len )==0 && ((*URL.Op(i))[Len]==0 || (*URL.Op(i))[Len]=='=') )
			URL.Op.Remove( i );
}

// native final function string ExpandRelativeURL(string URL): the URL relative to the last one, without the
// player and session options (TU 0x000fb640).
void AActor::execExpandRelativeURL( FFrame& Stack, RESULT_DECL )
{
	guard(AActor::execExpandRelativeURL);
	P_GET_STR(InURL);
	P_FINISH;

	UGameEngine* GameEngine = Cast<UGameEngine>( XLevel->Engine );
	FURL URL( GameEngine ? &GameEngine->LastURL : NULL, *InURL, TRAVEL_Relative );
	static const TCHAR* Removed[] = { TEXT("Listen"), TEXT("DedicatedServer"), TEXT("Name"), TEXT("Class"),
		TEXT("Character"), TEXT("Team"), TEXT("VoiceMask"), TEXT("Skin"), TEXT("Face"), TEXT("Restart"),
		TEXT("Mutators") };
	for( INT i=0; i<ARRAY_COUNT(Removed); i++ )
		RemoveURLOption( URL, Removed[i] );
	*(FString*)Result = URL.String();

	unguardexec;
}

// native function bool IsSharingScreen(): more than one local player on this machine (TU 0x000d9570).
void APlayerController::execIsSharingScreen( FFrame& Stack, RESULT_DECL )
{
	guard(APlayerController::execIsSharingScreen);
	P_FINISH;

	// Counts the viewports of players still playing (a leaving split-screen player's is not one).
	*(DWORD*)Result = 0;
	UClient* Client = (XLevel && XLevel->Engine) ? XLevel->Engine->Client : NULL;
	if( Client )
	{
		INT Playing = 0;
		for( INT i=0; i<Client->Viewports.Num(); i++ )
			if( Client->Viewports(i)->SplitState == 0 )
				Playing++;
		*(DWORD*)Result = Client->Viewports.Num() <= 0 || Playing != 1;
	}

	unguardexec;
}

// native final exec function LoadSplitConfig(): reloads this player's and its input's config from Split.ini
// (TU 0x001750d0).
void APlayerController::execLoadSplitConfig( FFrame& Stack, RESULT_DECL )
{
	guard(APlayerController::execLoadSplitConfig);
	P_FINISH;

	GConfig->Flush( 1, TEXT("Split.ini") );
	LoadConfig( 0, NULL, TEXT("Split.ini") );
	if( PlayerInput )
		PlayerInput->LoadConfig( 0, NULL, TEXT("Split.ini") );

	unguardexec;
}

// native final exec function SaveSplitConfig(): saves this player's and its input's config to Split.ini
// (TU 0x00175140).
void APlayerController::execSaveSplitConfig( FFrame& Stack, RESULT_DECL )
{
	guard(APlayerController::execSaveSplitConfig);
	P_FINISH;

	SaveConfig( CPF_Config, TEXT("Split.ini") );
	if( PlayerInput )
		PlayerInput->SaveConfig( CPF_Config, TEXT("Split.ini") );

	unguardexec;
}

// native function bool AllowStartMenu(): no local player's current menu is fullscreen-only (TU 0x00175310).
void ALevelInfo::execAllowStartMenu( FFrame& Stack, RESULT_DECL )
{
	guard(ALevelInfo::execAllowStartMenu);
	P_FINISH;

	*(DWORD*)Result = 1;
	UClient* Client = XLevel->Engine ? XLevel->Engine->Client : NULL;
	if( Client )
		for( INT i=0; i<Client->Viewports.Num(); i++ )
		{
			UConsole* Console = Cast<UConsole>( Client->Viewports(i)->Console );
			if( Client->Viewports(i)->SplitState != 1 && Console && Console->CurMenu && Console->CurMenu->bFullscreenOnly )
			{
				*(DWORD*)Result = 0;
				break;
			}
		}

	unguardexec;
}

// native simulated function QuickDecal( Vector point, Vector normal, float size, float Life, Texture tex ): draws
// nothing. UC1 creates an empty decal list on the level and passes the decal to its add, which is empty (TU 0x001751a0,
// add 0x001cbe40); nothing else reads the list.
void ALevelInfo::execQuickDecal( FFrame& Stack, RESULT_DECL )
{
	guard(ALevelInfo::execQuickDecal);
	P_GET_VECTOR(Point);
	P_GET_VECTOR(Normal);
	P_GET_FLOAT(Size);
	P_GET_FLOAT(Life);
	P_GET_OBJECT(UTexture,Tex);
	P_FINISH;

	unguardexec;
}

// native final function bool PreServerTravel(): always true; the Xbox's net driver keeps its XNet session key here,
// which a PC net driver has no use for (TU 0x00174910).
void AGameInfo::execPreServerTravel( FFrame& Stack, RESULT_DECL )
{
	guard(AGameInfo::execPreServerTravel);
	P_FINISH;

	*(DWORD*)Result = 1;

	unguardexec;
}

/*-----------------------------------------------------------------------------
	UC1-only Engine classes.
-----------------------------------------------------------------------------*/

IMPLEMENT_CLASS(AMenu);
IMPLEMENT_CLASS(AxVehicle);
IMPLEMENT_CLASS(APlayerStats);
IMPLEMENT_CLASS(ACoopInfo);
IMPLEMENT_CLASS(AStationaryWeapons);

// A change of bActive received from the server runs the script's Activated or Deactivated (TU 0x000c2dd0).
void AStationaryWeapons::PostNetReceive()
{
	guard(AStationaryWeapons::PostNetReceive);
	AActor::PostNetReceive();
	if( bActive != bLastActive )
	{
		if( bActive )
			eventActivated();
		else
			eventDeactivated();
		bLastActive = bActive;
	}
	unguard;
}

// Replication runs from the script's replication block (UActorChannel::ReplicateActor).
INT* AStationaryWeapons::GetOptimizedRepList( BYTE* Recent, FPropertyRetirement* Retire, INT* Ptr, UPackageMap* Map, UActorChannel* Channel )
{
	return Super::GetOptimizedRepList(Recent,Retire,Ptr,Map,Channel);
}
