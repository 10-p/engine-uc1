/*=============================================================================
	UC1Movie.cpp: UC1's boot screens and full-screen movies (FMoviePlayback, Engine/Inc/UnMovie.h).

	The Xbox executable's movie code, played in the game's first viewport:
	  - the boot (main, TU 0x00038fe0): when the hard-disk cache is built, D:\copyright.tga for 2 s (4 s when the
	    cache already had the Atari movie), then Atari, skippable only when the cache existed before, chained to
	    UC Intro, always skippable (StartMovie TU 0x0002fe80 with bChainIntro), then the splash screen
	    (TU 0x00032b80) while the engine loads; with a valid cache there is no movie and no splash. A PC has no
	    cache to build: [UC1Movie] BootMovies says which starts play them (FirstRun, the default: until one boot has
	    played them, the cache's first build; Always: every start; Never), [UC1Movie] BootMoviesPlayed is what the
	    cache's existence was;
	  - the end video (PLAYENDVIDEO): UCEnd, skippable, then the splash screen;
	  - UC Intro's pictures carry two short grey bars in rows 1 and 2 (the disc's ucintro.wmv), not picture, which a
	    TV's overscan hid: its top rows draw black;
	  - the pads during a movie (TU 0x0002fa20): a skippable movie ends on a new press of Start or Back, of an
	    analog button (A, B, X, Y, Black, White, the triggers) or of both thumbsticks at once on any pad (the disc,
	    TitleUpdate=False: Start, Back or either thumbstick); both thumbsticks at once, skippable or not, turn on
	    the -FSAA switch (TU 0x0002fbdf), which takes effect when the engine's device starts after the movie.
	    The keyboard's Escape, Enter and Space and the left mouse button skip as the pad's buttons do.
	The boot screens wait for a start at the default map (the menu level). -NOMOVIES shows none of it; nor does a
	linear-load replay (-LINEARREPLAY=), as the Xbox's linear-save boot had none.
=============================================================================*/

#include "UC1MoviePrivate.h"

IMPLEMENT_PACKAGE(UC1Movie);

#define MOVIE_DIR	TEXT("../Movies")
#define HELP_DIR	TEXT("../Help")

// The pad's buttons as bits of IK_Joy1 + i (the button table of TU 0x0040cd90: the eight analog buttons A B X Y
// Black White LeftTrigger RightTrigger, then DPadUp DPadDown DPadLeft DPadRight Start Back LeftThumb RightThumb).
enum
{
	PAD_Analog		= 0x00FF,
	PAD_Start		= 1 << 12,
	PAD_Back		= 1 << 13,
	PAD_LeftThumb	= 1 << 14,
	PAD_RightThumb	= 1 << 15,
	PAD_BothThumbs	= PAD_LeftThumb | PAD_RightThumb,
	PAD_PORTS		= 4,
};

/*-----------------------------------------------------------------------------
	The picture on screen.
-----------------------------------------------------------------------------*/

// A boot image or a movie's picture, in a texture the render device uploads again whenever it changes: a power of
// two at least the picture's size, the picture in its top-left corner, its last column and row repeated once so that
// filtering at the edges takes nothing from outside it.
class FUC1Screen
{
public:
	UTexture*	Texture;
	INT			Width, Height;

	FUC1Screen() : Texture(NULL), Width(0), Height(0) {}

