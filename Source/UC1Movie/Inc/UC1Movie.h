/*=============================================================================
	UC1Movie.h: UC1's movies and boot screens.

	The package plays the cooked movies (Movies/<name>.ogv: Ogg Theora video, Ogg Vorbis sound) and the boot
	images (Help/copyright.tga, Help/splash.tga) full screen in the game's first viewport, as the Xbox executable
	did at boot and after the single-player ladder (Engine/Inc/UnMovie.h). Registering it sets GMoviePlayback;
	nothing of Ogg, Theora or Vorbis is visible here.
=============================================================================*/

#ifndef _INC_UC1MOVIE
#define _INC_UC1MOVIE

#include "Engine.h"

// Sets GMoviePlayback.
void UC1RegisterMoviePlayback();

/*-----------------------------------------------------------------------------
	UUC1MovieCheckCommandlet: `ucc-bin UC1Movie.UC1MovieCheck` (from System/, with the cooked Movies/ beside it)
	decodes every movie of ../Movies with the game's player, every picture and every sound frame, and checks each
	against its stream: picture size, frame count by the last granule position, sound length padded to the
	picture's. One line per movie, then a summary.
-----------------------------------------------------------------------------*/

class UUC1MovieCheckCommandlet : public UCommandlet
{
	DECLARE_CLASS(UUC1MovieCheckCommandlet,UCommandlet,CLASS_Transient,UC1Movie)
	void StaticConstructor();
	INT Main( const TCHAR* Parms );
};

#define AUTO_INITIALIZE_REGISTRANTS_UC1MOVIE \
	UUC1MovieCheckCommandlet::StaticClass(); \
	UC1RegisterMoviePlayback();

#endif // _INC_UC1MOVIE

/*-----------------------------------------------------------------------------
	The End.
-----------------------------------------------------------------------------*/
