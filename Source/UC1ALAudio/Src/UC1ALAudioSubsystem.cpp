/*=============================================================================
	UC1ALAudioSubsystem.cpp: Unreal Championship's XACT audio on OpenAL Soft.

	The specification is the Title Update XBE's XBoxAudio.XBoxAudioSubsystem
	(addresses in the comments are TU virtual addresses): UT2003's Xbox
	subsystem (an array of prioritised sources, ambient gathering, fades,
	occlusion) whose sources each play an XACT cue of the one sound bank
	instead of a DirectSound buffer. Every source is placed in its own
	viewport's camera space, so one listener serves up to four split-screen
	viewports. Pitch is not applied (the Xbox never set a frequency).

	Units: volumes in hundredths of a dB (mB), times in seconds. Distance
	attenuation is DirectSound's inverse-distance law, computed here (OpenAL's
	distance model is off); positions only steer panning.
=============================================================================*/

#include "UC1ALAudioPrivate.h"

#ifndef __EMSCRIPTEN__
#include <stdlib.h>		// setenv for the wave writer
#endif

/*-----------------------------------------------------------------------------
	Constants.
-----------------------------------------------------------------------------*/

enum
{
	UC1_MAX_SOURCES			= 32,		// Init: Sources.AddZeroed(Min(Channels,32)) (TU 0x0004d060)
	UC1_MAX_VIEWPORTS		= 4,
	UC1_MUSIC_HANDLES		= 4,		// MusicCue[4] (TU 0x0004a720)
	UC1_MUSIC_BUFFERS		= 4,
	UC1_MUSIC_BUFFER_FRAMES	= 32768,	// refilled from the game thread once a frame: 4 x 1 s at 32 kHz
};

// The decoded-wave cache (OpenAL buffers of decoded PCM) keeps at most this much; least recently used go first.
#define UC1_DECODED_BUDGET		(96<<20)

#define UC1_METRES_PER_UNIT		0.01875f	// Unreal units to DirectSound's metres (TU 0x00049d80)
#define UC1_DOPPLER_MAX_SPEED	23622.047f	// a listener faster than this leaves the cues' velocities as they are (TU 0x0004b63b)
#define UC1_OCCLUSION_FACTOR	0.35f		// an occluded source's radius factor (TU 0x00049d80)
#define UC1_RADIUS_MULTIPLIER	10.f		// a sound is heard up to ten times its radius (TU 0x0040d434)
#define UC1_LISTENER_ROLLOFF	0.5f		// IDirectSound_SetRolloffFactor(0.5) in SetViewport (TU 0x0004c070)
#define UC1_TALK_REPEAT			0.1			// a 2D SLOT_Talk sound does not restart within this (TU 0x00049d80)
#define UC1_HEADROOM_MB			600.f		// DirectSound's per-buffer headroom unless the sound has Headroom Boost

// The I3DL2 listener Init sets (TU 0x0004d060): DSI3DL2_ENVIRONMENT_PRESET_PADDEDCELL.
static const FUC2I3DL2 GUC1InitListener =
	{ TEXT("PaddedCell"), -1000, -6000, 0.0f, 0.17f, 0.10f, -1204, 0.001f, 207, 0.002f, 100.0f, 100.0f, 5000.0f };
// The listener of a zone without an I3DL2Listener: reverb off (TU 0x000480e0).
static const FUC2I3DL2 GUC1NoListener =
	{ TEXT("Off"), -10000, -10000, 0.0f, 0.1f, 0.5f, -10000, 0.0f, -10000, 0.0f, 0.0f, 0.0f, 5000.0f };

/*-----------------------------------------------------------------------------
	Run-time state.
-----------------------------------------------------------------------------*/

// An OpenAL source playing one track of a cue.
struct FUC1Voice
{
	ALuint		Source;
	INT			Inst;			// cue instance id, 0 = free
	INT			Track;
	DOUBLE		StartTime;
	ALuint		Buffer;			// the buffer it plays (queue mode: the last one queued)
	INT			BufferChannels, BufferRate;
};

struct FUC1TrackPlay
{
	INT				Voice;			// -1: none
	DOUBLE			StartAt;		// when the play event fires
	INT				LoopsLeft;		// UC2_LOOP_INFINITE = forever
	UBOOL			bStarted, bDone, bQueueMode;
	INT				Variation;
	FLOAT			VarVolume, VarPitch;
	TArray<FLOAT>	EventRandom;	// per event: the value a "random" event picked
};

// A playing cue (XACT's IXACTSoundCue).
struct FUC1CueInst
{
	INT						Id;
	INT						Sound, Cue;
	INT						Source;		// the Sources entry it plays through, -1: none
	UBOOL					b3D;		// on a 3D source away from the listener (mono voices)
	DOUBLE					StartTime;
	FString					Name;		// for the log
	TArray<FUC1TrackPlay>	Tracks;
};

// XBSource (0x60 bytes on the Xbox), with the cue instance standing for its XACT sound source and cue.
struct FUC1Source
{
	USound*		Sound;
	INT			Inst;			// cue instance id (0: no XACT source)
	AActor*		Actor;
	FVector		Location;
	FLOAT		Priority, Radius, ZoneRadius, UsedRadius, WantedRadius;
	DOUBLE		LastChange;
	FLOAT		Volume, FadeDuration, FadeTime;
	INT			FadeMode, Flags, Id;
	UBOOL		Started, Paused;
	INT			ViewportIndex;
	// What DirectSound had of it: the buffer volume, the 3D position (listener space, OpenAL axes, metres) and the
	// minimum distance.
	FLOAT		BufferMB;
	FVector		Position;
	FLOAT		MinDistance;
	FVector		Velocity;		// the 3D velocity UC1 gave the cue (OpenAL axes, metres per second)
};

// A music cue (PlayMusic): its wave streamed from its own file.
struct FUC1MusicSlot
{
	INT					Cue;		// cue index, -1 = free (the Xbox's MusicCue[])
	INT					Sound;
	FString				Song;
	FUC2VorbisStream	Stream;
	ALuint				Source;
	ALuint				Buffers[UC1_MUSIC_BUFFERS];
	UBOOL				bLoop, bEnded;
	FLOAT				BaseMB;		// the sound's own volume and headroom
	INT					WaitCue;	// a queued cue waiting for the cue of its sound layer to end (XACT state 4), -1 none
	FUC1MusicSlot() : Cue(-1), Sound(-1), Source(0), bLoop(0), bEnded(0), BaseMB(0.f), WaitCue(-1) { appMemzero( Buffers, sizeof(Buffers) ); }
};

struct FUC1CueStats
{
	INT Requested, Played, NoCue, Failed;
	FUC1CueStats() : Requested(0), Played(0), NoCue(0), Failed(0) {}
};

struct FUC1AudioState
{
	// OpenAL
	UBOOL					bDevice;
	ALCdevice*				Device;
	ALCcontext*				Context;
	UBOOL					bEFX, bEAXReverb, bLoopPoints;
	ALuint					Slot, Effect;
	TArray<FUC1Voice>		Voices;
	FUC1MusicSlot			Music[UC1_MUSIC_HANDLES];
	FString					Backend;
	DOUBLE					T0;				// appSeconds() when the device opened (capture time 0)

	// Cooked data
	FString					SoundsDir;
	FString					Suffix;			// "_DET" etc., empty for "int" (TU 0x00047ff0)
	FUC2SoundBank*			Bank;			// Everything.uc2cues
	TArray<FUC2WaveBank*>	WaveBanks;		// the registered wave banks' indexes (LoadWaveBank, TU 0x000499a0)
	TArray<FString>			RegisteredPackages;
	TMap<FString,INT>		LoggedOnce;
	INT						DecodedBytes, DecodedPeak, DecodedWaves, Evicted;

	// The Xbox subsystem's members (TU layout in the comments of UC1ALAudio.h's class)
	UViewport*				Viewport;
	DOUBLE					LastTime[UC1_MAX_VIEWPORTS];
	FVector					LastPosition[UC1_MAX_VIEWPORTS];
	FMatrix					ListenerWorldToCamera[UC1_MAX_VIEWPORTS];
	FVector					ListenerVelocity[UC1_MAX_VIEWPORTS];
	FPointRegion			RegionListener[UC1_MAX_VIEWPORTS];
	UBOOL					LastRealtime;
	UI3DL2Listener*			OldListener;
	UBOOL					bListenerSet;
	TArray<FUC1Source>		Sources;
	TArray<FUC1CueInst>		Insts;
	INT						NextInstId;
	UBOOL					AudioStats;
	FString					PendingSong, CurrentSong;
	UBOOL					bDeferMusic;
	TMap<FString,FUC1CueStats> Stats;
	TArray<class FUC1ALMovieStream*> MovieStreams;	// movie sound streams alive (detached when the device goes)

	FUC1AudioState() : bDevice(0), Device(NULL), Context(NULL), bEFX(0), bEAXReverb(0), bLoopPoints(0), Slot(0), Effect(0), T0(0.0),
		Bank(NULL), DecodedBytes(0), DecodedPeak(0), DecodedWaves(0), Evicted(0), Viewport(NULL), LastRealtime(0),
		OldListener(NULL), bListenerSet(0), NextInstId(1), AudioStats(0), bDeferMusic(0)
	{
		for( INT i=0; i<UC1_MAX_VIEWPORTS; i++ )
		{
			LastTime[i] = 0.0;
			LastPosition[i] = ListenerVelocity[i] = FVector(0,0,0);
			ListenerWorldToCamera[i] = FMatrix::Identity;
			RegionListener[i] = FPointRegion( NULL, INDEX_NONE, 0 );
		}
	}
};

/*-----------------------------------------------------------------------------
	Helpers.
-----------------------------------------------------------------------------*/

static FLOAT MBToGain( FLOAT MB )
{
	return MB<=-10000.f ? 0.f : appPow( 10.f, MB/2000.f );
}

// CalcVolume (TU 0x00048640): 0 is silence, else 1000*log10 of the volume clamped to [0.1,1].
static FLOAT CalcVolumeMB( FLOAT Volume )
{
	if( Volume==0.f )
		return -10000.f;
	return 1000.f * appLoge( Clamp( Volume, 0.1f, 1.f ) ) / appLoge( 10.f );
}

// DirectSound's inverse-distance law as the Xbox's DSOUND computes it (TU 0x00324ef8): no attenuation inside
// Min, -2000*log10(1 + Rolloff*(d/Min - 1)) beyond it, d clamped to Max.
static FLOAT DistanceMB( FLOAT Distance, FLOAT Min, FLOAT Max, FLOAT Rolloff )
{
	if( Distance<=Min )
		return 0.f;
	FLOAT D = ::Min( Distance, Max );
	FLOAT X = Rolloff * (D/Min - 1.f);
	return X<=0.f ? 0.f : -2000.f * appLoge( 1.f + X ) / appLoge( 10.f );
}

static FLOAT RandRange( INT Low, INT High )
{
	return Low==High ? (FLOAT)Low : Low + appFrand() * (High - Low);
}

// The repeated DevSound lines (each cue, each wave bank registered, each reverb change): only with -UFRONTLOG, and not
// when the ini suppresses DevSound.
static UBOOL DevSoundLog()
{
	return GUfrontLog && !FName::SafeSuppressed(NAME_DevSound);
}

static void CueLogf( UBOOL bOn, FUC1AudioState* S, const TCHAR* Fmt, ... )
{
	if( !bOn || !DevSoundLog() )
		return;
	TCHAR Buf[1024];
	GET_VARARGS( Buf, ARRAY_COUNT(Buf), Fmt, Fmt );
	debugf( NAME_DevSound, TEXT("UC1Audio: [%7.2f] %s"), (FLOAT)(appSeconds() - S->T0), Buf );
}

static void LogOnce( FUC1AudioState* S, const FString& Key, const FString& Message )
{
	if( S->LoggedOnce.Find( Key ) )
		return;
	S->LoggedOnce.Set( *Key, 1 );
	debugf( NAME_DevSound, TEXT("UC1Audio: %s"), *Message );
}

static FString UpperAnsi( const FString& In )
{
	return In.Caps();
}

/*-----------------------------------------------------------------------------
	Wave banks.
-----------------------------------------------------------------------------*/

// A registered wave bank's index (registration reads it), or -1.
static INT GetWaveBank( FUC1AudioState* S, const FString& Name )
{
	for( INT i=0; i<S->WaveBanks.Num(); i++ )
		if( S->WaveBanks(i)->Name==Name )
			return i;
	return -1;
}

static UBOOL IsRegistered( FUC1AudioState* S, const FString& BankName )
{
	return GetWaveBank( S, BankName )>=0;
}

// LoadWaveBank (TU 0x000499a0): a package's wave bank, <PKG>_<LANG> when the language has one, else <PKG>; once
// per package. Only registered banks play, as XACT plays no wave of a bank it does not have. The bank's name is the
// one in its index (at most 15 characters: ANNOUNCERMAIN_DET.uc2wb holds ANNOUNCERMAIN_D).
static void RegisterPackageBank( FUC1AudioState* S, const FString& Package )
{
	guard(RegisterPackageBank);
	FString Pkg = Package.Caps();
	for( INT i=0; i<S->RegisteredPackages.Num(); i++ )
		if( S->RegisteredPackages(i)==Pkg )
			return;
	new(S->RegisteredPackages) FString( Pkg );
	FString Stem = S->Suffix.Len() && GFileManager->FileSize( *(S->SoundsDir + Pkg + S->Suffix + TEXT(".uc2wb")) )>0
		? Pkg + S->Suffix : Pkg;
	FString File = Stem + TEXT(".uc2wb"), Error;
	FUC2WaveBank* Bank = new FUC2WaveBank;
	if( !UC2LoadWaveBank( *(S->SoundsDir + File), *Bank, Error ) )
	{
		delete Bank;
		LogOnce( S, FString(TEXT("pkg:")) + Pkg, FString::Printf( TEXT("package %s has no wave bank (%s)"), *Pkg, *Error ) );
		return;
	}
	if( IsRegistered( S, Bank->Name ) )
	{
		delete Bank;
		return;
	}
	Bank->File = File;
	INT Missing = 0;
	for( INT i=0; i<Bank->Waves.Num(); i++ )
		Missing += Bank->Waves(i).bMissing ? 1 : 0;
	if( DevSoundLog() )
		debugf( NAME_DevSound, TEXT("UC1Audio: registered wave bank %s (%s, %d waves%s%s) for package %s"), *Bank->Name, *File,
			Bank->Waves.Num(), Missing ? *FString::Printf( TEXT(", %d missing"), Missing ) : TEXT(""),
			Bank->bStream ? TEXT(", streamed music") : TEXT(""), *Pkg );
	S->WaveBanks.AddItem( Bank );
	unguard;
}