	// BlankRows: the picture's top rows that draw black.
	void Set( const BYTE* BGRA, INT W, INT H, INT BlankRows=0 )
	{
		guard(FUC1Screen::Set);
		INT USize = 1 << appCeilLogTwo( W + 1 ), VSize = 1 << appCeilLogTwo( H + 1 );
		if( !Texture || Texture->USize != USize || Texture->VSize != VSize )
		{
			Release();
			Texture = ConstructObject<UTexture>( UTexture::StaticClass(), UObject::GetTransientPackage(), NAME_None, RF_Transient );
			Texture->AddToRoot();
			Texture->Format = TEXF_RGBA8;
			Texture->LODSet = LODSET_Interface;
			Texture->NormalLOD = Texture->MinLOD = Texture->MaxLOD = 0;
			Texture->UClampMode = TC_Clamp;
			Texture->VClampMode = TC_Clamp;
			Texture->Init( USize, VSize );
			Texture->PostLoad();
			Texture->Clear( FColor(0,0,0,255) );
		}
		Width = W;
		Height = H;
		BYTE* Dest = &Texture->Mips(0).DataArray(0);
		INT Pitch = USize * 4;
		for( INT y=0; y<H; y++ )
		{
			appMemcpy( Dest + y * Pitch, BGRA + y * W * 4, W * 4 );
			appMemcpy( Dest + y * Pitch + W * 4, BGRA + y * W * 4 + (W - 1) * 4, 4 );
		}
		appMemcpy( Dest + H * Pitch, Dest + (H - 1) * Pitch, (W + 1) * 4 );
		for( INT y=0; y<Min( BlankRows, H ); y++ )
			for( INT x=0; x<=W; x++ )
			{
				BYTE* P = Dest + y * Pitch + x * 4;
				P[0] = P[1] = P[2] = 0;
				P[3] = 255;
			}
		Texture->bRealtimeChanged = 1;
		unguard;
	}

	// Clears the viewport to black and draws the picture in the largest rectangle of its shape centred in it (the
	// Xbox's 640x480 screen: the window's 4:3 middle), then presents the frame.
	void Draw( UViewport* Viewport )
	{
		guard(FUC1Screen::Draw);
		if( !Viewport->Lock() )
			return;
		UCanvas* Canvas = Viewport->Canvas;
		Canvas->Update();
		Viewport->RI->Clear( 1, FColor(0,0,0), 1, 1.f, 0, 0 );
		if( Texture && Width > 0 && Height > 0 )
		{
			FLOAT SX = Viewport->SizeX, SY = Viewport->SizeY;
			FLOAT W = SX, H = SX * Height / Width;
			if( H > SY )
			{
				H = SY;
				W = SY * Width / Height;
			}
			Canvas->DrawTile( Texture, (SX - W) * 0.5f, (SY - H) * 0.5f, W, H, 0.f, 0.f, Width, Height, 0.f,
				FPlane(1.f,1.f,1.f,1.f), FPlane(0.f,0.f,0.f,0.f) );
		}
		// The canvas batches its tiles: draw them before the frame ends.
		if( Canvas->pCanvasUtil )
			Canvas->pCanvasUtil->Flush();
		Viewport->Unlock();
		Viewport->Present();
		unguard;
	}

	void Release()
	{
		if( Texture )
		{
			Texture->RemoveFromRoot();
			Texture->ConditionalDestroy();
		}
		Texture = NULL;
		Width = Height = 0;
	}
};

/*-----------------------------------------------------------------------------
	Boot images.
-----------------------------------------------------------------------------*/

// An uncompressed true-colour TGA (the disc's are 640x480, 24 bits, bottom row first) as B,G,R,A rows, top first.
static UBOOL LoadTGA( const TCHAR* File, TArray<BYTE>& BGRA, INT& W, INT& H )
{
	guard(LoadTGA);
	TArray<BYTE> Data;
	if( !appLoadFileToArray( Data, File ) || Data.Num() < 18 )
		return 0;
	const BYTE* D = &Data(0);
	INT IdLength = D[0], ColorMapType = D[1], ImageType = D[2];
	INT ColorMapBytes = ColorMapType ? (D[5] | (D[6] << 8)) * ((D[7] + 7) / 8) : 0;
	W = D[12] | (D[13] << 8);
	H = D[14] | (D[15] << 8);
	INT Bpp = D[16] / 8;
	UBOOL bTopFirst = (D[17] & 0x20) != 0;
	INT Offset = 18 + IdLength + ColorMapBytes;
	if( ImageType != 2 || (Bpp != 3 && Bpp != 4) || W <= 0 || H <= 0 || Offset + W * H * Bpp > Data.Num() )
	{
		debugf( NAME_Log, TEXT("UC1Movie: %s is not an uncompressed 24- or 32-bit TGA (type %i, %i bits, %ix%i)"),
			File, ImageType, D[16], W, H );
		return 0;
	}
	BGRA.Empty( W * H * 4 );
	BGRA.Add( W * H * 4 );
	for( INT y=0; y<H; y++ )
	{
		const BYTE* Src = D + Offset + (bTopFirst ? y : H - 1 - y) * W * Bpp;
		BYTE* Dest = &BGRA(0) + y * W * 4;
		for( INT x=0; x<W; x++, Src += Bpp, Dest += 4 )
		{
			Dest[0] = Src[0];
			Dest[1] = Src[1];
			Dest[2] = Src[2];
			Dest[3] = 255;
		}
	}
	return 1;
	unguard;
}

