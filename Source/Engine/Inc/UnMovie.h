/*=============================================================================
	UnMovie.h: the engine's side of UC1's movies and boot screens.

	The Xbox played its WMV movies (atari, ucintro, UCEnd) on a thread of its own before the engine started
	(TU 0x0002fe80) and showed copyright.tga and splash.tga around them. Here a movie package (Source/UC1Movie)
	plays the cooked Ogg Theora/Vorbis files in the game's first viewport and registers itself in GMoviePlayback;
	a build without one has no movies and boots straight to the menu.
=============================================================================*/

#ifndef _INC_UNMOVIE
#define _INC_UNMOVIE

/*-----------------------------------------------------------------------------
	FMovieAudioStream: a movie's sound, one streamed 2D source of the audio device.
	Made by UAudioSubsystem::OpenMovieAudio, closed by deleting it.
-----------------------------------------------------------------------------*/

class FMovieAudioStream
{
public:
	virtual ~FMovieAudioStream() {}
	// Frames Write can take now (the device's queue is bounded).
	virtual INT FreeFrames()=0;
	// Interleaved 16-bit frames, in the channel count the stream was opened with.
	virtual void Write( const SWORD* Pcm, INT Frames )=0;
	// Frames played since the stream opened, the clock the movie's pictures follow: includes the position inside
	// the buffer playing now and stops advancing when the queue runs dry.
	virtual DOUBLE PlayedFrames()=0;
	// Frames written and not yet played.
	virtual INT QueuedFrames()=0;
};

/*-----------------------------------------------------------------------------
	FMoviePlayback: what the movie package does for the engine.
-----------------------------------------------------------------------------*/

class FMoviePlayback
{
public:
	virtual ~FMoviePlayback() {}
	// The boot screens of a client whose first viewport has just opened its window (end of UGameEngine::Init):
	// copyright.tga, Atari and UC Intro, splash.tga, when this start is one that plays them.
	virtual void Boot( UViewport* Viewport )=0;
	// UCEnd.wmv full screen and skippable, then splash.tga (PLAYENDVIDEO). Returns when it is over.
	virtual void PlayEndVideo( UViewport* Viewport )=0;
	// Every input event while GIsPlayingMovie is set (UEngine::InputEvent and UEngine::Key hand them here).
	virtual void InputEvent( UViewport* Viewport, EInputKey Key, EInputAction Action )=0;
};

// Set by the movie package when it registers; NULL in a build without one.
ENGINE_API extern FMoviePlayback* GMoviePlayback;

// A boot screen or a full-screen movie is up: it takes every input event, and the client reads all four pads
// for it whatever the level (the Xbox's movie thread polled every pad itself).
ENGINE_API extern UBOOL GIsPlayingMovie;

// PLAYENDVIDEO (UXboxClient::Exec, TU 0x0002af6e): the end video of the single-player ladder, then the game starts
// again at the menu level, as the Xbox rebooted into its default executable with -endvideo.
ENGINE_API void UC1PlayEndVideo( UGameEngine* Engine );

#endif // _INC_UNMOVIE

/*-----------------------------------------------------------------------------
	The End.
-----------------------------------------------------------------------------*/