static FUC2Wave* ResolveVariation( FUC1AudioState* S, FUC2Variation& V, FUC2WaveBank** OutBank=NULL )
{
	if( !IsRegistered( S, V.BankName ) )
		return NULL;
	if( V.Bank<0 || V.Bank>=S->WaveBanks.Num() || S->WaveBanks(V.Bank)->Name!=V.BankName )
		V.Bank = GetWaveBank( S, V.BankName );
	if( V.Bank<0 )
		return NULL;
	FUC2WaveBank* Bank = S->WaveBanks(V.Bank);
	if( V.Entry<0 || V.Entry>=Bank->Waves.Num() || Bank->Waves(V.Entry).bMissing )
		return NULL;
	if( OutBank )
		*OutBank = Bank;
	return &Bank->Waves(V.Entry);
}

static INT BufferBytes( const FUC2Wave& W, UBOOL bMono )
{
	return W.Frames * (bMono ? 1 : Max( W.Channels, 1 )) * (INT)sizeof(SWORD);
}

static void FreeWaveBankBuffers( FUC1AudioState* S, FUC2WaveBank* Bank )
{
	for( INT i=0; i<Bank->Waves.Num(); i++ )
	{
		FUC2Wave& W = Bank->Waves(i);
		if( W.Buffer )		{ GAL.alDeleteBuffers( 1, &W.Buffer ); S->DecodedBytes -= BufferBytes( W, W.Channels!=2 ); }
		if( W.MonoBuffer )	{ GAL.alDeleteBuffers( 1, &W.MonoBuffer ); S->DecodedBytes -= BufferBytes( W, 1 ); }
		W.Buffer = W.MonoBuffer = 0;
	}
}

// Over UC1_DECODED_BUDGET bytes of decoded PCM, the least recently used buffers go until the cache is at 3/4 of
// it. A buffer a voice plays cannot go (OpenAL refuses to delete it); an evicted wave is decoded again on its next play.
static void TrimDecodedCache( FUC1AudioState* S )
{
	guard(TrimDecodedCache);
	INT Target = UC1_DECODED_BUDGET/4*3, Freed = 0, Count = 0;
	while( S->DecodedBytes > Target )
	{
		FUC2Wave* Oldest = NULL;
		for( INT b=0; b<S->WaveBanks.Num(); b++ )
			for( INT i=0; i<S->WaveBanks(b)->Waves.Num(); i++ )
			{
				FUC2Wave& W = S->WaveBanks(b)->Waves(i);
				if( (W.Buffer || W.MonoBuffer) && W.LastUsed>=0.0 && (!Oldest || W.LastUsed < Oldest->LastUsed) )
				{
					UBOOL bVoice = 0;
					for( INT v=0; v<S->Voices.Num() && !bVoice; v++ )
						bVoice = S->Voices(v).Inst && S->Voices(v).Buffer && (S->Voices(v).Buffer==W.Buffer || S->Voices(v).Buffer==W.MonoBuffer);
					if( bVoice )
						W.LastUsed = -1.0;
					else
						Oldest = &W;
				}
			}
		if( !Oldest )
			break;
		ALuint* Bufs[2] = { &Oldest->Buffer, &Oldest->MonoBuffer };
		for( INT k=0; k<2; k++ )
		{
			if( !*Bufs[k] )
				continue;
			GAL.alGetError();
			GAL.alDeleteBuffers( 1, Bufs[k] );
			if( GAL.alGetError()==AL_NO_ERROR )
			{
				INT Bytes = BufferBytes( *Oldest, k==1 || Oldest->Channels!=2 );
				S->DecodedBytes -= Bytes;
				Freed += Bytes;
				Count++;
				*Bufs[k] = 0;
			}
		}
		Oldest->LastUsed = (Oldest->Buffer || Oldest->MonoBuffer) ? -1.0 : 0.0;
	}
	for( INT b=0; b<S->WaveBanks.Num(); b++ )
		for( INT i=0; i<S->WaveBanks(b)->Waves.Num(); i++ )
			if( S->WaveBanks(b)->Waves(i).LastUsed<0.0 )
				S->WaveBanks(b)->Waves(i).LastUsed = appSeconds();
	S->Evicted += Count;
	if( DevSoundLog() )
		debugf( NAME_DevSound, TEXT("UC1Audio: decoded-wave cache over %d MB: %d buffers (%d KB) freed, %d KB left"),
			UC1_DECODED_BUDGET>>20, Count, Freed>>10, S->DecodedBytes>>10 );
	unguard;
}

// Decodes a wave into an OpenAL buffer on first use (mono downmix for 3D voices of stereo waves).
static ALuint EnsureBuffer( FUC1AudioState* S, FUC2WaveBank* Bank, FUC2Wave* W, UBOOL bMono )
{
	guard(EnsureBuffer);
	if( !S->bDevice || W->bDecodeFailed )
		return 0;
	UBOOL bDownmix = bMono && W->Channels==2;
	ALuint& Target = bDownmix ? W->MonoBuffer : W->Buffer;
	if( Target )
	{
		W->LastUsed = appSeconds();
		return Target;
	}
	if( Bank->bStream )
	{
		LogOnce( S, FString(TEXT("stream:")) + Bank->Name, FString::Printf( TEXT("%s is a streamed music bank: its cues play through PlayMusic"), *Bank->Name ) );
		return 0;
	}
	if( !Bank->bDataTried )
	{
		Bank->bDataTried = 1;
		DOUBLE ReadStart = appSeconds();
		if( !appLoadFileToArray( Bank->Data, *(S->SoundsDir + Bank->DataFile) ) )
			LogOnce( S, FString(TEXT("data:")) + Bank->DataFile, FString::Printf( TEXT("cannot read %s"), *(S->SoundsDir + Bank->DataFile) ) );
		else if( GUfrontLog )
			debugf( NAME_Log, TEXT("UC1Audio: [%7.2f] read wave pack %s (%i bytes) in %.0f ms"), (FLOAT)(appSeconds() - S->T0), *Bank->DataFile,
				Bank->Data.Num(), 1000.0 * (appSeconds() - ReadStart) );
	}
	if( W->Offset<0 || W->Size<=0 || W->Offset+W->Size > Bank->Data.Num() )
	{
		W->bDecodeFailed = 1;
		LogOnce( S, FString(TEXT("range:")) + W->Name, FString::Printf( TEXT("%s: wave %s outside its data file"), *Bank->File, *W->Name ) );
		return 0;
	}
	TArray<SWORD> Pcm;
	INT Channels = 0, Rate = 0;
	FString Error;
	if( !UC2DecodeVorbis( &Bank->Data(W->Offset), W->Size, Pcm, Channels, Rate, Error, W->Frames ) || !Channels )
	{
		W->bDecodeFailed = 1;
		LogOnce( S, FString(TEXT("dec:")) + W->Name, FString::Printf( TEXT("%s: %s does not decode (%s)"), *Bank->File, *W->Name, *Error ) );
		return 0;
	}
	INT Frames = Pcm.Num() / Channels;
	if( Frames!=W->Frames )
		LogOnce( S, FString(TEXT("len:")) + W->Name, FString::Printf( TEXT("%s: %s decodes to %d frames, the index says %d"), *Bank->File, *W->Name, Frames, W->Frames ) );
	if( bDownmix )
	{
		for( INT i=0; i<Frames; i++ )
			Pcm(i) = (SWORD)(((INT)Pcm(2*i) + (INT)Pcm(2*i+1)) / 2);
		Pcm.Remove( Frames, Pcm.Num()-Frames );
		Channels = 1;
	}
	GAL.alGetError();
	GAL.alGenBuffers( 1, &Target );
	GAL.alBufferData( Target, UC2ALFormat(Channels), Pcm.Num() ? &Pcm(0) : NULL, Pcm.Num()*sizeof(SWORD), Rate );
	// A loop region shorter than the wave: a looping cue repeats only it.
	if( S->bLoopPoints && W->LoopLength>0 && (W->LoopStart>0 || W->LoopStart+W->LoopLength<Frames) )
	{
		ALint Points[2] = { W->LoopStart, Min( W->LoopStart+W->LoopLength, Frames ) };
		GAL.alBufferiv( Target, AL_LOOP_POINTS_SOFT, Points );
	}
	if( GAL.alGetError()!=AL_NO_ERROR )
	{
		LogOnce( S, FString(TEXT("buf:")) + W->Name, FString::Printf( TEXT("%s: OpenAL refused the buffer of %s"), *Bank->File, *W->Name ) );
		if( Target )
			GAL.alDeleteBuffers( 1, &Target );
		Target = 0;
		W->bDecodeFailed = 1;
		return 0;
	}
	W->LastUsed = appSeconds();
	S->DecodedBytes += BufferBytes( *W, bDownmix || W->Channels!=2 );
	S->DecodedPeak = Max( S->DecodedPeak, S->DecodedBytes );
	S->DecodedWaves++;
	if( S->DecodedBytes > UC1_DECODED_BUDGET )
	{
		W->LastUsed = -1.0;		// not the buffer about to play
		TrimDecodedCache( S );
	}
	return Target;
	unguard;
}

// GetSoundCueIndexFromFriendlyName: -1 when the bank has no such cue.
static INT FindCue( FUC1AudioState* S, const FString& Name )
{
	if( !S->Bank )
		return -1;
	const INT* Cue = S->Bank->CueIndex.Find( Name );
	return Cue ? *Cue : -1;
}

/*-----------------------------------------------------------------------------
	Cue instances: what XACT does with a played cue (tracks, variations, events).
-----------------------------------------------------------------------------*/

static FUC1CueInst* FindInst( FUC1AudioState* S, INT Id )
{
	for( INT i=0; i<S->Insts.Num(); i++ )
		if( S->Insts(i).Id==Id )
			return &S->Insts(i);
	return NULL;
}

static void ReleaseVoice( FUC1AudioState* S, INT VoiceIndex )
{
	FUC1Voice& V = S->Voices(VoiceIndex);
	GAL.alSourceStop( V.Source );
	GAL.alSourcei( V.Source, AL_BUFFER, 0 );
	GAL.alSourcei( V.Source, AL_LOOPING, AL_FALSE );
	if( S->bEFX )
		GAL.alSource3i( V.Source, AL_AUXILIARY_SEND_FILTER, AL_EFFECTSLOT_NULL, 0, AL_FILTER_NULL );
	V.Inst = 0;
	V.Track = 0;
	V.Buffer = 0;
}

// A free voice, else the oldest (the sources' priorities already chose what plays; the pool is larger than them).
static INT AllocVoice( FUC1AudioState* S )
{
	INT Oldest = -1;
	for( INT i=0; i<S->Voices.Num(); i++ )
	{
		if( !S->Voices(i).Inst )
			return i;
		if( Oldest<0 || S->Voices(i).StartTime < S->Voices(Oldest).StartTime )
			Oldest = i;
	}
	if( Oldest<0 )
		return -1;
	FUC1CueInst* Inst = FindInst( S, S->Voices(Oldest).Inst );
	if( Inst && S->Voices(Oldest).Track<Inst->Tracks.Num() )
	{
		Inst->Tracks(S->Voices(Oldest).Track).Voice = -1;
		Inst->Tracks(S->Voices(Oldest).Track).bDone = 1;
	}
	ReleaseVoice( S, Oldest );
	return Oldest;
}

// Weighted choice among the playable variations of a play event, by the event's playlist type.
static INT ChooseVariation( FUC1AudioState* S, FUC2Track& T )
{
	TArray<INT> Cand;
	UBOOL bAnyWeight = 0;
	for( INT i=0; i<T.Variations.Num(); i++ )
		if( ResolveVariation( S, T.Variations(i) ) )
		{
			Cand.AddItem( i );
			bAnyWeight |= T.Variations(i).Weight>=0;
		}
	if( !Cand.Num() )
		return -1;
	if( Cand.Num()==1 )
		return T.LastVariation = Cand(0);
	#define WEIGHT(i) (bAnyWeight ? (T.Variations(i).Weight>=0 ? T.Variations(i).Weight : 10000) : 1)
	INT Pick = -1;
	switch( T.Playlist )
	{
		case PL_Ordered:
		case PL_OrderedFromRandom:
		{
			TArray<INT> Order = Cand;
			for( INT a=1; a<Order.Num(); a++ )
				for( INT b=a; b>0 && WEIGHT(Order(b)) > WEIGHT(Order(b-1)); b-- )
					Exchange( Order(b), Order(b-1) );
			INT Pos = Order.FindItemIndex( T.LastVariation );
			if( Pos==INDEX_NONE )
				Pick = T.Playlist==PL_OrderedFromRandom ? Order( appRand() % Order.Num() ) : Order(0);
			else
				Pick = Order( (Pos+1) % Order.Num() );
			break;
		}
		case PL_Shuffle:
		{
			for( INT i=T.Bag.Num()-1; i>=0; i-- )
				if( Cand.FindItemIndex( T.Bag(i) )==INDEX_NONE )
					T.Bag.Remove( i );
			if( !T.Bag.Num() )
				T.Bag = Cand;
			INT k = appRand() % T.Bag.Num();
			Pick = T.Bag(k);
			T.Bag.Remove( k );
			break;
		}
		case PL_ParameterControlled:
			Pick = Cand(0);
			break;
		default:	// PL_Random, PL_RandomNoRepeat
		{
			INT Total = 0;
			for( INT i=0; i<Cand.Num(); i++ )
				if( !(T.Playlist==PL_RandomNoRepeat && Cand(i)==T.LastVariation) )
					Total += WEIGHT(Cand(i));
			INT R = Total>0 ? appRand() % Total : 0;
			for( INT i=0; i<Cand.Num() && Pick<0; i++ )
			{
				if( T.Playlist==PL_RandomNoRepeat && Cand(i)==T.LastVariation )
					continue;
				R -= WEIGHT(Cand(i));
				if( R<0 )
					Pick = Cand(i);
			}
			if( Pick<0 )
				Pick = Cand(0);
			break;
		}
	}
	#undef WEIGHT
	return T.LastVariation = Pick;
}

// The value of a track's Set Volume / Set Pitch events at Elapsed seconds since the cue started.
static FLOAT EventsValue( const FUC2Track& T, const FUC1TrackPlay& P, BYTE Kind, FLOAT Elapsed )
{
	FLOAT Value = 0.f;
	for( INT i=0; i<T.Events.Num(); i++ )
	{
		const FUC2Event& E = T.Events(i);
		if( E.Kind!=Kind || Elapsed*1000.f < E.Time )
			continue;
		FLOAT V;
		if( E.Mode==EM_Random )
			V = P.EventRandom(i);
		else if( E.Mode==EM_Fade && E.Duration>0 )
		{
			FLOAT F = Clamp( (Elapsed*1000.f - E.Time) / E.Duration, 0.f, 1.f );
			if( E.Steps>0 )
				F = (FLOAT)appFloor( F*E.Steps ) / E.Steps;
			V = E.Low + (E.High-E.Low)*F;
		}
		else
			V = E.Low;
		Value = E.bRelative ? Value + V : V;
	}
	return Value;
}

