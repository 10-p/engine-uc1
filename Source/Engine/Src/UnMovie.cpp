/*=============================================================================
	UnMovie.cpp: the engine's side of UC1's movies (Engine/Inc/UnMovie.h).
=============================================================================*/

#include "EnginePrivate.h"

ENGINE_API FMoviePlayback* GMoviePlayback = NULL;
ENGINE_API UBOOL GIsPlayingMovie = 0;

// TU 0x0002af6e: PLAYENDVIDEO keeps the last frame on screen (PERSISTDISPLAY), and reboots the console into
// D:\Default.xbe with the launch data -endvideo; that boot plays UCEnd.wmv (main, TU 0x000395af) and goes on to the
// default map, every sound gone and every in-memory state lost. Here the sounds stop, the movie plays in this
// process, and the first viewport travels to the default map with nothing carried over; ?quiet keeps the movie's
// last screen up while the map loads, in place of the loading vignette.
void UC1PlayEndVideo( UGameEngine* Engine )
{
	guard(UC1PlayEndVideo);
	if( GIsPlayingMovie || !Engine->Client || !Engine->Client->Viewports.Num() )
		return;
	UViewport* Viewport = Engine->Client->Viewports(0);
	if( Engine->Audio )
	{
		Engine->Audio->StopAllMusic( 0.f );
		Engine->Audio->SetViewport( Engine->Audio->GetViewport() );
	}
	if( GMoviePlayback )
		GMoviePlayback->PlayEndVideo( Viewport );
	else
		debugf( NAME_Log, TEXT("PLAYENDVIDEO: this build has no movie player, so no end video") );
	Viewport->TravelURL		= FURL::DefaultLocalMap + TEXT("?quiet");
	Viewport->TravelType	= TRAVEL_Absolute;
	Viewport->bTravelItems	= 0;
	debugf( NAME_Log, TEXT("PLAYENDVIDEO: the game starts again at %s"), *Viewport->TravelURL );
	unguard;
}

/*-----------------------------------------------------------------------------
	The End.
-----------------------------------------------------------------------------*/