/*-----------------------------------------------------------------------------
	FUC1MoviePlayback.
-----------------------------------------------------------------------------*/

enum EMovieEnd { MOVIE_Ended, MOVIE_Skipped, MOVIE_Missing, MOVIE_Exit };

class FUC1MoviePlayback : public FMoviePlayback
{
public:
	FUC1Screen	Screen;
	// The presses one input update gave: pad buttons per port (bits of IK_Joy1 + i) and the keyboard's skip keys.
	DWORD		PadPressed[PAD_PORTS];
	UBOOL		bKeyPressed;
	// The keys and pad buttons down now, by the events the screens took.
	BYTE		Held[256];

	FUC1MoviePlayback() : bKeyPressed(0)
	{
		appMemzero( PadPressed, sizeof(PadPressed) );
		appMemzero( Held, sizeof(Held) );
	}

	// FMoviePlayback.
	void Boot( UViewport* Viewport );
	void PlayEndVideo( UViewport* Viewport );
	void InputEvent( UViewport* Viewport, EInputKey Key, EInputAction Action );

private:
	UBOOL CanShow( UViewport* Viewport );
	void Pump( UViewport* Viewport, DOUBLE& LastTime );
	UBOOL ShowImage( UViewport* Viewport, const TCHAR* Name );
	void Wait( UViewport* Viewport, FLOAT Seconds );
	EMovieEnd PlayMovie( UViewport* Viewport, const TCHAR* Name, UBOOL bSkippable );
	void StartEngineDevice( UViewport* Viewport, UBOOL bFSAABefore );
	void Begin();
	void Finish( UViewport* Viewport );
};

static FUC1MoviePlayback GUC1MoviePlayback;

void UC1RegisterMoviePlayback()
{
	GMoviePlayback = &GUC1MoviePlayback;
}

// The cooked movie of a name, matched without regard to case (the Xbox's file system ignored it).
static UBOOL FindMovie( const TCHAR* Name, FString& Out )
{
	FString Exact = FString::Printf( TEXT("%s/%s.ogv"), MOVIE_DIR, Name );
	if( GFileManager->FileSize( *Exact ) > 0 )
	{
		Out = Exact;
		return 1;
	}
	TArray<FString> Files = GFileManager->FindFiles( MOVIE_DIR TEXT("/*.ogv"), 1, 0 );
	FString Want = FString(Name) + TEXT(".ogv");
	for( INT i=0; i<Files.Num(); i++ )
		if( appStricmp( *Files(i), *Want ) == 0 )
		{
			Out = FString::Printf( TEXT("%s/%s"), MOVIE_DIR, *Files(i) );
			return 1;
		}
	return 0;
}

// The top rows of a movie's pictures that are not picture and that a TV's overscan hid: UC Intro's carry two short
// grey bars in rows 1 and 2 (row 0 is black).
static INT HiddenTopRows( const TCHAR* Name )
{
	return appStricmp( Name, TEXT("UCIntro") ) == 0 ? 3 : 0;
}