// Gain and position of one voice: the sound's own volume (variation, events) clamped at 0 dB, the headroom, the
// source's buffer volume (the game's SetVolume) and, on a 3D source, DirectSound's distance attenuation with the
// minimum distance the game set and the listener's rolloff times the sound's.
static void UpdateVoice( FUC1AudioState* S, FUC1CueInst& Inst, INT TrackIndex, DOUBLE Now )
{
	FUC1TrackPlay& P = Inst.Tracks(TrackIndex);
	if( P.Voice<0 )
		return;
	FUC1Voice& V = S->Voices(P.Voice);
	FUC2Sound& Snd = S->Bank->Sounds(Inst.Sound);
	FUC2Track& T = Snd.Tracks(TrackIndex);
	FLOAT Elapsed = (FLOAT)(Now - Inst.StartTime);
	FLOAT MB = ::Min( Snd.Volume + P.VarVolume + EventsValue( T, P, EV_SetVolume, Elapsed ), 0.f );
	if( !Snd.bHeadroomBoost )
		MB -= UC1_HEADROOM_MB;
	FVector Pos(0,0,0);
	if( Inst.Source>=0 && Inst.Source<S->Sources.Num() )
	{
		FUC1Source& Src = S->Sources(Inst.Source);
		MB += Src.BufferMB;
		if( Inst.b3D )
		{
			Pos = Src.Position;
			FLOAT Rolloff = UC1_LISTENER_ROLLOFF * (Snd.bIs3D ? Snd.Rolloff : 1.f);
			MB += DistanceMB( Pos.Size(), Src.MinDistance, Snd.bIs3D ? ::Max( Snd.MaxDistance, 1e9f ) : 1e9f, Rolloff );
		}
	}
	MB = Clamp( MB, -10000.f, 0.f );
	GAL.alSourcef( V.Source, AL_GAIN, MBToGain( MB ) );
	GAL.alSourcef( V.Source, AL_PITCH, Clamp( appPow( 2.f, (Snd.Pitch + P.VarPitch + EventsValue( T, P, EV_SetPitch, Elapsed ))/1200.f ), 0.01f, 16.f ) );
	GAL.alSource3f( V.Source, AL_POSITION, Pos.X, Pos.Y, Pos.Z );
	FVector Vel = Inst.b3D && Inst.Source>=0 && Inst.Source<S->Sources.Num() ? S->Sources(Inst.Source).Velocity : FVector(0,0,0);
	GAL.alSource3f( V.Source, AL_VELOCITY, Vel.X, Vel.Y, Vel.Z );
}

static void StartTrack( FUC1AudioState* S, FUC1CueInst& Inst, INT TrackIndex, DOUBLE Now )
{
	guard(StartTrack);
	FUC1TrackPlay& P = Inst.Tracks(TrackIndex);
	FUC2Sound& Snd = S->Bank->Sounds(Inst.Sound);
	FUC2Track& T = Snd.Tracks(TrackIndex);
	P.bStarted = 1;
	P.Variation = ChooseVariation( S, T );
	if( P.Variation<0 )
	{
		P.bDone = 1;
		return;
	}
	FUC2WaveBank* WB = NULL;
	FUC2Wave* W = ResolveVariation( S, T.Variations(P.Variation), &WB );
	ALuint Buffer = W ? EnsureBuffer( S, WB, W, Inst.b3D ) : 0;
	if( !Buffer )
	{
		P.bDone = 1;
		return;
	}
	INT VoiceIndex = AllocVoice( S );
	if( VoiceIndex<0 )
	{
		P.bDone = 1;
		return;
	}
	FUC1Voice& V = S->Voices(VoiceIndex);
	V.Inst		= Inst.Id;
	V.Track		= TrackIndex;
	V.StartTime	= Now;
	V.Buffer	= Buffer;
	V.BufferChannels = (W->Channels==2 && !Inst.b3D) ? 2 : 1;
	V.BufferRate = W->Rate;
	P.Voice = VoiceIndex;
	P.VarVolume = RandRange( T.VolLow, T.VolHigh );
	P.VarPitch = RandRange( T.PitchLow, T.PitchHigh );
	// Looping: infinite on one wave = the source loops it; a counted loop, or a new variation on every loop,
	// queues one wave per pass.
	P.bQueueMode = T.Loops!=0 && (T.Loops!=UC2_LOOP_INFINITE || T.bNewVariation);
	GAL.alSourcei( V.Source, AL_BUFFER, 0 );
	if( P.bQueueMode )
	{
		GAL.alSourcei( V.Source, AL_LOOPING, AL_FALSE );
		GAL.alSourceQueueBuffers( V.Source, 1, &Buffer );
		if( P.LoopsLeft>0 )
		{
			GAL.alSourceQueueBuffers( V.Source, 1, &Buffer );
			if( P.LoopsLeft!=UC2_LOOP_INFINITE )
				P.LoopsLeft--;
		}
	}
	else
	{
		GAL.alSourcei( V.Source, AL_BUFFER, Buffer );
		GAL.alSourcei( V.Source, AL_LOOPING, T.Loops==UC2_LOOP_INFINITE ? AL_TRUE : AL_FALSE );
	}
	// The zone's I3DL2 reverb takes every 3D voice at the sound's send level.
	if( S->bEFX )
	{
		if( Inst.b3D )
			GAL.alSource3i( V.Source, AL_AUXILIARY_SEND_FILTER, S->Slot, 0, AL_FILTER_NULL );
		else
			GAL.alSource3i( V.Source, AL_AUXILIARY_SEND_FILTER, AL_EFFECTSLOT_NULL, 0, AL_FILTER_NULL );
	}
	UpdateVoice( S, Inst, TrackIndex, Now );
	if( !(Inst.Source>=0 && S->Sources(Inst.Source).Paused) )
		GAL.alSourcePlay( V.Source );
	unguard;
}

// Advances a cue instance; returns 0 when it has finished.
static UBOOL UpdateInst( FUC1AudioState* S, FUC1CueInst& Inst, DOUBLE Now )
{
	guard(UpdateInst);
	UBOOL bAlive = 0;
	FUC2Sound& Snd = S->Bank->Sounds(Inst.Sound);
	for( INT t=0; t<Inst.Tracks.Num(); t++ )
	{
		FUC1TrackPlay& P = Inst.Tracks(t);
		if( P.bDone )
			continue;
		if( !P.bStarted )
		{
			if( Now >= P.StartAt )
				StartTrack( S, Inst, t, Now );
			if( !P.bDone )
				bAlive = 1;
			continue;
		}
		FUC1Voice& V = S->Voices(P.Voice);
		FUC2Track& T = Snd.Tracks(t);
		if( P.bQueueMode )
		{
			ALint Processed = 0;
			GAL.alGetSourcei( V.Source, AL_BUFFERS_PROCESSED, &Processed );
			while( Processed-- > 0 )
			{
				ALuint Done = 0;
				GAL.alSourceUnqueueBuffers( V.Source, 1, &Done );
				if( P.LoopsLeft>0 )
				{
					GAL.alSourceQueueBuffers( V.Source, 1, &V.Buffer );
					if( P.LoopsLeft!=UC2_LOOP_INFINITE )
						P.LoopsLeft--;
				}
			}
		}
		ALint State = AL_STOPPED;
		GAL.alGetSourcei( V.Source, AL_SOURCE_STATE, &State );
		if( State==AL_STOPPED )
		{
			ReleaseVoice( S, P.Voice );
			P.Voice = -1;
			P.bDone = 1;
			continue;
		}
		UpdateVoice( S, Inst, t, Now );
		bAlive = 1;
	}
	return bAlive;
	unguard;
}

static void RemoveInst( FUC1AudioState* S, INT Index )
{
	FUC1CueInst& Inst = S->Insts(Index);
	for( INT t=0; t<Inst.Tracks.Num(); t++ )
		if( Inst.Tracks(t).Voice>=0 && S->bDevice )
			ReleaseVoice( S, Inst.Tracks(t).Voice );
	S->Insts.Remove( Index );
}

static void StopInstById( FUC1AudioState* S, INT Id )
{
	for( INT i=0; i<S->Insts.Num(); i++ )
		if( S->Insts(i).Id==Id )
		{
			RemoveInst( S, i );
			return;
		}
}

// IXACTSoundBank_Play: a cue instance of the cue's (first) sound; 0 when nothing of it can play.
static INT StartInst( FUC1AudioState* S, INT CueIndex, INT Source, UBOOL b3D, const FString& Name )
{
	guard(StartInst);
	FUC2Cue& Cue = S->Bank->Cues(CueIndex);
	if( !Cue.Sounds.Num() )
		return 0;
	INT SoundIndex = Cue.Sounds(0);
	if( Cue.Sounds.Num()>1 )
	{
		INT Total = 0;
		for( INT i=0; i<Cue.Sounds.Num(); i++ )
			Total += Cue.Weights(i)>=0 ? Cue.Weights(i) : 1;
		INT R = Total>0 ? appRand() % Total : 0;
		for( INT i=0; i<Cue.Sounds.Num(); i++ )
		{
			R -= Cue.Weights(i)>=0 ? Cue.Weights(i) : 1;
			if( R<0 ) { SoundIndex = Cue.Sounds(i); break; }
		}
	}
	FUC2Sound& Snd = S->Bank->Sounds(SoundIndex);
	DOUBLE Now = appSeconds();
	FUC1CueInst* Inst = new(S->Insts) FUC1CueInst;
	Inst->Id		= S->NextInstId++;
	Inst->Sound		= SoundIndex;
	Inst->Cue		= CueIndex;
	Inst->Source	= Source;
	Inst->b3D		= b3D;
	Inst->StartTime	= Now;
	Inst->Name		= Name;
	for( INT t=0; t<Snd.Tracks.Num(); t++ )
	{
		FUC2Track& T = Snd.Tracks(t);
		FUC1TrackPlay* P = new(Inst->Tracks) FUC1TrackPlay;
		P->Voice		= -1;
		P->bStarted		= 0;
		P->bDone		= !T.bHasPlay;
		P->bQueueMode	= 0;
		P->Variation	= -1;
		P->VarVolume	= P->VarPitch = 0.f;
		P->LoopsLeft	= T.Loops;
		P->StartAt		= Now + (T.PlayTime + (T.Delay>0 ? appFrand()*T.Delay : 0.f)) / 1000.0;
		for( INT e=0; e<T.Events.Num(); e++ )
			P->EventRandom.AddItem( RandRange( T.Events(e).Low, T.Events(e).High ) );
	}
	INT Id = Inst->Id;
	INT Index = S->Insts.Num()-1;
	if( !UpdateInst( S, S->Insts(Index), Now ) )
	{
		RemoveInst( S, Index );
		return 0;
	}
	return Id;
	unguard;
}

/*-----------------------------------------------------------------------------
	UUC1ALAudioSubsystem.
-----------------------------------------------------------------------------*/

IMPLEMENT_CLASS(UUC1ALAudioSubsystem);

UUC1ALAudioSubsystem::UUC1ALAudioSubsystem()
{
	State = NULL;
}

void UUC1ALAudioSubsystem::StaticConstructor()
{
	guard(UUC1ALAudioSubsystem::StaticConstructor);
	new(GetClass(),TEXT("UsePrecache"),   RF_Public)UBoolProperty  (CPP_PROPERTY(UsePrecache),   TEXT("Audio"), CPF_Config );
	new(GetClass(),TEXT("ReverseStereo"), RF_Public)UBoolProperty  (CPP_PROPERTY(ReverseStereo), TEXT("Audio"), CPF_Config );
	new(GetClass(),TEXT("Channels"),      RF_Public)UIntProperty   (CPP_PROPERTY(Channels),      TEXT("Audio"), CPF_Config );
	new(GetClass(),TEXT("MusicVolume"),   RF_Public)UFloatProperty (CPP_PROPERTY(MusicVolume),   TEXT("Audio"), CPF_Config );
	new(GetClass(),TEXT("SoundVolume"),   RF_Public)UFloatProperty (CPP_PROPERTY(SoundVolume),   TEXT("Audio"), CPF_Config );
	new(GetClass(),TEXT("VoiceVolume"),   RF_Public)UFloatProperty (CPP_PROPERTY(VoiceVolume),   TEXT("Audio"), CPF_Config );
	new(GetClass(),TEXT("OutputDevice"),  RF_Public)UStrProperty   (CPP_PROPERTY(OutputDevice),  TEXT("Audio"), CPF_Config );
	new(GetClass(),TEXT("Backends"),      RF_Public)UStrProperty   (CPP_PROPERTY(Backends),      TEXT("Audio"), CPF_Config );
	new(GetClass(),TEXT("WaveFile"),      RF_Public)UStrProperty   (CPP_PROPERTY(WaveFile),      TEXT("Audio"), CPF_Config );
	new(GetClass(),TEXT("MaxVoices"),     RF_Public)UIntProperty   (CPP_PROPERTY(MaxVoices),     TEXT("Audio"), CPF_Config );
	new(GetClass(),TEXT("UseEFX"),        RF_Public)UBoolProperty  (CPP_PROPERTY(UseEFX),        TEXT("Audio"), CPF_Config );
	new(GetClass(),TEXT("UseHRTF"),       RF_Public)UBoolProperty  (CPP_PROPERTY(UseHRTF),       TEXT("Audio"), CPF_Config );
	new(GetClass(),TEXT("CueLog"),        RF_Public)UBoolProperty  (CPP_PROPERTY(CueLog),        TEXT("Audio"), CPF_Config );
	// Compiled defaults = the disc's [XBoxAudio.XBoxAudioSubsystem] and this port's keys of Default.ini.
	Channels	= 32;
	MusicVolume	= 0.7f;
	SoundVolume	= 1.f;
	VoiceVolume	= 1.f;
	MaxVoices	= 48;
#if defined(__ANDROID__)
	Backends	= TEXT("opensl");
#elif !defined(__EMSCRIPTEN__) && !defined(_WIN32)
	// openal-soft's own Linux order, made explicit; the null and wave backends are never chosen unless asked for.
	Backends	= TEXT("pipewire,pulse,alsa,oss");
#endif
	UseEFX		= 1;
	UseHRTF		= 0;
	CueLog		= 1;
	unguard;
}

// PostEditChange (TU 0x00049130): the menu's `set ini:Engine.Engine.AudioDevice <Volume>` lands here; the music
// category takes the new music volume at once.
void UUC1ALAudioSubsystem::PostEditChange()
{
	guard(UUC1ALAudioSubsystem::PostEditChange);
	Super::PostEditChange();
	SoundVolume = Clamp( SoundVolume, 0.f, 1.f );
	MusicVolume = Clamp( MusicVolume, 0.f, 1.f );
	VoiceVolume = Clamp( VoiceVolume, 0.f, 1.f );
	unguard;
}

