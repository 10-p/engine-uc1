/*=============================================================================
	UC1MovieCheck.cpp: `ucc-bin UC1Movie.UC1MovieCheck` (from System/, with the cooked Movies/ beside it).

	Plays every movie of ../Movies through the game's player as fast as it decodes: the clock is the sound
	written so far (a sink that takes everything at once), so every picture and every sound frame goes through the
	decoders. Per movie: the picture size, the pictures decoded against the frame count of the stream's last
	granule position, the sound frames against the stream's length and the padding to the pictures' length.
	The cook's own counts are in ../Movies/movie-manifest.json (video packets, audio samples_out).
=============================================================================*/

#include "UC1MoviePrivate.h"

IMPLEMENT_CLASS(UUC1MovieCheckCommandlet);

void UUC1MovieCheckCommandlet::StaticConstructor()
{
	guard(UUC1MovieCheckCommandlet::StaticConstructor);
	LogToStdout		= 1;
	IsClient		= 0;
	IsEditor		= 0;
	IsServer		= 0;
	LazyLoad		= 1;
	ShowErrorCount	= 0;
	unguard;
}

// A sound device that plays at once whatever it is given.
class FInstantSink : public FMovieAudioStream
{
public:
	DOUBLE Written;
	FInstantSink() : Written(0.0) {}
	INT FreeFrames() { return 8192; }
	void Write( const SWORD* Pcm, INT Frames ) { Written += Frames; }
	DOUBLE PlayedFrames() { return Written; }
	INT QueuedFrames() { return 0; }
};

static DOUBLE GCheckClock = 0.0;
static DOUBLE CheckClock() { return GCheckClock; }

INT UUC1MovieCheckCommandlet::Main( const TCHAR* Parms )
{
	guard(UUC1MovieCheckCommandlet::Main);
	TArray<FString> Files = GFileManager->FindFiles( TEXT("../Movies/*.ogv"), 1, 0 );
	INT Failed = 0;
	if( !Files.Num() )
	{
		GWarn->Logf( TEXT("UC1MovieCheck: no movies in ../Movies") );
		return 1;
	}
	for( INT i=0; i<Files.Num(); i++ )
	{
		FString Path = FString(TEXT("../Movies/")) + Files(i);
		FInstantSink Sink;
		FUC1MoviePlayer Player;
		Player.TestAudio = &Sink;
		Player.TestClock = CheckClock;
		GCheckClock = 0.0;
		DOUBLE Start = appSeconds();
		if( !Player.Open( *Path, NULL ) )
		{
			GWarn->Logf( TEXT("FAIL %s: does not open"), *Files(i) );
			Failed++;
			continue;
		}
		INT Calls = 0;
		while( !Player.HasEnded() && Calls < 1000000 )
		{
			Player.Advance();
			GCheckClock += 0.01;
			Calls++;
		}
		DOUBLE Seconds = appSeconds() - Start;
		UBOOL bPictures = Player.GetDecodedPictures() == Player.GetFrameCount();
		UBOOL bSound = Player.GetAudioRate() == 0
			|| (Player.GetDecodedAudioFrames() == Player.GetPassFrames() && Player.GetPassFrames() >= Player.GetAudioFrames());
		UBOOL bOk = Player.HasEnded() && bPictures && bSound && Player.GetWidth() > 0 && Player.GetHeight() > 0;
		GWarn->Logf( TEXT("%s %s: %s; %i of %i pictures decoded, %i sound frames of %i in the stream (%i with the padding), %.3f s long; decoded in %.1f s"),
			bOk ? TEXT("PASS") : TEXT("FAIL"), *Files(i), Player.GetDescription(), Player.GetDecodedPictures(),
			Player.GetFrameCount(), Player.GetDecodedAudioFrames(), Player.GetAudioFrames(), Player.GetPassFrames(),
			Player.GetFrameCount() / Max( Player.GetFrameRate(), 1.f ), Seconds );
		if( !bOk )
			Failed++;
	}
	GWarn->Logf( TEXT("UC1MovieCheck: %i movies, %i failed"), Files.Num(), Failed );
	return Failed ? 1 : 0;
	unguard;
}

/*-----------------------------------------------------------------------------
	The End.
-----------------------------------------------------------------------------*/