// Whether this run shows boot screens and movies at all: a client drawing on a real render device, not a replay.
UBOOL FUC1MoviePlayback::CanShow( UViewport* Viewport )
{
	const TCHAR* CmdLine = appCmdLine();
	if( ParseParam( CmdLine, TEXT("NOMOVIES") ) )
	{
		debugf( NAME_Log, TEXT("UC1Movie: -NOMOVIES: no boot screens or movies") );
		return 0;
	}
	FString Replay;
	if( Parse( CmdLine, TEXT("LINEARREPLAY="), Replay ) )
		return 0;
	if( !GIsClient || GIsEditor || !Viewport || !Viewport->RenDev || !Viewport->Canvas || !Viewport->Actor )
		return 0;
	if( appStricmp( Viewport->RenDev->GetClass()->GetName(), TEXT("NullRenderDevice") ) == 0 )
		return 0;
	return 1;
}

void FUC1MoviePlayback::InputEvent( UViewport* Viewport, EInputKey Key, EInputAction Action )
{
	if( Action == IST_Release )
		Held[Key & 0xFF] = 0;
	if( Action != IST_Press )
		return;
	Held[Key & 0xFF] = 1;
	if( Key >= IK_Joy1 && Key <= IK_Joy16 )
	{
		// The pads merge while a movie is up (SDL2Drv): the viewport's pad is the port that sent the press.
		INT Port = Viewport ? Clamp( Viewport->GamePadIndex, 0, PAD_PORTS - 1 ) : 0;
		PadPressed[Port] |= 1 << (Key - IK_Joy1);
	}
	else if( Key == IK_Escape || Key == IK_Enter || Key == IK_Space || Key == IK_LeftMouse )
		bKeyPressed = 1;
}

// One input update of the window and the pads (the Xbox's movie thread polled its pads between pictures).
void FUC1MoviePlayback::Pump( UViewport* Viewport, DOUBLE& LastTime )
{
	appMemzero( PadPressed, sizeof(PadPressed) );
	bKeyPressed = 0;
	DOUBLE Now = appSeconds();
	Viewport->UpdateInput( 0, (FLOAT)Max( Now - LastTime, 0.001 ) );
	LastTime = Now;
}

// Shows a boot image (TU 0x00032b40: the TGA into the back buffer, then a swap). 0 when it cannot be read.
UBOOL FUC1MoviePlayback::ShowImage( UViewport* Viewport, const TCHAR* Name )
{
	guard(FUC1MoviePlayback::ShowImage);
	FString File = FString::Printf( TEXT("%s/%s"), HELP_DIR, Name );
	TArray<BYTE> BGRA;
	INT W = 0, H = 0;
	if( !LoadTGA( *File, BGRA, W, H ) )
	{
		debugf( NAME_Log, TEXT("UC1Movie: no boot image %s"), *File );
		return 0;
	}
	Screen.Set( &BGRA(0), W, H );
	Screen.Draw( Viewport );
	debugf( NAME_Log, TEXT("UC1Movie: showing %s (%ix%i)"), *File, W, H );
	return 1;
	unguard;
}

// The screen stays as it is (the Xbox's main thread slept); the window keeps answering meanwhile, input is dropped.
void FUC1MoviePlayback::Wait( UViewport* Viewport, FLOAT Seconds )
{
	guard(FUC1MoviePlayback::Wait);
	DOUBLE End = appSeconds() + Seconds, Last = appSeconds(), LastDraw = Last;
	while( appSeconds() < End && !GIsRequestingExit )
	{
		Pump( Viewport, Last );
		if( Last - LastDraw >= 0.25 )
		{
			Screen.Draw( Viewport );
			LastDraw = Last;
		}
		appSleep( 0.01f );
	}
	unguard;
}