static void UpdateMusic( UUC1ALAudioSubsystem* Audio, FUC1AudioState* S );

UBOOL UUC1ALAudioSubsystem::Init()
{
	guard(UUC1ALAudioSubsystem::Init);
	if( State )
		return 1;
	State = new FUC1AudioState;
	FUC1AudioState* S = State;
	S->bDeferMusic = 1;

	// The cooked data beside the game's content: <root>/Sounds, <root>/Music (System/ is the working directory).
	S->SoundsDir = TEXT("../Sounds/");
	// LanguageChange (TU 0x00047ff0): "_" + the language upper-cased unless it is "int".
	FString Lang = UObject::GetLanguage();
	S->Suffix = Lang.Locs()==TEXT("int") ? FString() : FString(TEXT("_")) + Lang.Caps();

	// Render to a file instead of a device (tests): OpenAL Soft's wave writer, chosen through its configuration
	// before the library starts. -ini:System:[UC1ALAudio.UC1ALAudioSubsystem]:WaveFile=<file> sets it.
	FString Wave = WaveFile;
#ifndef __EMSCRIPTEN__
	if( Wave.Len() )
	{
		FString Conf = FString(appBaseDir()) + TEXT("UC1ALAudio-wave.conf");
		FString Text = FString::Printf( TEXT("[general]\ndrivers=wave\n[wave]\nfile=%s\n"), *Wave );
		if( appSaveStringToFile( Text, *Conf ) )
		{
#ifdef _WIN32
			_putenv( appToAnsi(*(FString(TEXT("ALSOFT_CONF=")) + Conf)) );
			_putenv( "ALSOFT_DRIVERS=wave" );
#else
			setenv( "ALSOFT_CONF", appToAnsi(*Conf), 1 );
			setenv( "ALSOFT_DRIVERS", "wave", 1 );
#endif
		}
	}
#endif

	// The sound bank (Init reads Everything.xsb whole, TU 0x0004d060).
	FString Error;
	S->Bank = new FUC2SoundBank;
	FString BankPath = S->SoundsDir + TEXT("Everything.uc2cues");
	if( !UC2LoadSoundBank( *BankPath, *S->Bank, Error ) )
	{
		debugf( NAME_Init, TEXT("UC1ALAudio: no cue table (%s): sound is off. tools/cook-audio.py cooks it from the disc's Sounds/Everything.xsb"), *Error );
		delete S->Bank;
		S->Bank = NULL;
	}
	if( S->Bank )
		debugf( NAME_Init, TEXT("UC1ALAudio: cue table %s: %d cues, %d sounds; language suffix %s"), *BankPath,
			S->Bank->Cues.Num(), S->Bank->Sounds.Num(), S->Suffix.Len() ? *S->Suffix : TEXT("none") );
	// The music bank is registered at start-up (D:\sounds\Music.xwb).
	RegisterPackageBank( S, TEXT("MUSIC") );

	FString Why;
	if( !S->Bank || !UC2ALBind( Why ) )
	{
		if( S->Bank )
			debugf( NAME_Init, TEXT("UC1ALAudio: %s: sound is off"), *Why );
		USound::Audio = this;
		return 1;
	}

	// The backend order: explicit, and what the log reports against. OpenAL Soft reads ALSOFT_DRIVERS when it first
	// opens a device; a value already in the environment (a test's "null", the wave writer's "wave") or an empty
	// Backends= leaves the choice to it.
	FString Order;
#ifndef __EMSCRIPTEN__
	const ANSICHAR* EnvDrivers = getenv( "ALSOFT_DRIVERS" );
	if( EnvDrivers && *EnvDrivers )
		Order = FString(appFromAnsi(EnvDrivers)) + TEXT(" (ALSOFT_DRIVERS)");
	else if( Backends.Len() )
	{
#ifdef _WIN32
		_putenv( appToAnsi(*(FString(TEXT("ALSOFT_DRIVERS=")) + Backends)) );
#else
		setenv( "ALSOFT_DRIVERS", appToAnsi(*Backends), 1 );
#endif
		Order = Backends;
	}
#else
	Order = TEXT("web (the only backend of the web build)");
#endif
	UC2ALCaptureLog( 1 );
	S->Device = GAL.alcOpenDevice( OutputDevice.Len() ? appToAnsi(*OutputDevice) : NULL );
	TArray<FString> Problems;
	FString BackendLine = UC2ALBackendReport( *Order, S->Backend, Problems );
	UC2ALCaptureLog( 0 );
	debugf( NAME_Init, TEXT("UC1ALAudio: OpenAL Soft backends: %s"), *BackendLine );
	for( INT i=0; i<Problems.Num(); i++ )
		debugf( NAME_Init, TEXT("UC1ALAudio: openal-soft said: %s"), *Problems(i) );
	if( !S->Device )
	{
		debugf( NAME_Init, TEXT("UC1ALAudio: OpenAL could not open %s: sound is off"),
			OutputDevice.Len() ? *FString::Printf(TEXT("device \"%s\""), *OutputDevice) : TEXT("an output device") );
		USound::Audio = this;
		return 1;
	}
	// HRTF asked for explicitly, on or off (left to itself OpenAL Soft turns it on when it believes the output is
	// headphones); UseHRTF=True also asks for the stereo-HRTF output mode.
	ALCint Attribs[16] = { ALC_MAX_AUXILIARY_SENDS, 1, 0 };
	INT n = 2;
	const UBOOL bHasHRTF = GAL.alcIsExtensionPresent( S->Device, "ALC_SOFT_HRTF" );
	if( bHasHRTF )
	{
		Attribs[n++] = ALC_HRTF_SOFT;
		Attribs[n++] = UseHRTF ? ALC_TRUE : ALC_FALSE;
		if( UseHRTF && GAL.alcIsExtensionPresent( S->Device, "ALC_SOFT_output_mode" ) )
		{
			Attribs[n++] = ALC_OUTPUT_MODE_SOFT;
			Attribs[n++] = ALC_STEREO_HRTF_SOFT;
		}
	}
	// The Xbox mixed every voice at 0 dB mix-bin headroom (XACT's engine start, TU 0x002c96a4), so loud moments add
	// up past full scale; OpenAL Soft's limiter takes those peaks on every output format (its own default only
	// covers integer ones).
	const UBOOL bHasLimiter = GAL.alcIsExtensionPresent( S->Device, "ALC_SOFT_output_limiter" );
	if( bHasLimiter )
	{
		Attribs[n++] = ALC_OUTPUT_LIMITER_SOFT;
		Attribs[n++] = ALC_TRUE;
	}
	Attribs[n] = 0;
	S->Context = GAL.alcCreateContext( S->Device, Attribs );
	if( !S->Context || !GAL.alcMakeContextCurrent( S->Context ) )
	{
		debugf( NAME_Init, TEXT("UC1ALAudio: OpenAL could not create a context: sound is off") );
		if( S->Context )
			GAL.alcDestroyContext( S->Context );
		GAL.alcCloseDevice( S->Device );
		S->Context = NULL;
		S->Device = NULL;
		USound::Audio = this;
		return 1;
	}
	S->bDevice = 1;
	UC2ALWatchAppBackground( S->Device, 1 );
	S->T0 = appSeconds();
	GAL.alDistanceModel( AL_NONE );		// DirectSound's distance law is computed in UpdateVoice
	// DirectSound's Doppler: factor 1 (the listener's default and every sound's 3D record) and OpenAL's speed of sound,
	// DirectSound's; the listener stays still (TU 0x0004d060) and Update gives each 3D cue a velocity.
	GAL.alDopplerFactor( 1.f );
	S->bLoopPoints = GAL.alIsExtensionPresent( "AL_SOFT_loop_points" );

	// The voice pool and the four music sources.
	INT Want = Clamp( MaxVoices, 8, 255 );
	for( INT i=0; i<Want; i++ )
	{
		ALuint Src = 0;
		GAL.alGetError();
		GAL.alGenSources( 1, &Src );
		if( GAL.alGetError()!=AL_NO_ERROR )
			break;
		FUC1Voice* V = new(S->Voices) FUC1Voice;
		appMemzero( V, sizeof(FUC1Voice) );
		V->Source = Src;
		GAL.alSourcei( Src, AL_SOURCE_RELATIVE, AL_TRUE );
	}
	for( INT i=0; i<UC1_MUSIC_HANDLES; i++ )
	{
		GAL.alGenSources( 1, &S->Music[i].Source );
		GAL.alGenBuffers( UC1_MUSIC_BUFFERS, S->Music[i].Buffers );
		GAL.alSourcei( S->Music[i].Source, AL_SOURCE_RELATIVE, AL_TRUE );
		GAL.alSource3f( S->Music[i].Source, AL_POSITION, 0.f, 0.f, 0.f );
	}

	// The I3DL2 reverb through EFX, with the listener Init sets.
	if( UseEFX && GAL.alcIsExtensionPresent( S->Device, "ALC_EXT_EFX" ) && UC2ALBindEFX() )
	{
		GAL.alGetError();
		GAL.alGenAuxiliaryEffectSlots( 1, &S->Slot );
		GAL.alGenEffects( 1, &S->Effect );
		GAL.alEffecti( S->Effect, AL_EFFECT_TYPE, AL_EFFECT_EAXREVERB );
		S->bEAXReverb = GAL.alGetError()==AL_NO_ERROR;
		UBOOL bReverb = S->bEAXReverb;
		if( !bReverb )
		{
			GAL.alEffecti( S->Effect, AL_EFFECT_TYPE, AL_EFFECT_REVERB );
			bReverb = GAL.alGetError()==AL_NO_ERROR;
		}
		S->bEFX = S->Slot && S->Effect && bReverb;
		if( S->bEFX )
		{
			UC2ALLoadReverb( S->Effect, S->bEAXReverb, GUC1InitListener );
			GAL.alAuxiliaryEffectSloti( S->Slot, AL_EFFECTSLOT_EFFECT, S->Effect );
		}
	}

	// The sources (Sources.AddZeroed(Min(Channels,32))).
	S->Sources.AddZeroed( Clamp( Channels, 1, (INT)UC1_MAX_SOURCES ) );

	const ALchar* DeviceName = GAL.alcGetString( S->Device, ALC_ALL_DEVICES_SPECIFIER );
	if( !DeviceName )
		DeviceName = GAL.alcGetString( S->Device, ALC_DEVICE_SPECIFIER );
	ALCint OutRate = 0;
	GAL.alcGetIntegerv( S->Device, ALC_FREQUENCY, 1, &OutRate );
	ALCint HRTFActive = 0;
	if( bHasHRTF )
		GAL.alcGetIntegerv( S->Device, ALC_HRTF_SOFT, 1, &HRTFActive );
	ALCint LimiterOn = 0;
	if( bHasLimiter )
		GAL.alcGetIntegerv( S->Device, ALC_OUTPUT_LIMITER_SOFT, 1, &LimiterOn );
	debugf( NAME_Init, TEXT("UC1ALAudio: %s on \"%s\" (backend %s) at %d Hz: %d sources, %d voices, reverb %s, HRTF %s, output limiter %s%s"),
		appFromAnsi((const ANSICHAR*)GAL.alGetString( AL_VERSION )), appFromAnsi(DeviceName ? DeviceName : ""),
		S->Backend.Len() ? *S->Backend : TEXT("unknown"), OutRate, S->Sources.Num(), S->Voices.Num(),
		!S->bEFX ? TEXT("off (no EFX: dry sound)") : S->bEAXReverb ? TEXT("EFX (EAX reverb)") : TEXT("EFX (standard reverb)"),
		HRTFActive ? TEXT("on") : TEXT("off"), LimiterOn ? TEXT("on") : TEXT("off"), Wave.Len() ? *FString::Printf( TEXT(", writing %s"), *Wave ) : TEXT("") );
	// The UseHRTF read and what OpenAL Soft made of it (no data set, or a device without the stereo-HRTF mode, says no).
	if( !bHasHRTF )
		debugf( NAME_Init, TEXT("UC1ALAudio: HRTF not supported by this OpenAL (UseHRTF=%s)"), UseHRTF ? TEXT("True") : TEXT("False") );
	else
	{
		ALCint Status = 0;
		GAL.alcGetIntegerv( S->Device, ALC_HRTF_STATUS_SOFT, 1, &Status );
		const ALCchar* HRTFName = HRTFActive ? GAL.alcGetString( S->Device, ALC_HRTF_SPECIFIER_SOFT ) : NULL;
		debugf( NAME_Init, TEXT("UC1ALAudio: HRTF %s; HRTF is %s%s (status 0x%x)"),
			UseHRTF ? TEXT("requested (UseHRTF=True)") : TEXT("off (UseHRTF=False)"), HRTFActive ? TEXT("ACTIVE") : TEXT("inactive"),
			HRTFName ? *FString::Printf( TEXT(", data set \"%s\""), appFromAnsi(HRTFName) ) : TEXT(""), Status );
	}
	debugf( NAME_Init, TEXT("UC1ALAudio: volumes: music %.2f, sound %.2f, voice %.2f"), MusicVolume, SoundVolume, VoiceVolume );
	USound::Audio = this;
	return 1;
	unguard;
}

static void DetachMovieStreams( FUC1AudioState* S );

void UUC1ALAudioSubsystem::Destroy()
{
	guard(UUC1ALAudioSubsystem::Destroy);
	if( State )
	{
		FUC1AudioState* S = State;
		USound::Audio = NULL;
		DetachMovieStreams( S );
		if( S->bDevice )
		{
			while( S->Insts.Num() )
				RemoveInst( S, S->Insts.Num()-1 );
			for( INT i=0; i<S->Voices.Num(); i++ )
			{
				GAL.alSourceStop( S->Voices(i).Source );
				GAL.alSourcei( S->Voices(i).Source, AL_BUFFER, 0 );
				GAL.alDeleteSources( 1, &S->Voices(i).Source );
			}
			for( INT i=0; i<UC1_MUSIC_HANDLES; i++ )
			{
				GAL.alSourceStop( S->Music[i].Source );
				GAL.alSourcei( S->Music[i].Source, AL_BUFFER, 0 );
				GAL.alDeleteSources( 1, &S->Music[i].Source );
				GAL.alDeleteBuffers( UC1_MUSIC_BUFFERS, S->Music[i].Buffers );
				S->Music[i].Stream.Close();
			}
			for( INT i=0; i<S->WaveBanks.Num(); i++ )
				FreeWaveBankBuffers( S, S->WaveBanks(i) );
			if( S->bEFX )
			{
				GAL.alDeleteAuxiliaryEffectSlots( 1, &S->Slot );
				GAL.alDeleteEffects( 1, &S->Effect );
			}
			GAL.alcMakeContextCurrent( NULL );
			GAL.alcDestroyContext( S->Context );
			UC2ALWatchAppBackground( S->Device, 0 );
			GAL.alcCloseDevice( S->Device );
			UC2ALUnbind();
		}
		if( CueLog && DevSoundLog() )
			Exec( TEXT("UC1AUDIO STATS") );
		// The cue handles go with the cue table (a group's or procedural sound's handle is its member's).
		for( TObjectIterator<USound> It; It; ++It )
			if( It->GetClass()==USound::StaticClass() )
				It->SetHandle( 0 );
		for( INT i=0; i<S->WaveBanks.Num(); i++ )
			delete S->WaveBanks(i);
		delete S->Bank;
		delete S;
		State = NULL;
		debugf( NAME_Exit, TEXT("UC1ALAudio shut down") );
	}
	Super::Destroy();
	unguard;
}

