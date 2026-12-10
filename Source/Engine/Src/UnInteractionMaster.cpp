/*=============================================================================
	UnInteractionMaster.cpp: See .UC for for info
	Copyright 1997-2001 Epic Games, Inc. All Rights Reserved.

Revision history:
	* Created by Joe Wilcox
=============================================================================*/

#include "EnginePrivate.h"

IMPLEMENT_CLASS(UInteractions);
IMPLEMENT_CLASS(UInteractionMaster);

// Exec - Allows other Interaction Objects to send console commands

UBOOL UInteractionMaster::Exec( const TCHAR* Cmd, FOutputDevice& Ar )
{

	guardSlow(UInteractionMaster::Exec);
	
	if ( (!Client) || (!Client->Viewports.Num()) )
		return false;

	return Client->Viewports(0)->Exec(Cmd, Ar);

	unguardSlow;

}

//  execTravel - Allows traveling to a new Map

void UInteractionMaster::execTravel(FFrame& Stack, RESULT_DECL )
{
	guardSlow(UInteractionMaster::execTravel);

	P_GET_STR(NewURL);
	P_FINISH;
	
	if ( (!Client) || (!Client->Viewports.Num()) )
		return;

	// Setup the Travel for the next tick

	Client->Viewports(0)->TravelURL	   = NewURL;
	Client->Viewports(0)->TravelType   = TRAVEL_Absolute;
	Client->Viewports(0)->bTravelItems = false;

	unguardexecSlow
}


// Displays the Copyright message

void UInteractionMaster::DisplayCopyright(void)
{
	guard(UninteractionMaster::DisplayCopyright);

    /* gam ---
	GWarn->Logf(LocalizeGeneral("Engine",TEXT("Core")));
	GWarn->Logf(LocalizeGeneral("Copyright",TEXT("Core")));
	GWarn->Logf(TEXT(" "));
	GWarn->Logf(TEXT(" "));
    --- gam */

	unguard;
}

// Key events and typed characters: the global interactions first, then the local ones of the viewport the input
// belongs to (every viewport's when there is none, or in the editor), so a split-screen player's keys reach only
// that player's console (TU 0x00100380, 0x00100530).

int UInteractionMaster::MasterProcessKeyType(UViewport* Viewport, EInputKey iKey, TCHAR Unicode)
{
	guard(UInteractionMaster::MasterProcessKeyType);

	BYTE tiKey=iKey;

	if ( eventProcess_KeyType( GlobalInteractions, tiKey, FString::Printf(TEXT("%c"), Unicode) ) )
		return 1;

	if( !GIsEditor && Viewport )
		return eventProcess_KeyType( Viewport->LocalInteractions, tiKey, FString::Printf(TEXT("%c"), Unicode) );

	for( INT i=0; i<Client->Viewports.Num(); i++ )
	{
		if ( eventProcess_KeyType( Client->Viewports(i)->LocalInteractions, tiKey, FString::Printf(TEXT("%c"), Unicode) ) )
			return 1;
	}

	return 0;

	unguard;
}

int UInteractionMaster::MasterProcessKeyEvent(UViewport* Viewport, EInputKey iKey, EInputAction State, FLOAT Delta )
{
	guard(UInteractionMaster::MasterProcessKeyEvent);

	BYTE tiKey = iKey;
	BYTE tState = State;

	if ( eventProcess_KeyEvent( GlobalInteractions, tiKey, tState, Delta) )
		return 1;

	if( !GIsEditor && Viewport )
		return eventProcess_KeyEvent( Viewport->LocalInteractions, tiKey, tState, Delta );

	for( INT i=0; i<Client->Viewports.Num(); i++ )
	{
		if ( eventProcess_KeyEvent( Client->Viewports(i)->LocalInteractions, tiKey, tState, Delta) )
			return 1;
	}

	return 0;

	unguard;
}


void UInteractionMaster::MasterProcessTick(float DeltaTime)
{
	guard(UInteractionMaster::MasterProcessTick);
	
	// Do all Globals first
	
	eventProcess_Tick( GlobalInteractions, DeltaTime );
	

	// Then all Viewports

	for( INT i=0; i<Client->Viewports.Num(); i++ )
		eventProcess_Tick( Client->Viewports(i)->LocalInteractions, DeltaTime );


	unguard;	
}



void UInteractionMaster::MasterProcessPreRender(UCanvas* Canvas)
{
	guard(UInteractionMaster::MasterProcessPreRender);
	

	for( INT i=0; i<Client->Viewports.Num(); i++ )
		eventProcess_PreRender( Client->Viewports(i)->LocalInteractions, Canvas  );



	eventProcess_PreRender( GlobalInteractions, Canvas );

	unguard;	
}

void UInteractionMaster::MasterProcessPostRender(UCanvas* Canvas)
{
	guard(UInteractionMaster::MasterProcessPostRender);
	

	for( INT i=0; i<Client->Viewports.Num(); i++ )
		eventProcess_PostRender( Client->Viewports(i)->LocalInteractions, Canvas );

	eventProcess_PostRender( GlobalInteractions, Canvas );

	unguard;	
}

void UInteractionMaster::MasterProcessMessage(const FString& Msg, FLOAT MsgLife)
{
	guard(UInteractionMaster::MasterProcessMessage);
	
	// Do all Globals first
	
	eventProcess_Message( Msg, MsgLife, GlobalInteractions);
	
	// Then all Viewports

	for( INT i=0; i<Client->Viewports.Num(); i++ )
		eventProcess_Message( Msg, MsgLife, Client->Viewports(i)->LocalInteractions );


	unguard;	
}