EMovieEnd FUC1MoviePlayback::PlayMovie( UViewport* Viewport, const TCHAR* Name, UBOOL bSkippable )
{
	guard(FUC1MoviePlayback::PlayMovie);
	FString File;
	if( ParseParam( appCmdLine(), TEXT("BENCHMARK") ) )
	{
		// TU 0x00032be0, 0x00039592: no movie in a benchmark run.
		debugf( NAME_Log, TEXT("UC1Movie: BENCHMARK: %s is not played"), Name );
		return MOVIE_Missing;
	}
	if( !FindMovie( Name, File ) )
	{
		debugf( NAME_Log, TEXT("UC1Movie: no cooked movie %s in %s (the cooker's tools/cook-movies.py makes them)"), Name, MOVIE_DIR );
		return MOVIE_Missing;
	}
	UEngine* Engine = Viewport->GetOuterUClient()->Engine;
	FUC1MoviePlayer Player;
	if( !Player.Open( *File, Engine ? Engine->Audio : NULL ) )
	{
		debugf( NAME_Log, TEXT("UC1Movie: cannot play %s"), *File );
		return MOVIE_Missing;
	}
	INT BlankRows = HiddenTopRows( Name );
	debugf( NAME_Log, TEXT("UC1Movie: playing %s (%s), viewport %ix%i, %s"), *File, Player.GetDescription(),
		Viewport->SizeX, Viewport->SizeY, bSkippable ? TEXT("skippable") : TEXT("not skippable") );
	if( BlankRows )
		debugf( NAME_Log, TEXT("UC1Movie: %s: its top %i rows, not picture, draw black"), Name, BlankRows );

	// The Xbox cleared the screen before the first picture (TU 0x0002fe9e).
	Screen.Width = Screen.Height = 0;
	Screen.Draw( Viewport );

	EMovieEnd Result = MOVIE_Ended;
	const TCHAR* How = TEXT("ended");
	DOUBLE Start = appSeconds(), Last = Start, LastDraw = 0.0;
	INT LastLogged = -1, Pictures = 0;
	while( 1 )
	{
		Pump( Viewport, Last );
		if( GIsRequestingExit )
		{
			Result = MOVIE_Exit;
			How = TEXT("stopped: the game is exiting");
			break;
		}
		UBOOL bSkip = 0;
		for( INT Port=0; Port<PAD_PORTS; Port++ )
		{
			DWORD P = PadPressed[Port];
			if( (P & PAD_BothThumbs) == PAD_BothThumbs && !GMovieFSAA )
			{
				GMovieFSAA = 1;
				debugf( NAME_Log, TEXT("UC1Movie: both thumbsticks clicked on pad %i during %s: the -FSAA switch is on"), Port, Name );
			}
			// TU 0x0002fb5c; the disc's rule (disc 0x0002f000) when the Title Update is off.
			if( GTitleUpdate )
				bSkip |= (P & (PAD_Start | PAD_Back | PAD_Analog)) || (P & PAD_BothThumbs) == PAD_BothThumbs;
			else
				bSkip |= (P & (PAD_Start | PAD_Back | PAD_BothThumbs | PAD_Analog)) != 0;
		}
		bSkip |= bKeyPressed;
		if( bSkip && bSkippable )
		{
			Result = MOVIE_Skipped;
			How = TEXT("skipped");
			break;
		}
		UBOOL bNew = Player.Advance();
		if( Player.HasEnded() )
			break;
		if( Player.GetFrame() >= 0 && (bNew || Last - LastDraw >= 0.25) )
		{
			Screen.Set( Player.GetBGRA(), Player.GetWidth(), Player.GetHeight(), BlankRows );
			Screen.Draw( Viewport );
			LastDraw = Last;
			Pictures++;
		}
		INT Frame = Player.GetFrame();
		if( Frame / 150 != LastLogged / 150 || LastLogged < 0 )
		{
			debugf( NAME_Log, TEXT("UC1Movie: %s t=%.3f frame %i of %i, %.3f s after the start"), Name, Player.GetTime(),
				Frame, Player.GetFrameCount(), appSeconds() - Start );
			LastLogged = Frame;
		}
		// Until the next picture is due, at most 10 ms (Advance keeps the sound queue filled).
		DOUBLE Due = (Frame + 1) / Max( Player.GetFrameRate(), 1.f ) - Player.GetTime();
		appSleep( (FLOAT)Clamp( Due, 0.002, 0.010 ) );
	}
	debugf( NAME_Log, TEXT("UC1Movie: %s %s at %.3f s, frame %i of %i, %i pictures drawn in %.3f s"), Name, How,
		Player.GetTime(), Player.GetFrame(), Player.GetFrameCount(), Pictures, appSeconds() - Start );
	return Result;
	unguard;
}