void UUC1ALAudioSubsystem::ShutdownAfterError()
{
	USound::Audio = NULL;
	if( State && State->bDevice )
	{
		GAL.alcMakeContextCurrent( NULL );
		GAL.alcDestroyContext( State->Context );
		UC2ALWatchAppBackground( State->Device, 0 );
		GAL.alcCloseDevice( State->Device );
		State->bDevice = 0;
	}
	Super::ShutdownAfterError();
}

// Serialize (TU 0x00048b80): the sources' sounds stay referenced while they play.
void UUC1ALAudioSubsystem::Serialize( FArchive& Ar )
{
	guard(UUC1ALAudioSubsystem::Serialize);
	Super::Serialize( Ar );
	if( State && !Ar.IsLoading() && !Ar.IsSaving() )
		for( INT i=0; i<State->Sources.Num(); i++ )
			Ar << State->Sources(i).Sound;
	unguard;
}

/*-----------------------------------------------------------------------------
	Sources.
-----------------------------------------------------------------------------*/

// StopSound(INT) (TU 0x00048be0): the cue stops, the XACT source goes, the entry is zeroed.
static void StopSourceIndex( FUC1AudioState* S, INT Index )
{
	FUC1Source& Src = S->Sources(Index);
	if( Src.Inst )
		StopInstById( S, Src.Inst );
	appMemzero( &Src, sizeof(FUC1Source) );
}

// IXACTSoundSource_GetStatus: whether the source's cue still plays.
static UBOOL SourcePlaying( FUC1AudioState* S, const FUC1Source& Src )
{
	return Src.Inst && FindInst( S, Src.Inst );
}

// The viewport a source belongs to: Client->Viewports(Index) when there is one, else the main viewport.
static UViewport* ListenerViewport( FUC1AudioState* S, INT Index )
{
	UClient* Client = S->Viewport ? S->Viewport->GetOuterUClient() : NULL;
	if( Client && Index>=0 && Index<Client->Viewports.Num() && Client->Viewports(Index) )
		return Client->Viewports(Index);
	return S->Viewport;
}

// SoundPriority (TU 0x00049450).
static FLOAT SoundPriority( UViewport* Viewport, FVector Location, FLOAT Volume, FLOAT Radius, INT Flags )
{
	FLOAT Attenuation = 1.f;
	AActor* ViewTarget = Viewport && Viewport->Actor ? Viewport->Actor->GetViewTarget() : NULL;
	if( Radius && ViewTarget )
		Attenuation = Clamp( 1.f - FDistSquared( ViewTarget->Location, Location ) / Square( UC1_RADIUS_MULTIPLIER*Radius ), 0.01f, 1.f );
	return ((Flags & SF_No3D) ? 1024.f : 0.f) + Attenuation*Volume + ((Flags & SF_Music) ? 2.f : 0.f) + ((Flags & SF_Streaming) ? 1.f : 0.f);
}

// The occluded radius: a source the listener cannot hear directly sounds as if its radius were the zones' radius
// multiplier times 0.35 of it.
static FLOAT OccludedRadius( FUC1AudioState* S, AActor* Actor, FVector Location, FLOAT Radius, INT v, FLOAT* ZoneRadius=NULL )
{
	if( ZoneRadius )
		*ZoneRadius = Radius;
	ULevel* Level = Actor ? Actor->GetLevel() : NULL;
	if( !Level || !Level->Model )
		return Radius;
	if( Level->IsAudibleAt( Location, S->LastPosition[v], Actor, (ESoundOcclusion)Actor->SoundOcclusion ) )
		return Radius;
	FPointRegion RegionSource = Level->Model->PointRegion( Actor->Level, Location );
	FLOAT R = Radius * Level->CalculateRadiusMultiplier( RegionSource.ZoneNumber, S->RegionListener[v].ZoneNumber );
	if( ZoneRadius )
		*ZoneRadius = R;
	return R * UC1_OCCLUSION_FACTOR;
}

// Where DirectSound has a source: its location in its viewport's camera space, in metres (OpenAL's axes: x right,
// y up, z backwards); a 2D source sits at the listener.
static void PlaceSource( FUC1AudioState* S, FUC1Source& Src )
{
	if( Src.Flags & SF_No3D )
	{
		Src.Position = FVector(0,0,0);
		return;
	}
	INT v = Clamp( Src.ViewportIndex, 0, (INT)UC1_MAX_VIEWPORTS-1 );
	FVector Cam = S->ListenerWorldToCamera[v].TransformFVector( Src.Location ) * UC1_METRES_PER_UNIT;
	Src.Position = FVector( Cam.X, Cam.Y, -Cam.Z );
	Src.MinDistance = ::Max( 0.001f, Src.UsedRadius * UC1_METRES_PER_UNIT );
}

void UUC1ALAudioSubsystem::SetViewport( UViewport* InViewport )
{
	guard(UUC1ALAudioSubsystem::SetViewport);
	FUC1AudioState* S = State;
	if( !S )
		return;
	// SetViewport (TU 0x0004c070): every source but music stops.
	for( INT i=0; i<S->Sources.Num(); i++ )
		if( S->Sources(i).Started && !(S->Sources(i).Flags & SF_Music) )
			StopSourceIndex( S, i );
	if( S->Viewport!=InViewport )
	{
		for( INT i=0; i<UC1_MAX_VIEWPORTS; i++ )
			S->RegionListener[i] = FPointRegion( NULL, INDEX_NONE, 0 );
		S->Viewport = InViewport;
		if( S->Viewport && UsePrecache )
		{
			for( TObjectIterator<USound> It; It; ++It )
			{
				FLOAT Volume = 1.f, Pitch = 1.f;
				USound* Played = It->RenderSoundPlay( &Volume, &Pitch );
				if( Played && Played->IsValid() )
					RegisterSound( Played );
			}
		}
	}
	unguard;
}

UViewport* UUC1ALAudioSubsystem::GetViewport()
{
	return State ? State->Viewport : NULL;
}

// RegisterSound (TU 0x00049c30): the cue named after the sound's upper-cased path, localised first; the package's
// wave bank is registered on the way.
void UUC1ALAudioSubsystem::RegisterSound( USound* Sound )
{
	guard(UUC1ALAudioSubsystem::RegisterSound);
	FUC1AudioState* S = State;
	if( !S || !Sound )
		return;
	FString Name = UpperAnsi( Sound->GetPathName() );
	INT Dot = Name.InStr( TEXT(".") );
	RegisterPackageBank( S, Dot>=0 ? Name.Left( Dot ) : Name );
	INT Cue = -1;
	if( S->Suffix.Len() )
		Cue = FindCue( S, Name + S->Suffix );
	if( Cue<0 )
		Cue = FindCue( S, Name );
	Sound->SetHandle( Cue );
	unguard;
}

// UnregisterSound (TU 0x00049200): its sources stop, the handle is cleared.
void UUC1ALAudioSubsystem::UnregisterSound( USound* Sound )
{
	guard(UUC1ALAudioSubsystem::UnregisterSound);
	FUC1AudioState* S = State;
	if( !S || !Sound )
		return;
	for( INT i=0; i<S->Sources.Num(); i++ )
		if( S->Sources(i).Sound==Sound )
			StopSourceIndex( S, i );
	Sound->SetHandle( 0 );
	unguard;
}

// PlaySound (TU 0x00049d80).
UBOOL UUC1ALAudioSubsystem::PlaySound( AActor* Actor, INT Id, USound* Sound, FVector Location, FLOAT Volume, FLOAT Radius, FLOAT Pitch, INT Flags, FLOAT FadeInTime, FLOAT InPriority, INT ViewportIndex )
{
	guard(UUC1ALAudioSubsystem::PlaySound);
	FUC1AudioState* S = State;
	if( !S || !S->Viewport || !Sound )
		return 0;
	// A group plays its chosen member's cue, a procedural sound its base sound's (with its volume change).
	USound* Played = Sound->RenderSoundPlay( &Volume, &Pitch );
	if( !Played || !Sound->IsValid() )
		return 0;
	FString Name = Played->GetPathName();
	FUC1CueStats* St = S->Stats.Find( Name );
	if( !St )
	{
		S->Stats.Set( *Name, FUC1CueStats() );
		St = S->Stats.Find( Name );
	}
	St->Requested++;
	if( Played->GetHandle()==0 || Played->GetHandle()==-1 )
		RegisterSound( Played );
	INT Cue = Played->GetHandle();
	if( Cue<0 || !S->Bank || Cue>=S->Bank->Cues.Num() )
	{
		St->NoCue++;
		CueLogf( CueLog, S, TEXT("%s: no cue"), *Name );
		return 0;
	}
	if( !S->bDevice )
		return 0;

	INT v = Clamp( ViewportIndex, 0, (INT)UC1_MAX_VIEWPORTS-1 );
	UViewport* Listener = ListenerViewport( S, v );
	INT Slot = (Id & 14) / 2;
	Volume *= Slot==SLOT_Talk ? VoiceVolume : SoundVolume;
	if( Volume==0.f )
		return 0;

	// Priority: an ambient sound's given one, else from distance and volume with the occluded radius.
	FLOAT Priority;
	FLOAT UsedRadius = Radius;
	if( !(Flags & SF_No3D) && Actor )
		UsedRadius = OccludedRadius( S, Actor, Location, Radius, v );
	if( InPriority!=0.f && Slot==SLOT_Ambient )
		Priority = InPriority;
	else
		Priority = SoundPriority( Listener, Location, Volume, UsedRadius, Flags );

	// A 2D speech sound does not restart within 0.1 s.
	if( (Flags & SF_No3D) && Slot==SLOT_Talk )
		for( INT i=0; i<S->Sources.Num(); i++ )
			if( S->Sources(i).Sound==Sound && SourcePlaying( S, S->Sources(i) ) && appSeconds() - S->Sources(i).LastChange < UC1_TALK_REPEAT )
				return 0;

	// SLOT_None: a slot of its own.
	static INT FreeSlot = 0x07ffffff;
	if( Slot==SLOT_None )
		Id = 16 * --FreeSlot;

	// The source: a finished one at once, the same actor and slot on this viewport (unless bNoOverride), else the
	// least important below this sound (sources of other viewports count double).
	INT Index = -1;
	FLOAT BestPriority = Priority;
	for( INT i=0; i<S->Sources.Num(); i++ )
	{
		FUC1Source& Src = S->Sources(i);
		FLOAT P = Src.Priority * (Src.ViewportIndex!=v ? 2.f : 1.f);
		if( Src.Inst && !SourcePlaying( S, Src ) )
		{
			Index = i;
			break;
		}
		if( (Src.Id&~1)==(Id&~1) && Src.ViewportIndex==v )
		{
			if( Id&1 )
				return 0;
			Index = i;
			break;
		}
		if( P < BestPriority )
		{
			Index = i;
			BestPriority = P;
		}
	}
	if( Index<0 )
	{
		St->Failed++;
		CueLogf( CueLog, S, TEXT("%s: every source busy with more important sounds"), *Name );
		return 0;
	}
	StopSourceIndex( S, Index );

	FUC1Source& Src = S->Sources(Index);
	Volume = Clamp( Volume, 0.01f, 1.f );
	Src.Sound			= Sound;
	Src.Id				= Id;
	Src.Radius			= Radius ? Radius : 10.f;
	Src.ZoneRadius		= Src.Radius;
	Src.UsedRadius		= Src.Radius;
	Src.WantedRadius	= Src.Radius;
	if( !(Flags & SF_No3D) && Actor )
	{
		Src.UsedRadius = OccludedRadius( S, Actor, Location, Src.Radius, v, &Src.ZoneRadius );
		Src.WantedRadius = Src.UsedRadius;
	}
	Src.Flags			= Flags;
	Src.Priority		= Priority;
	Src.Actor			= Actor;
	Src.Location		= Location;
	Src.LastChange		= appSeconds();
	Src.FadeDuration	= FadeInTime;
	Src.FadeTime		= 0.f;
	Src.FadeMode		= FadeInTime>0.f ? FADE_In : FADE_None;
	Src.Volume			= (Flags & SF_Music) ? MusicVolume : Volume;
	Src.Started			= 1;
	Src.Velocity		= FVector(0,0,0);	// a new cue starts still (DirectSound's default)
	Src.Paused			= 0;
	Src.ViewportIndex	= v;
	Src.BufferMB		= CalcVolumeMB( Src.FadeMode==FADE_In ? 0.f : Src.Volume );
	PlaceSource( S, Src );

	Src.Inst = StartInst( S, Cue, Index, !(Flags & SF_No3D), Name );
	if( !Src.Inst )
	{
		St->Failed++;
		CueLogf( CueLog, S, TEXT("%s: cue %s has nothing playable"), *Name, *S->Bank->Cues(Cue).Name );
		appMemzero( &Src, sizeof(FUC1Source) );
		return 0;
	}
	St->Played++;
	CueLogf( CueLog, S, TEXT("%s: cue %s on source %d (%s, slot %d, volume %.2f, radius %.0f, priority %.2f, viewport %d)"), *Name,
		*S->Bank->Cues(Cue).Name, Index, (Flags & SF_No3D) ? TEXT("2D") : *FString::Printf( TEXT("3D at %.1f m"), Src.Position.Size() ),
		Slot, Volume, Src.Radius, Priority, v );
	return 1;
	unguardf(( TEXT("Sound: %s"), Sound ? Sound->GetPathName() : TEXT("None") ));
}

// StopSound (TU 0x00049260): (NULL,NULL) stops everything but music and interface sounds.
UBOOL UUC1ALAudioSubsystem::StopSound( AActor* Actor, USound* Sound )
{
	guard(UUC1ALAudioSubsystem::StopSound);
	FUC1AudioState* S = State;
	if( !S )
		return 0;
	UBOOL bStopped = 0;
	for( INT i=0; i<S->Sources.Num(); i++ )
	{
		FUC1Source& Src = S->Sources(i);
		if( !Src.Started )
			continue;
		UBOOL bStop;
		if( !Actor && !Sound )
			bStop = !(Src.Flags & SF_Music) && (Src.Id & 14)!=SLOT_Interface*2;
		else if( !Sound )
			bStop = Src.Actor==Actor;
		else if( !Actor )
			bStop = Src.Sound==Sound;
		else
			bStop = Src.Actor==Actor && Src.Sound==Sound;
		if( bStop )
		{
			StopSourceIndex( S, i );
			bStopped = 1;
		}
	}
	return bStopped;
	unguard;
}

// NoteDestroy (TU 0x00049340): an actor's ambient sources stop, its other sources play on without it.
void UUC1ALAudioSubsystem::NoteDestroy( AActor* Actor )
{
	guard(UUC1ALAudioSubsystem::NoteDestroy);
	FUC1AudioState* S = State;
	if( !S || !Actor )
		return;
	for( INT i=0; i<S->Sources.Num(); i++ )
		if( S->Sources(i).Actor==Actor )
		{
			if( (S->Sources(i).Id & 14)==SLOT_Ambient*2 )
				StopSourceIndex( S, i );
			else
				S->Sources(i).Actor = NULL;
		}
	unguard;
}

/*-----------------------------------------------------------------------------
	Music: cues of the same bank, their waves streamed from Music/<Cue>.ogg.
-----------------------------------------------------------------------------*/

static UBOOL FillMusicBuffer( FUC1MusicSlot& M, ALuint Buffer )
{
	static TArray<SWORD> Tmp;
	INT Channels = Max( M.Stream.Channels, 1 );
	Tmp.Empty( UC1_MUSIC_BUFFER_FRAMES*Channels );
	Tmp.Add( UC1_MUSIC_BUFFER_FRAMES*Channels );
	INT Got = M.Stream.Read( &Tmp(0), UC1_MUSIC_BUFFER_FRAMES );
	if( Got<UC1_MUSIC_BUFFER_FRAMES && M.bLoop && M.Stream.Rewind() )
		Got += M.Stream.Read( &Tmp(Got*Channels), UC1_MUSIC_BUFFER_FRAMES-Got );
	if( Got<=0 )
		return 0;
	GAL.alBufferData( Buffer, UC2ALFormat(Channels), &Tmp(0), Got*Channels*sizeof(SWORD), M.Stream.Rate );
	return 1;
}

static void StopMusicSlot( FUC1MusicSlot& M )
{
	GAL.alSourceStop( M.Source );
	GAL.alSourcei( M.Source, AL_BUFFER, 0 );
	M.Stream.Close();
	M.Cue = -1;
	M.Sound = -1;
	M.WaitCue = -1;
	M.Song = TEXT("");
}

// The music category's volume (XACT category 0, set from MusicVolume) on a music cue's own volume.
static FLOAT MusicGain( UUC1ALAudioSubsystem* Audio, const FUC1MusicSlot& M )
{
	return MBToGain( Clamp( M.BaseMB + CalcVolumeMB( Audio->MusicVolume ), -10000.f, 0.f ) );
}

// XACT's sound layers (TU 0x002ca431, from IXACTSoundBank_Play TU 0x002cadae): for each playing cue on the sound
// layer of the new cue and on the same source (music has none):
// - when the playing cue has cue flag 2 it gets a transition (TU 0x002cd718);
// - else, when the new cue has cue flag 1 (Queue), the new cue is prepared but waits (TU 0x002ca4ca sets play flag
//   0x80; TU 0x002ce0ef puts the cue in state 4 instead of starting it) and starts when the playing cue ends;
// - else the playing cue stops (TU 0x002ce15b).
// UC1's sound banks set neither flag on any cue and give a layer to the music sounds only (layer 0), so a new song
// stops the one playing. The transition is not ported: no cue of UC1 has the flag. Returns 1 when the new cue waits.
// The stopped song keeps its music handle (MusicCue[] is the subsystem's, not XACT's).
static UBOOL StopLayerCues( UUC1ALAudioSubsystem* Audio, FUC1AudioState* S, const FUC2Cue& Cue, INT SoundIndex )
{
	guard(StopLayerCues);
	const FString& Layer = S->Bank->Sounds(SoundIndex).Layer;
	if( !Layer.Len() )
		return 0;
	UBOOL bWaits = 0;
	for( INT i=0; i<UC1_MUSIC_HANDLES; i++ )
	{
		FUC1MusicSlot& M = S->Music[i];
		if( M.Sound<0 || S->Bank->Sounds(M.Sound).Layer!=Layer )
			continue;
		if( Cue.bQueue )
		{
			// TU 0x002ca4ca
			debugf( NAME_Log, TEXT("UC1Audio: [%7.2f] music %s: cue %s plays on, cue %s waits for it on its sound layer %s"),
				(FLOAT)(appSeconds() - S->T0), *M.Song, *S->Bank->Cues(M.Cue).Name, *Cue.Name, *Layer );
			bWaits = 1;
			continue;
		}
		debugf( NAME_Log, TEXT("UC1Audio: [%7.2f] music %s: cue %s stops, cue %s plays on its sound layer %s"),
			(FLOAT)(appSeconds() - S->T0), *M.Song, *S->Bank->Cues(M.Cue).Name, *Cue.Name, *Layer );
		INT Handle = M.Cue;
		StopMusicSlot( M );
		M.Cue = Handle;
	}
	for( INT i=S->Insts.Num()-1; i>=0; i-- )
		if( S->Insts(i).Source<0 && S->Bank->Sounds(S->Insts(i).Sound).Layer==Layer )
		{
			if( Cue.bQueue )
			{
				// TU 0x002ca4ca
				CueLogf( Audio->CueLog, S, TEXT("%s: cue plays on, cue %s waits for it on its sound layer %s"), *S->Insts(i).Name, *Cue.Name, *Layer );
				bWaits = 1;
				continue;
			}
			CueLogf( Audio->CueLog, S, TEXT("%s: cue stops, cue %s plays on its sound layer %s"), *S->Insts(i).Name, *Cue.Name, *Layer );
			RemoveInst( S, i );
		}
	return bWaits;
	unguard;
}

// IXACTSoundBank_Play of a music cue (2D, no source): its sound's wave from the streamed music bank.
static UBOOL StartMusicCue( UUC1ALAudioSubsystem* Audio, FUC1AudioState* S, FUC1MusicSlot& M, INT CueIndex, const FString& Song )
{
	guard(StartMusicCue);
	FUC2Cue& Cue = S->Bank->Cues(CueIndex);
	if( !Cue.Sounds.Num() )
		return 0;
	if( StopLayerCues( Audio, S, Cue, Cue.Sounds(0) ) )
	{
		// Queued (TU 0x002ce0ef, state 4): UpdateMusic starts it when the cue of its layer ends.
		M.Cue		= CueIndex;
		M.WaitCue	= CueIndex;
		M.Song		= Song;
		return 1;
	}
	FUC2Sound& Snd = S->Bank->Sounds(Cue.Sounds(0));
	if( !Snd.Tracks.Num() || !Snd.Tracks(0).Variations.Num() )
		return 0;
	FUC2WaveBank* WB = NULL;
	FUC2Wave* W = ResolveVariation( S, Snd.Tracks(0).Variations(0), &WB );
	if( !W )
	{
		CueLogf( Audio->CueLog, S, TEXT("music %s: its wave bank %s is not there"), *Song, *Snd.Tracks(0).Variations(0).BankName );
		return 0;
	}
	FString File = S->SoundsDir + (W->DataFile.Len() ? W->DataFile : WB->DataFile), Error;
	TArray<BYTE> Data;
	DOUBLE ReadStart = appSeconds();
	if( !appLoadFileToArray( Data, *File ) || !M.Stream.Open( Data, Error ) )
	{
		CueLogf( Audio->CueLog, S, TEXT("music %s: cannot play %s (%s)"), *Song, *File, Error.Len() ? *Error : TEXT("unreadable") );
		return 0;
	}
	M.Stream.Frames	= W->Frames;
	M.Cue			= CueIndex;
	M.Sound			= Cue.Sounds(0);
	M.Song			= Song;
	M.bLoop			= Snd.Tracks(0).Loops!=0;
	M.bEnded		= 0;
	M.BaseMB		= ::Min( (FLOAT)Snd.Volume, 0.f ) - (Snd.bHeadroomBoost ? 0.f : UC1_HEADROOM_MB);
	GAL.alSourcei( M.Source, AL_BUFFER, 0 );
	for( INT i=0; i<UC1_MUSIC_BUFFERS; i++ )
		if( FillMusicBuffer( M, M.Buffers[i] ) )
			GAL.alSourceQueueBuffers( M.Source, 1, &M.Buffers[i] );
	GAL.alSourcef( M.Source, AL_GAIN, MusicGain( Audio, M ) );
	GAL.alSourcePlay( M.Source );
	// Logged always: one line per song, what a run checks for the music.
	debugf( NAME_Log, TEXT("UC1Audio: [%7.2f] music %s: cue %s playing %s (%d Hz, %d ch, %s, music volume %.2f; read in %.0f ms)"),
		(FLOAT)(appSeconds() - S->T0), *Song, *Cue.Name, *File, M.Stream.Rate, M.Stream.Channels, M.bLoop ? TEXT("looping") : TEXT("once"),
		Audio->MusicVolume, 1000.0 * (appSeconds() - ReadStart) );
	return 1;
	unguard;
}

// PlayMusic (TU 0x0004a720): deferred to the next rendered frame (Render), no restart of the current song, one of
// four music cue handles; the song playing stops (StopLayerCues). FadeInTime is not used. Returns the handle (0 is
// also the failure value).
INT UUC1ALAudioSubsystem::PlayMusic( FString Song, FLOAT FadeInTime )
{
	guard(UUC1ALAudioSubsystem::PlayMusic);
	FUC1AudioState* S = State;
	if( !S )
		return 0;
	if( S->bDeferMusic )
	{
		S->PendingSong = Song;
		return 0;
	}
	if( Song==S->CurrentSong )
		return 0;
	S->CurrentSong = Song;
	INT Handle = -1;
	for( INT i=0; i<UC1_MUSIC_HANDLES && Handle<0; i++ )
		if( S->Music[i].Cue<0 )
			Handle = i;
	if( Handle<0 )
		return 0;
	INT Cue = FindCue( S, Song.Caps() );
	if( Cue<0 )
	{
		CueLogf( CueLog, S, TEXT("music %s: no such cue"), *Song );
		return Handle;
	}
	if( S->bDevice && !StartMusicCue( this, S, S->Music[Handle], Cue, Song ) )
		S->Music[Handle].Cue = -1;
	return Handle;
	unguard;
}

// StopMusic (TU 0x000493b0): IXACTSoundBank_Stop(bank, -1) stops every cue of the bank, effects too. The fade
// time is not used.
UBOOL UUC1ALAudioSubsystem::StopMusic( INT SongHandle, FLOAT FadeOutTime )
{
	guard(UUC1ALAudioSubsystem::StopMusic);
	FUC1AudioState* S = State;
	if( !S )
		return 0;
	S->CurrentSong = TEXT("");
	if( SongHandle>=0 && SongHandle<UC1_MUSIC_HANDLES )
	{
		CueLogf( CueLog, S, TEXT("StopMusic(%d): every cue stops"), SongHandle );
		if( S->bDevice )
		{
			for( INT i=0; i<UC1_MUSIC_HANDLES; i++ )
				if( S->Music[i].Cue>=0 )
					StopMusicSlot( S->Music[i] );
			while( S->Insts.Num() )
				RemoveInst( S, S->Insts.Num()-1 );
		}
		S->Music[SongHandle].Cue = -1;
	}
	return 1;
	unguard;
}

// StopAllMusic (TU 0x00049400): every music cue handle's cue stops.
INT UUC1ALAudioSubsystem::StopAllMusic( FLOAT FadeOutTime )
{
	guard(UUC1ALAudioSubsystem::StopAllMusic);
	FUC1AudioState* S = State;
	if( !S )
		return 0;
	S->CurrentSong = TEXT("");
	for( INT i=0; i<UC1_MUSIC_HANDLES; i++ )
		if( S->Music[i].Cue>=0 )
		{
			INT Cue = S->Music[i].Cue;
			if( S->bDevice )
			{
				for( INT j=0; j<UC1_MUSIC_HANDLES; j++ )
					if( S->Music[j].Cue==Cue )
						StopMusicSlot( S->Music[j] );
				for( INT j=S->Insts.Num()-1; j>=0; j-- )
					if( S->Insts(j).Cue==Cue )
						RemoveInst( S, j );
			}
			S->Music[i].Cue = -1;
		}
	return 1;
	unguard;
}

static void UpdateMusic( UUC1ALAudioSubsystem* Audio, FUC1AudioState* S )
{
	for( INT i=0; i<UC1_MUSIC_HANDLES; i++ )
	{
		FUC1MusicSlot& M = S->Music[i];
		if( M.Sound<0 )
			continue;
		ALint Processed = 0;
		GAL.alGetSourcei( M.Source, AL_BUFFERS_PROCESSED, &Processed );
		while( Processed-- > 0 )
		{
			ALuint B = 0;
			GAL.alSourceUnqueueBuffers( M.Source, 1, &B );
			if( !M.bEnded && FillMusicBuffer( M, B ) )
				GAL.alSourceQueueBuffers( M.Source, 1, &B );
			else
				M.bEnded = 1;
		}
		GAL.alSourcef( M.Source, AL_GAIN, MusicGain( Audio, M ) );
		ALint St = AL_STOPPED, Queued = 0;
		GAL.alGetSourcei( M.Source, AL_SOURCE_STATE, &St );
		GAL.alGetSourcei( M.Source, AL_BUFFERS_QUEUED, &Queued );
		if( St!=AL_PLAYING && St!=AL_PAUSED )
		{
			if( Queued>0 )
				GAL.alSourcePlay( M.Source );	// starved by a long frame: carry on
			else if( M.bEnded )
			{
				// A cue that played to its end frees its handle's XACT cue, not the handle.
				INT Cue = M.Cue;
				StopMusicSlot( M );
				M.Cue = Cue;
			}
		}
	}
	// A queued cue starts once no cue plays on its sound layer any more (XACT's state 4 to 2).
	for( INT i=0; i<UC1_MUSIC_HANDLES; i++ )
	{
		FUC1MusicSlot& W = S->Music[i];
		if( W.WaitCue<0 || !S->Bank->Cues(W.WaitCue).Sounds.Num() )
			continue;
		const FString& Layer = S->Bank->Sounds(S->Bank->Cues(W.WaitCue).Sounds(0)).Layer;
		UBOOL bBusy = 0;
		for( INT j=0; j<UC1_MUSIC_HANDLES && !bBusy; j++ )
			bBusy = S->Music[j].Sound>=0 && S->Bank->Sounds(S->Music[j].Sound).Layer==Layer;
		for( INT j=0; j<S->Insts.Num() && !bBusy; j++ )
			bBusy = S->Insts(j).Source<0 && S->Bank->Sounds(S->Insts(j).Sound).Layer==Layer;
		if( bBusy )
			continue;
		INT WaitCue = W.WaitCue;
		FString Song = W.Song;
		W.WaitCue = -1;
		if( !StartMusicCue( Audio, S, W, WaitCue, Song ) )
			W.Cue = -1;
	}
}