// After the movies the Xbox started its engine's Direct3D device, with multisampling when the movie turned -FSAA on.
// The window's device started before them here, so it starts again when the switch changes its multisampling.
void FUC1MoviePlayback::StartEngineDevice( UViewport* Viewport, UBOOL bFSAABefore )
{
	guard(FUC1MoviePlayback::StartEngineDevice);
	if( !GMovieFSAA || bFSAABefore || !Viewport->RenDev )
		return;
	FString Device = Viewport->RenDev->GetClass()->GetPathName();
	INT Configured = 0;
	GConfig->GetInt( *Device, TEXT("NumAASamples"), Configured );
	GMovieFSAA = 0;
	INT Before = UC1MultisampleCount( Configured );
	GMovieFSAA = 1;
	INT After = UC1MultisampleCount( Configured );
	if( After == Before )
	{
		debugf( NAME_Log, TEXT("UC1Movie: -FSAA leaves %s at %i sample(s) (its ini's NumAASamples=%i, or a server)"), *Device, After, Configured );
		return;
	}
#ifdef __EMSCRIPTEN__
	// The canvas keeps the WebGL context it has, with the antialiasing it was made with.
	debugf( NAME_Log, TEXT("UC1Movie: -FSAA is on, but the page's WebGL context keeps its antialiasing (antialias=%i)"), Before > 1 );
#else
	const TCHAR* DeviceClass = Viewport->RenDev->GetClass()->GetName();
	if( appStricmp( DeviceClass, TEXT("OpenGLRenderDevice") ) != 0 && appStricmp( DeviceClass, TEXT("OpenGL4RenderDevice") ) != 0 )
	{
		// GL4ES keeps state of its own across contexts: its device is not started twice.
		debugf( NAME_Log, TEXT("UC1Movie: -FSAA is on; %s keeps the context it started with (start it with -FSAA)"), *Device );
		return;
	}
	INT X = Viewport->SizeX, Y = Viewport->SizeY;
	UBOOL bFullscreen = Viewport->IsFullscreen();
	debugf( NAME_Log, TEXT("UC1Movie: -FSAA: %s starts again with %i samples (%ix%i%s)"), *Device, After, X, Y,
		bFullscreen ? TEXT(", fullscreen") : TEXT("") );
	// The device's GL objects go with their context still current, then the window and the context, and SetRes
	// makes new ones with the multisampling UC1MultisampleCount gives now.
	Viewport->RenDev->Flush( Viewport );
	Viewport->CloseWindow();
	if( !Viewport->RenDev->SetRes( Viewport, X, Y, bFullscreen, 0, 0 ) )
		appErrorf( TEXT("UC1Movie: %s could not start again with multisampling"), *Device );
	Viewport->RenDev->UpdateGamma( Viewport );
#endif
	unguard;
}

void FUC1MoviePlayback::Begin()
{
	appMemzero( Held, sizeof(Held) );
	GIsPlayingMovie = 1;
}

// The screens give the input back once the keys and buttons pressed during them are up (at most 3 s on): the Xbox
// loaded its engine after the movies, so the press that skipped one never reached its menus.
void FUC1MoviePlayback::Finish( UViewport* Viewport )
{
	guard(FUC1MoviePlayback::Finish);
	DOUBLE Start = appSeconds(), Last = Start, LastDraw = Start;
	for( ;; )
	{
		UBOOL bHeld = 0;
		for( INT i=0; i<ARRAY_COUNT(Held) && !bHeld; i++ )
			bHeld = Held[i];
		if( !bHeld || GIsRequestingExit || Last - Start >= 3.0 )
			break;
		Pump( Viewport, Last );
		if( Last - LastDraw >= 0.25 )
		{
			Screen.Draw( Viewport );
			LastDraw = Last;
		}
		appSleep( 0.01f );
	}
	Screen.Release();
	GIsPlayingMovie = 0;
	unguard;
}

void FUC1MoviePlayback::Boot( UViewport* Viewport )
{
	guard(FUC1MoviePlayback::Boot);
	if( !CanShow( Viewport ) )
		return;
	FString Mode;
	if( !GConfig->GetString( TEXT("UC1Movie"), TEXT("BootMovies"), Mode ) || !Mode.Len() )
		Mode = TEXT("FirstRun");
	UBOOL bPlayed = 0;
	GConfig->GetBool( TEXT("UC1Movie"), TEXT("BootMoviesPlayed"), bPlayed );
	UBOOL bBoot = appStricmp( *Mode, TEXT("Always") ) == 0 || (appStricmp( *Mode, TEXT("FirstRun") ) == 0 && !bPlayed);
	if( !bBoot )
	{
		debugf( NAME_Log, TEXT("UC1Movie: no boot movies ([UC1Movie] BootMovies=%s%s)"), *Mode,
			bPlayed ? TEXT(", BootMoviesPlayed=True") : TEXT("") );
		return;
	}
	// A start straight into a map or a server (a command-line URL, a web link, an invitation) is not a console's
	// boot: the screens wait for a start at the default map, the menu level.
	ULevel* Level = Viewport->Actor->GetLevel();
	FURL Default( NULL, *FURL::DefaultLocalMap, TRAVEL_Absolute );
	if( !Level || appStricmp( *Level->URL.Map, *Default.Map ) != 0 )
	{
		debugf( NAME_Log, TEXT("UC1Movie: no boot movies: this start goes to %s, not to %s"),
			Level ? *Level->URL.Map : TEXT("no level"), *Default.Map );
		return;
	}
	FString AnyMovie;
	if( !FindMovie( TEXT("atari"), AnyMovie ) && !FindMovie( TEXT("UCIntro"), AnyMovie ) )
	{
		debugf( NAME_Log, TEXT("UC1Movie: no cooked boot movies in %s: the game starts without them"), MOVIE_DIR );
		return;
	}
	debugf( NAME_Log, TEXT("UC1Movie: boot screens ([UC1Movie] BootMovies=%s, BootMoviesPlayed=%s)"), *Mode,
		bPlayed ? TEXT("True") : TEXT("False") );
	Begin();
	UBOOL bFSAABefore = GMovieFSAA;
	// TU 0x000394bc..0x0003954b: the copyright screen, 2 s after copying Atari into the cache or 4 s when it was
	// there; Atari is skippable when the cache already had XboxGame.umd; UC Intro follows it, skippable.
	if( ShowImage( Viewport, TEXT("copyright.tga") ) )
		Wait( Viewport, bPlayed ? 4.f : 2.f );
	EMovieEnd End = GIsRequestingExit ? MOVIE_Exit : PlayMovie( Viewport, TEXT("atari"), bPlayed );
	if( End != MOVIE_Exit )
		End = PlayMovie( Viewport, TEXT("UCIntro"), 1 );
	if( End != MOVIE_Exit )
	{
		StartEngineDevice( Viewport, bFSAABefore );
		// TU 0x00032b80: the splash screen stays up until the menu's first frame.
		ShowImage( Viewport, TEXT("splash.tga") );
		GConfig->SetBool( TEXT("UC1Movie"), TEXT("BootMoviesPlayed"), 1 );
		GConfig->Flush( 0 );
	}
	Finish( Viewport );
	unguard;
}

void FUC1MoviePlayback::PlayEndVideo( UViewport* Viewport )
{
	guard(FUC1MoviePlayback::PlayEndVideo);
	if( !CanShow( Viewport ) )
		return;
	Begin();
	UBOOL bFSAABefore = GMovieFSAA;
	// TU 0x000395af: UCEnd, skippable, alone; then the splash screen (TU 0x00032b80).
	EMovieEnd End = PlayMovie( Viewport, TEXT("UCEnd"), 1 );
	if( End != MOVIE_Exit )
	{
		StartEngineDevice( Viewport, bFSAABefore );
		ShowImage( Viewport, TEXT("splash.tga") );
	}
	Finish( Viewport );
	unguard;
}

/*-----------------------------------------------------------------------------
	The End.
-----------------------------------------------------------------------------*/