// Render (TU 0x0004bba0), after every rendered frame: the deferred PlayMusic.
void UUC1ALAudioSubsystem::Render( int flags )
{
	guard(UUC1ALAudioSubsystem::Render);
	FUC1AudioState* S = State;
	if( !S || !S->PendingSong.Len() )
		return;
	FString Song = S->PendingSong;
	S->bDeferMusic = 0;
	PlayMusic( Song, 0.f );
	S->PendingSong = TEXT("");
	S->bDeferMusic = 1;
	unguard;
}

/*-----------------------------------------------------------------------------
	Update (TU 0x0004a910), once per drawn viewport.
-----------------------------------------------------------------------------*/

struct FUC1Ambient
{
	AActor*	Actor;
	FLOAT	Priority;
	INT		Flags;
	INT		Id;
};

static INT Compare( FUC1Ambient& A, FUC1Ambient& B )
{
	return (B.Priority - A.Priority >= 0) ? 1 : -1;
}

// The zone's I3DL2Listener (TU 0x000480e0) on the reverb, when it changed or was edited.
static void SetListenerReverb( FUC1AudioState* S, UI3DL2Listener* L )
{
	if( S->bListenerSet && S->OldListener==L && !(L && L->Updated) )
		return;
	S->OldListener = L;
	S->bListenerSet = 1;
	if( !S->bEFX )
		return;
	FUC2I3DL2 P = GUC1NoListener;
	if( L )
	{
		P.Name				= L->GetName();
		P.Room				= L->Room;
		P.RoomHF			= L->RoomHF;
		P.RoomRolloff		= L->RoomRolloffFactor;
		P.DecayTime			= L->DecayTime;
		P.DecayHFRatio		= L->DecayHFRatio;
		P.Reflections		= L->Reflections;
		P.ReflectionsDelay	= L->ReflectionsDelay;
		P.Reverb			= L->Reverb;
		P.ReverbDelay		= L->ReverbDelay;
		P.Diffusion			= L->EnvironmentDiffusion;
		P.Density			= 100.f;
		P.HFReference		= 5000.f;
		L->Updated			= 0;
	}
	UC2ALLoadReverb( S->Effect, S->bEAXReverb, P );
	GAL.alAuxiliaryEffectSloti( S->Slot, AL_EFFECTSLOT_EFFECT, S->Effect );
	if( DevSoundLog() )
		debugf( NAME_DevSound, TEXT("UC1Audio: reverb %s"), P.Name );
}

void UUC1ALAudioSubsystem::Update( FSceneNode* SceneNode )
{
	guard(UUC1ALAudioSubsystem::Update);
	FUC1AudioState* S = State;
	if( !S || !S->bDevice || !S->Viewport || !SceneNode || !SceneNode->Viewport )
		return;

	// XACTEngineDoWork: the cues advance, the music streams.
	DOUBLE Now = appSeconds();
	for( INT i=0; i<S->Insts.Num(); i++ )
		if( !UpdateInst( S, S->Insts(i), Now ) )
			RemoveInst( S, i-- );
	UpdateMusic( this, S );

	UViewport* Viewport = SceneNode->Viewport;
	UClient* Client = Viewport->GetOuterUClient();
	INT v = Client ? Client->Viewports.FindItemIndex( Viewport ) : 0;
	v = Clamp( v, 0, (INT)UC1_MAX_VIEWPORTS-1 );
	if( !Viewport->Actor )
		return;
	AActor* ViewTarget = Viewport->Actor->GetViewTarget();
	ULevel* Level = ViewTarget ? ViewTarget->GetLevel() : Viewport->Actor->GetLevel();
	if( !Level )
		return;

	FLOAT DeltaTime = Clamp( (FLOAT)(Now - S->LastTime[v]), 0.0001f, 1.f );
	S->LastTime[v] = Now;
	S->ListenerWorldToCamera[v] = SceneNode->WorldToCamera;
	FVector ViewLocation = SceneNode->ViewOrigin;
	S->ListenerVelocity[v] = (ViewLocation - S->LastPosition[v]) / DeltaTime;
	S->RegionListener[v] = Level->Model->PointRegion( Level->GetLevelInfo(), ViewLocation );

	UBOOL Realtime = Viewport->IsRealtime() && !Level->IsPaused();
	if( !Realtime && S->LastRealtime )
		StopSound( NULL, NULL );
	S->LastRealtime = Realtime;

	// Ambient sounds this viewport hears and has no source for, most important first, until one does not play.
	if( Realtime )
	{
		TArray<FUC1Ambient> Ambients;
		for( INT i=0; i<Level->Actors.Num(); i++ )
		{
			AActor* Actor = Level->Actors(i);
			if( !Actor || !Actor->AmbientSound || Actor->bDeleteMe )
				continue;
			INT Id = Actor->GetIndex()*16 + SLOT_Ambient*2;
			UBOOL bHas = 0;
			for( INT j=0; j<S->Sources.Num() && !bHas; j++ )
				bHas = S->Sources(j).Id==Id && S->Sources(j).ViewportIndex==v;
			if( bHas )
				continue;
			FLOAT Volume = Actor->SoundVolume / 255.f;
			if( ViewTarget && Actor->IsOwnedBy( ViewTarget ) )
			{
				FUC1Ambient* A = new(Ambients) FUC1Ambient;
				A->Actor	= Actor;
				A->Flags	= SF_Looping | SF_No3D | SF_UpdatePitch;
				A->Priority	= SoundPriority( Viewport, Actor->Location, Volume, Actor->SoundRadius, A->Flags );
				A->Id		= Id;
			}
			else
			{
				FLOAT Multiplier = 1.f;
				if( !Level->IsAudibleAt( Actor->Location, ViewLocation, Actor, (ESoundOcclusion)Actor->SoundOcclusion ) )
				{
					FPointRegion RegionSource = Level->Model->PointRegion( Actor->Level, Actor->Location );
					Multiplier = Level->CalculateRadiusMultiplier( RegionSource.ZoneNumber, S->RegionListener[v].ZoneNumber );
				}
				if( FDistSquared( ViewLocation, Actor->Location ) <= Square( UC1_RADIUS_MULTIPLIER*Multiplier*Actor->SoundRadius ) )
				{
					FUC1Ambient* A = new(Ambients) FUC1Ambient;
					A->Actor	= Actor;
					A->Flags	= SF_Looping | SF_UpdatePitch;
					A->Priority	= SoundPriority( Viewport, Actor->Location, Volume, Multiplier*Actor->SoundRadius, A->Flags );
					A->Id		= Id;
				}
			}
		}
		if( Ambients.Num() )
		{
			Sort( &Ambients(0), Ambients.Num() );
			for( INT i=0; i<Ambients.Num(); i++ )
			{
				AActor* Actor = Ambients(i).Actor;
				if( !PlaySound( Actor, Ambients(i).Id, Actor->AmbientSound, Actor->Location, Actor->SoundVolume/255.f, Actor->SoundRadius,
						Actor->SoundPitch/64.f, Ambients(i).Flags, 0.f, Ambients(i).Priority, v ) )
					break;
			}
		}
	}

	// Ambient sources of this viewport stop out of range or when their actor's sound changed.
	for( INT i=0; i<S->Sources.Num(); i++ )
	{
		FUC1Source& Src = S->Sources(i);
		if( Src.Started && Src.ViewportIndex==v && (Src.Id&14)==SLOT_Ambient*2 && Src.Actor
		 && (FDistSquared( ViewLocation, Src.Actor->Location ) > Square( Src.ZoneRadius*UC1_RADIUS_MULTIPLIER ) || Src.Actor->AmbientSound!=Src.Sound) )
			StopSourceIndex( S, i );
	}

	// Every playing source of this viewport: follow its actor, fade, occlusion, position.
	for( INT i=0; i<S->Sources.Num(); i++ )
	{
		FUC1Source& Src = S->Sources(i);
		if( !Src.Started || Src.Paused || Src.ViewportIndex!=v )
			continue;
		FLOAT Volume = Src.Volume;
		if( Src.Actor && !(Src.Flags & SF_NoUpdates) )
		{
			Src.Location = Src.Actor->Location;
			if( (Src.Id&14)==SLOT_Ambient*2 )
				Volume = Src.Volume = Src.Actor->SoundVolume / 255.f;
		}
		if( Src.FadeMode==FADE_In )
		{
			Src.FadeTime += DeltaTime;
			if( Src.FadeTime>=Src.FadeDuration )
				Src.FadeMode = FADE_None;
			else
				Volume *= Src.FadeTime / Src.FadeDuration;
		}
		else if( Src.FadeMode==FADE_Out )
		{
			Src.FadeTime += DeltaTime;
			if( Src.FadeTime>=Src.FadeDuration )
			{
				StopSourceIndex( S, i );
				continue;
			}
			Volume *= 1.f - Src.FadeTime / Src.FadeDuration;
		}
		Src.BufferMB = CalcVolumeMB( Volume );
		if( !(Src.Flags & SF_No3D) )
		{
			FLOAT ZoneRadius = Src.Radius;
			FLOAT Radius = Src.Actor ? OccludedRadius( S, Src.Actor, Src.Location, Src.Radius, v, &ZoneRadius ) : Src.Radius;
			Src.ZoneRadius = ZoneRadius;
			// The used radius moves to a new wanted one over a second.
			if( Src.WantedRadius!=Radius )
			{
				Src.LastChange = Now;
				Src.WantedRadius = Radius;
			}
			if( Now - Src.LastChange < 1.0 )
				Radius = Lerp( Src.UsedRadius, Radius, (FLOAT)(Now - Src.LastChange) );
			else
				Src.UsedRadius = Radius;
			Src.UsedRadius = ::Max( Radius, 0.f );
		}
		Src.Priority = SoundPriority( Viewport, Src.Location, Src.Volume, Src.ZoneRadius, Src.Flags );
		PlaceSource( S, Src );
		// TU 0x0004b5b7: a 3D cue's velocity is the listener's minus its actor's, in world axes with X negated (not
		// turned like its position), in metres per second, mapped to OpenAL's axes as the position is; it stays as
		// it is while the listener moves faster than UC1_DOPPLER_MAX_SPEED.
		if( !(Src.Flags & SF_No3D) && S->ListenerVelocity[v].Size() < UC1_DOPPLER_MAX_SPEED )
		{
			FVector Rel = S->ListenerVelocity[v] - (Src.Actor ? Src.Actor->Velocity : FVector(0,0,0));
			Src.Velocity = FVector( -Rel.X, Rel.Y, -Rel.Z ) * UC1_METRES_PER_UNIT;
		}
		FUC1CueInst* Inst = Src.Inst ? FindInst( S, Src.Inst ) : NULL;
		if( Inst )
			for( INT t=0; t<Inst->Tracks.Num(); t++ )
				UpdateVoice( S, *Inst, t, Now );
	}

	S->LastPosition[v] = ViewLocation;
	if( v==0 )
		SetListenerReverb( S, S->RegionListener[0].Zone ? S->RegionListener[0].Zone->ZoneEffect : NULL );
	unguard;
}

/*-----------------------------------------------------------------------------
	Exec (TU 0x0004b770).
-----------------------------------------------------------------------------*/

UBOOL UUC1ALAudioSubsystem::Exec( const TCHAR* Cmd, FOutputDevice& Ar )
{
	guard(UUC1ALAudioSubsystem::Exec);
	FUC1AudioState* S = State;
	if( !S )
		return 0;
	const TCHAR* Str = Cmd;
	if( ParseCommand( &Str, TEXT("ASTAT") ) )
	{
		if( ParseCommand( &Str, TEXT("AUDIO") ) )
		{
			S->AudioStats ^= 1;
			return 1;
		}
		return 0;
	}
	if( ParseCommand( &Str, TEXT("PAUSESOUNDS") ) )
	{
		for( INT i=0; i<S->Sources.Num(); i++ )
			if( S->Sources(i).Started )
				S->Sources(i).Paused = 1;
		if( S->bDevice )
		{
			for( INT i=0; i<S->Voices.Num(); i++ )
				if( S->Voices(i).Inst )
					GAL.alSourcePause( S->Voices(i).Source );
			for( INT i=0; i<UC1_MUSIC_HANDLES; i++ )
				if( S->Music[i].Sound>=0 )
					GAL.alSourcePause( S->Music[i].Source );
		}
		return 1;
	}
	if( ParseCommand( &Str, TEXT("UNPAUSESOUNDS") ) )
	{
		for( INT i=0; i<S->Sources.Num(); i++ )
			S->Sources(i).Paused = 0;
		if( S->bDevice )
		{
			for( INT i=0; i<S->Voices.Num(); i++ )
			{
				ALint St = AL_STOPPED;
				GAL.alGetSourcei( S->Voices(i).Source, AL_SOURCE_STATE, &St );
				if( S->Voices(i).Inst && St==AL_PAUSED )
					GAL.alSourcePlay( S->Voices(i).Source );
			}
			for( INT i=0; i<UC1_MUSIC_HANDLES; i++ )
			{
				ALint St = AL_STOPPED;
				GAL.alGetSourcei( S->Music[i].Source, AL_SOURCE_STATE, &St );
				if( S->Music[i].Sound>=0 && St==AL_PAUSED )
					GAL.alSourcePlay( S->Music[i].Source );
			}
		}
		return 1;
	}
	if( ParseCommand( &Str, TEXT("CHECKSOUNDPLAYING") ) )
	{
		// xTutorialInfo polls whether its speech still plays: "1" or "0" on the output device.
		FString Name = ParseToken( Str, 0 );
		UBOOL bPlaying = 0;
		for( INT i=0; i<S->Sources.Num() && !bPlaying; i++ )
			bPlaying = S->Sources(i).Sound && Name==S->Sources(i).Sound->GetName() && SourcePlaying( S, S->Sources(i) );
		Ar.Log( bPlaying ? TEXT("1") : TEXT("0") );
		return 1;
	}
	if( ParseCommand( &Str, TEXT("STOPSOUNDPLAYING") ) )
	{
		FString Name = ParseToken( Str, 0 );
		for( INT i=0; i<S->Sources.Num(); i++ )
			if( S->Sources(i).Sound && Name==S->Sources(i).Sound->GetName() )
				StopSourceIndex( S, i );
		return 1;
	}
	if( ParseCommand( &Str, TEXT("START_DEFERRED_MUSIC") ) )
	{
		S->bDeferMusic = 0;
		if( S->PendingSong.Len() )
		{
			FString Song = S->PendingSong;
			S->PendingSong = TEXT("");
			PlayMusic( Song, 0.f );
		}
		return 1;
	}
	if( ParseCommand( &Str, TEXT("VOICELOOPBACK") ) || ParseCommand( &Str, TEXT("UPDATEVOICEMASK") ) )
	{
		UC1_NOT_PORTED( 0x0004b770, TEXT("voice chat (Xbox Communicator) console commands") );
		return 1;
	}
	if( ParseCommand( &Str, TEXT("STOPMUSIC") ) )
	{
		// The level changes: the Xbox relaunched the game for every level, which ended every sound and the music.
		for( INT i=0; i<S->Sources.Num(); i++ )
			if( S->Sources(i).Started )
				StopSourceIndex( S, i );
		if( S->bDevice )
		{
			while( S->Insts.Num() )
				RemoveInst( S, S->Insts.Num()-1 );
			for( INT i=0; i<UC1_MUSIC_HANDLES; i++ )
				if( S->Music[i].Sound>=0 )
					StopMusicSlot( S->Music[i] );
		}
		for( INT i=0; i<UC1_MUSIC_HANDLES; i++ )
			S->Music[i].Cue = -1;
		S->CurrentSong = S->PendingSong = TEXT("");
		return 1;
	}
	if( ParseCommand( &Str, TEXT("UC1AUDIO") ) )
	{
		if( ParseCommand( &Str, TEXT("STATS") ) )
		{
			Ar.Logf( TEXT("UC1Audio: sound summary (requested/played/no cue/failed), %d sounds:"), S->Stats.Num() );
			for( TMap<FString,FUC1CueStats>::TIterator It(S->Stats); It; ++It )
				Ar.Logf( TEXT("UC1Audio:   %s %d/%d/%d/%d"), *It.Key(), It.Value().Requested, It.Value().Played,
					It.Value().NoCue, It.Value().Failed );
			INT Busy = 0, Started = 0;
			for( INT i=0; i<S->Voices.Num(); i++ )
				Busy += S->Voices(i).Inst ? 1 : 0;
			for( INT i=0; i<S->Sources.Num(); i++ )
				Started += SourcePlaying( S, S->Sources(i) ) ? 1 : 0;
			Ar.Logf( TEXT("UC1Audio: %d of %d sources playing, %d cue instances, %d of %d voices busy, %d wave banks registered for %d packages"),
				Started, S->Sources.Num(), S->Insts.Num(), Busy, S->Voices.Num(), S->WaveBanks.Num(), S->RegisteredPackages.Num() );
			Ar.Logf( TEXT("UC1Audio: decoded-wave cache: %d KB now, %d KB at most (budget %d MB), %d waves decoded, %d buffers evicted"),
				S->DecodedBytes>>10, S->DecodedPeak>>10, UC1_DECODED_BUDGET>>20, S->DecodedWaves, S->Evicted );
			return 1;
		}
		if( ParseCommand( &Str, TEXT("SOURCES") ) )
		{
			for( INT i=0; i<S->Sources.Num(); i++ )
			{
				FUC1Source& Src = S->Sources(i);
				if( !Src.Started )
					continue;
				Ar.Logf( TEXT("UC1Audio:   source %d: %s id %d slot %d viewport %d %s, volume %.2f, radius %.0f (used %.0f), priority %.2f, %s"), i,
					Src.Sound ? Src.Sound->GetPathName() : TEXT("None"), Src.Id, (Src.Id&14)/2, Src.ViewportIndex,
					(Src.Flags & SF_No3D) ? TEXT("2D") : *FString::Printf( TEXT("3D at %.1f m"), Src.Position.Size() ),
					Src.Volume, Src.Radius, Src.UsedRadius, Src.Priority, SourcePlaying( S, Src ) ? TEXT("playing") : TEXT("done") );
			}
			for( INT i=0; i<UC1_MUSIC_HANDLES; i++ )
				if( S->Music[i].Cue>=0 )
					Ar.Logf( TEXT("UC1Audio:   music handle %d: %s%s"), i, *S->Bank->Cues(S->Music[i].Cue).Name, S->Music[i].Sound>=0 ? TEXT(" playing") : TEXT("") );
			return 1;
		}
		if( ParseCommand( &Str, TEXT("PLAYAT") ) )
		{
			// UC1AUDIO PLAYAT <sound> [<right> <up> <forward> [<radius>]]: the sound through PlaySound with no actor,
			// at that offset (Unreal units) in the first viewport's camera space, or 2D without one (tests).
			FString SoundName = ParseToken( Str, 0 );
			USound* Sound = SoundName.Len() ? LoadObject<USound>( NULL, *SoundName, NULL, LOAD_NoWarn, NULL ) : NULL;
			if( !Sound )
			{
				Ar.Logf( TEXT("UC1Audio: no sound %s"), *SoundName );
				return 1;
			}
			FString Right = ParseToken( Str, 0 ), Up = ParseToken( Str, 0 ), Forward = ParseToken( Str, 0 ), Radius = ParseToken( Str, 0 );
			UBOOL b3D = Forward.Len()>0;
			FVector Location = b3D ? S->ListenerWorldToCamera[0].Inverse().TransformFVector( FVector( appAtof(*Right), appAtof(*Up), appAtof(*Forward) ) )
				: S->LastPosition[0];
			UBOOL bPlayed = PlaySound( NULL, SLOT_None*2, Sound, Location, 1.f, Radius.Len() ? appAtof(*Radius) : Sound->GetRadius(), 1.f,
				b3D ? 0 : SF_No3D, 0.f, 0.f, 0 );
			Ar.Logf( TEXT("UC1Audio: %s %s"), Sound->GetPathName(), bPlayed ? TEXT("plays") : TEXT("does not play") );
			return 1;
		}
		if( ParseCommand( &Str, TEXT("PLAY") ) )
		{
			// UC1AUDIO PLAY <cue>: the cue in 2D on a source of its own.
			FString CueName = ParseToken( Str, 0 ).Caps();
			INT Cue = FindCue( S, CueName );
			if( Cue<0 || !S->bDevice )
			{
				Ar.Logf( TEXT("UC1Audio: no cue %s"), *CueName );
				return 1;
			}
			INT Dot = CueName.InStr( TEXT(".") );
			RegisterPackageBank( S, Dot>=0 ? CueName.Left( Dot ) : CueName );
			Ar.Logf( TEXT("UC1Audio: %s %s"), *CueName, StartInst( S, Cue, -1, 0, CueName ) ? TEXT("plays") : TEXT("has nothing playable") );
			return 1;
		}
		return 0;
	}
	return 0;
	unguard;
}

/*-----------------------------------------------------------------------------
	Voice chat, the rest of the interface.
-----------------------------------------------------------------------------*/

void UUC1ALAudioSubsystem::ChangeVoiceChatter( DWORD IpAddr, DWORD ControllerPort, UBOOL Add )
{
	UC1_NOT_PORTED( 0x0004c8c0, TEXT("ChangeVoiceChatter (Xbox Communicator voice chat)") );
}

void UUC1ALAudioSubsystem::EnterVoiceChat()
{
	UC1_NOT_PORTED( 0x0004c370, TEXT("EnterVoiceChat (Xbox Communicator voice chat)") );
}

void UUC1ALAudioSubsystem::LeaveVoiceChat()
{
	UC1_NOT_PORTED( 0x0004c560, TEXT("LeaveVoiceChat (Xbox Communicator voice chat)") );
}

// UC1's subsystem has no LowQualitySound (its vtable goes from LeaveVoiceChat to NoteDestroy).
UBOOL UUC1ALAudioSubsystem::LowQualitySound()
{
	return 0;
}

// CleanUp (TU 0x000127c0) is empty.
void UUC1ALAudioSubsystem::CleanUp()
{
}

/*-----------------------------------------------------------------------------
	A movie's sound (Engine/Inc/UnMovie.h, FMovieAudioStream).

	One 2D source with a queue of small buffers the movie player fills; the frames played (the buffers done plus
	AL_SAMPLE_OFFSET) are the clock the movie's pictures follow. Full gain in no volume category: the Xbox played
	the movies' sound through a DirectSound stream of its own, outside XACT. An exclusive stream pauses every cue
	and the music while it plays.
-----------------------------------------------------------------------------*/

enum { UC1_MOVIE_BUFFER_FRAMES = 4096, UC1_MOVIE_BUFFERS = 12 };	// 12 x 4096 frames: 1.1 s at 44.1 kHz

class FUC1ALMovieStream : public FMovieAudioStream
{
public:
	FUC1AudioState*	S;				// NULL once the device is gone
	ALuint			Source;
	ALuint			Buffers[UC1_MOVIE_BUFFERS];
	TArray<ALuint>	Free;
	TArray<INT>		QueuedSizes;	// frames of each queued buffer, oldest first
	INT				Rate, Channels, Queued;
	DOUBLE			PlayedBase, LastPlayed;
	TArray<ALuint>	Paused;			// the other sources this stream paused

	FUC1ALMovieStream( FUC1AudioState* InS, INT InRate, INT InChannels, UBOOL bExclusive )
	:	S(InS), Source(0), Rate(InRate), Channels(InChannels), Queued(0), PlayedBase(0.0), LastPlayed(0.0)
	{
		GAL.alGenSources( 1, &Source );
		GAL.alGenBuffers( UC1_MOVIE_BUFFERS, Buffers );
		for( INT i=0; i<UC1_MOVIE_BUFFERS; i++ )
			Free.AddItem( Buffers[i] );
		GAL.alSourcei( Source, AL_SOURCE_RELATIVE, AL_TRUE );
		GAL.alSource3f( Source, AL_POSITION, 0.f, 0.f, 0.f );
		GAL.alSourcef( Source, AL_GAIN, 1.f );
		if( bExclusive )
		{
			for( INT i=0; i<S->Voices.Num(); i++ )
				PauseIfPlaying( S->Voices(i).Source );
			for( INT i=0; i<UC1_MUSIC_HANDLES; i++ )
				PauseIfPlaying( S->Music[i].Source );
		}
		S->MovieStreams.AddItem( this );
		// The time is where the movie's sound starts in a WaveFile= capture.
		debugf( NAME_Log, TEXT("UC1Audio: [%7.2f] movie sound stream opened (%i Hz, %i ch%s)"), (FLOAT)(appSeconds() - S->T0),
			Rate, Channels, bExclusive ? *FString::Printf( TEXT(", exclusive: %i other sources paused"), Paused.Num() ) : TEXT("") );
	}
	void PauseIfPlaying( ALuint Other )
	{
		ALint St = AL_STOPPED;
		GAL.alGetSourcei( Other, AL_SOURCE_STATE, &St );
		if( St == AL_PLAYING )
		{
			GAL.alSourcePause( Other );
			Paused.AddItem( Other );
		}
	}
	void Detach()
	{
		if( !S )
			return;
		GAL.alSourceStop( Source );
		GAL.alSourcei( Source, AL_BUFFER, 0 );
		GAL.alDeleteSources( 1, &Source );
		GAL.alDeleteBuffers( UC1_MOVIE_BUFFERS, Buffers );
		S->MovieStreams.RemoveItem( this );
		S = NULL;
	}
	~FUC1ALMovieStream()
	{
		if( !S )
			return;
		FUC1AudioState* St = S;
		Detach();
		// What this stream paused plays on, unless something stopped it meanwhile.
		for( INT i=0; i<Paused.Num(); i++ )
		{
			ALint State = AL_STOPPED;
			GAL.alGetSourcei( Paused(i), AL_SOURCE_STATE, &State );
			if( State == AL_PAUSED )
				GAL.alSourcePlay( Paused(i) );
		}
		debugf( NAME_Log, TEXT("UC1Audio: [%7.2f] movie sound stream closed after %.3f s played"), (FLOAT)(appSeconds() - St->T0),
			LastPlayed / Rate );
	}
	// Takes back the buffers that have played.
	void Service()
	{
		if( !S )
			return;
		ALint Processed = 0;
		GAL.alGetSourcei( Source, AL_BUFFERS_PROCESSED, &Processed );
		while( Processed-- > 0 && QueuedSizes.Num() )
		{
			ALuint B = 0;
			GAL.alSourceUnqueueBuffers( Source, 1, &B );
			PlayedBase += QueuedSizes(0);
			Queued -= QueuedSizes(0);
			QueuedSizes.Remove( 0 );
			Free.AddItem( B );
		}
	}
	// Starts the source when it has data and is not playing (the first data, or a queue that ran dry).
	void Kick()
	{
		if( !S )
			return;
		ALint St = AL_STOPPED;
		GAL.alGetSourcei( Source, AL_SOURCE_STATE, &St );
		if( St != AL_PLAYING && Queued > 0 )
			GAL.alSourcePlay( Source );
	}
	INT FreeFrames()
	{
		Service();
		return S ? Free.Num() * UC1_MOVIE_BUFFER_FRAMES : 0;
	}
	void Write( const SWORD* Pcm, INT Frames )
	{
		Service();
		while( S && Frames > 0 && Free.Num() )
		{
			INT N = Min<INT>( Frames, UC1_MOVIE_BUFFER_FRAMES );
			ALuint B = Free.Pop();
			GAL.alBufferData( B, UC2ALFormat(Channels), Pcm, N * Channels * sizeof(SWORD), Rate );
			GAL.alSourceQueueBuffers( Source, 1, &B );
			QueuedSizes.AddItem( N );
			Queued += N;
			Pcm += N * Channels;
			Frames -= N;
		}
		Kick();
	}
	DOUBLE PlayedFrames()
	{
		Service();
		if( !S )
			return LastPlayed;
		ALint Offset = 0;
		GAL.alGetSourcei( Source, AL_SAMPLE_OFFSET, &Offset );
		DOUBLE P = PlayedBase + (QueuedSizes.Num() ? Min<INT>( Offset, QueuedSizes(0) ) : 0);
		// Never backwards (a buffer can finish between the two queries above).
		LastPlayed = Max( LastPlayed, P );
		Kick();
		return LastPlayed;
	}
	INT QueuedFrames()
	{
		Service();
		return Queued;
	}
};

static void DetachMovieStreams( FUC1AudioState* S )
{
	while( S->MovieStreams.Num() )
		S->MovieStreams.Last()->Detach();
}

FMovieAudioStream* UUC1ALAudioSubsystem::OpenMovieAudio( INT Rate, INT Channels, UBOOL bExclusive )
{
	guard(UUC1ALAudioSubsystem::OpenMovieAudio);
	if( !State || !State->bDevice || Rate <= 0 || Channels < 1 || Channels > 2 )
		return NULL;
	return new FUC1ALMovieStream( State, Rate, Channels, bExclusive );
	unguard;
}

/*-----------------------------------------------------------------------------
	The End.
-----------------------------------------------------------------------------*/
