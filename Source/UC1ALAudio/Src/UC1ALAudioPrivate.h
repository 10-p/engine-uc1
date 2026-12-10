/*=============================================================================
	UC1ALAudioPrivate.h: internals of Unreal Championship's OpenAL audio device.

	Three layers, one file each:
	  UC2AudioData.cpp         the cooked data: cue tables (.uc2cues), wave bank indexes
	                           (.uc2wb), Vorbis decoding; the formats engine-uc2's device reads
	  UC2ALDevice.cpp          OpenAL: binding (dlopen natively, static on the web), backend
	                           report, EFX reverb from I3DL2 parameters
	  UC1ALAudioSubsystem.cpp  the Xbox subsystem's behaviour: sources, priorities, cues,
	                           per-viewport listeners, ambient sounds, music
=============================================================================*/

#ifndef _INC_UC1ALAUDIOPRIVATE
#define _INC_UC1ALAUDIOPRIVATE

#include "UC1ALAudio.h"

// Natively nothing calls OpenAL by name (the library is loaded at run time). On the web it is linked in, and
// UC2ALDevice.cpp takes the prototypes to fill the table with the symbols themselves.
#ifndef UC2AL_WITH_PROTOTYPES
#define AL_NO_PROTOTYPES 1
#define ALC_NO_PROTOTYPES 1
#endif
#include "AL/al.h"
#include "AL/alc.h"
#include "AL/alext.h"
#include "AL/efx.h"

/*-----------------------------------------------------------------------------
	OpenAL entry points. Natively libopenal is loaded with dlopen when the device
	starts (no library, no device: the game runs silent); under Emscripten
	the same table is filled with the statically linked symbols.
-----------------------------------------------------------------------------*/

#define UC2AL_CORE_FUNCS(X) \
	X(alcOpenDevice, LPALCOPENDEVICE) \
	X(alcCloseDevice, LPALCCLOSEDEVICE) \
	X(alcCreateContext, LPALCCREATECONTEXT) \
	X(alcDestroyContext, LPALCDESTROYCONTEXT) \
	X(alcMakeContextCurrent, LPALCMAKECONTEXTCURRENT) \
	X(alcGetError, LPALCGETERROR) \
	X(alcGetString, LPALCGETSTRING) \
	X(alcGetIntegerv, LPALCGETINTEGERV) \
	X(alcIsExtensionPresent, LPALCISEXTENSIONPRESENT) \
	X(alcGetProcAddress, LPALCGETPROCADDRESS) \
	X(alGetString, LPALGETSTRING) \
	X(alGetError, LPALGETERROR) \
	X(alIsExtensionPresent, LPALISEXTENSIONPRESENT) \
	X(alGetProcAddress, LPALGETPROCADDRESS) \
	X(alDistanceModel, LPALDISTANCEMODEL) \
	X(alDopplerFactor, LPALDOPPLERFACTOR) \
	X(alListenerf, LPALLISTENERF) \
	X(alListener3f, LPALLISTENER3F) \
	X(alListenerfv, LPALLISTENERFV) \
	X(alGenSources, LPALGENSOURCES) \
	X(alDeleteSources, LPALDELETESOURCES) \
	X(alSourcef, LPALSOURCEF) \
	X(alSource3f, LPALSOURCE3F) \
	X(alSourcei, LPALSOURCEI) \
	X(alSource3i, LPALSOURCE3I) \
	X(alGetSourcei, LPALGETSOURCEI) \
	X(alGetSourcef, LPALGETSOURCEF) \
	X(alGetSource3f, LPALGETSOURCE3F) \
	X(alSourcePlay, LPALSOURCEPLAY) \
	X(alSourceStop, LPALSOURCESTOP) \
	X(alSourcePause, LPALSOURCEPAUSE) \
	X(alSourceRewind, LPALSOURCEREWIND) \
	X(alSourceQueueBuffers, LPALSOURCEQUEUEBUFFERS) \
	X(alSourceUnqueueBuffers, LPALSOURCEUNQUEUEBUFFERS) \
	X(alGenBuffers, LPALGENBUFFERS) \
	X(alDeleteBuffers, LPALDELETEBUFFERS) \
	X(alBufferData, LPALBUFFERDATA) \
	X(alBufferiv, LPALBUFFERIV)

#define UC2AL_EFX_FUNCS(X) \
	X(alGenEffects, LPALGENEFFECTS) \
	X(alDeleteEffects, LPALDELETEEFFECTS) \
	X(alEffecti, LPALEFFECTI) \
	X(alEffectf, LPALEFFECTF) \
	X(alGenFilters, LPALGENFILTERS) \
	X(alDeleteFilters, LPALDELETEFILTERS) \
	X(alFilteri, LPALFILTERI) \
	X(alFilterf, LPALFILTERF) \
	X(alGenAuxiliaryEffectSlots, LPALGENAUXILIARYEFFECTSLOTS) \
	X(alDeleteAuxiliaryEffectSlots, LPALDELETEAUXILIARYEFFECTSLOTS) \
	X(alAuxiliaryEffectSloti, LPALAUXILIARYEFFECTSLOTI) \
	X(alAuxiliaryEffectSlotf, LPALAUXILIARYEFFECTSLOTF)

struct FUC2AL
{
#define UC2AL_DECLARE(Name,Type) Type Name;
	UC2AL_CORE_FUNCS(UC2AL_DECLARE)
	UC2AL_EFX_FUNCS(UC2AL_DECLARE)
#undef UC2AL_DECLARE
};
extern FUC2AL GAL;

/*-----------------------------------------------------------------------------
	The cooked data (format: the writer, tools/cook-audio.py).
-----------------------------------------------------------------------------*/

enum { UC2_LOOP_INFINITE = 65535 };

// XACT sound categories as the cue table names them; the Xbox subsystem drives category 0 (music) only.
enum EUC2Category
{
	CAT_Music	= 0,
	CAT_FX		= 1,
	CAT_Voice	= 2,
	CAT_Max		= 3,
};

// Playlist types of a play event (XACT 'Playlist Type').
enum EUC2Playlist
{
	PL_Random				= 0,
	PL_Ordered				= 1,
	PL_Shuffle				= 2,
	PL_ParameterControlled	= 3,
	PL_RandomNoRepeat		= 4,
	PL_OrderedFromRandom	= 5,
};

struct FUC2Wave
{
	FString		Name;
	FString		DataFile;		// a music bank's wave: its own file, relative to the Sounds directory
	INT			Offset, Size, Rate, Channels, Frames, LoopStart, LoopLength;
	UBOOL		bMissing;
	ALuint		Buffer;			// decoded as is (0 = not yet)
	ALuint		MonoBuffer;		// downmixed for 3D voices (stereo waves only)
	UBOOL		bDecodeFailed;
	DOUBLE		LastUsed;		// The decoded-wave cache evicts the least recently used buffers
	FUC2Wave() : Offset(0), Size(0), Rate(0), Channels(0), Frames(0), LoopStart(0), LoopLength(0), bMissing(0),
		Buffer(0), MonoBuffer(0), bDecodeFailed(0), LastUsed(0.0) {}
};

struct FUC2WaveBank
{
	FString				Name;		// the bank's name as the cue table's variations give it
	FString				File;		// index file it was read from, e.g. ANNOUNCERMAIN_DET.uc2wb
	FString				Lang;
	FString				DataFile;	// path relative to the cooked Sounds directory
	UBOOL				bStream;	// music: each wave streamed from its own file
	TArray<FUC2Wave>	Waves;
	TArray<BYTE>		Data;		// the .ogp, loaded on first use
	UBOOL				bDataTried;
	FUC2WaveBank() : bStream(0), bDataTried(0) {}
};

struct FUC2Variation
{
	FString		BankName;
	INT			Bank;			// index into the loaded wave banks, resolved on first play (-1 = not yet)
	INT			Entry, Weight;
	FUC2Variation() : Bank(-1), Entry(0), Weight(-1) {}
};

// Set Volume / Set Pitch events. Low-pass, LFO, envelope, mix bin and loop-start events are kept by the
// parser only as counts (see FUC2Sound::IgnoredEvents).
enum EUC2EventKind { EV_SetVolume, EV_SetPitch };
enum EUC2EventMode { EM_Set, EM_Random, EM_Fade };
struct FUC2Event
{
	BYTE	Kind, Mode;
	UBOOL	bRelative;
	INT		Time, Steps, Duration, Low, High;
};

struct FUC2Track
{
	UBOOL					bHasPlay;
	INT						PlayTime, Delay, Loops, Playlist, PitchLow, PitchHigh, VolLow, VolHigh;
	UBOOL					bNewVariation;
	TArray<FUC2Variation>	Variations;
	TArray<FUC2Event>		Events;
	// playlist state, shared by every play of this sound (as XACT keeps it in the bank)
	INT						LastVariation;
	TArray<INT>				Bag;
	FUC2Track() : bHasPlay(0), PlayTime(0), Delay(0), Loops(0), Playlist(0), PitchLow(0), PitchHigh(0),
		VolLow(0), VolHigh(0), bNewVariation(0), LastVariation(-1) {}
};

struct FUC2Rpc
{
	FString		Name;
	INT			Track;
	TArray<INT>	X, Y;
	FLOAT Evaluate( FLOAT Value01 ) const;
};

struct FUC2Sound
{
	FString				Name;
	INT					Priority;
	INT					Volume;			// mB, the sound's own volume plus its group's (the .xsb bakes both in)
	INT					Pitch;			// cents
	INT					Category;		// EUC2Category, or -1
	FString				Layer;			// the XACT sound layer, empty for none
	UBOOL				bHeadroomBoost;
	INT					I3DL2;			// reverb send, mB
	UBOOL				bIs3D;
	FLOAT				MinDistance, MaxDistance, Rolloff;
	INT					LengthMs;		// -1: loops forever
	INT					Loops;
	INT					IgnoredEvents;
	TArray<FUC2Rpc>		Rpcs;
	TArray<FUC2Track>	Tracks;
	FUC2Sound() : Priority(0), Volume(0), Pitch(0), Category(-1), bHeadroomBoost(0), I3DL2(0), bIs3D(0),
		MinDistance(1.f), MaxDistance(1e9f), Rolloff(1.f), LengthMs(0), Loops(0), IgnoredEvents(0) {}
};

struct FUC2Cue
{
	FString			Name;
	UBOOL			bQueue;			// waits for a playing cue of its sound's layer instead of stopping it
	TArray<INT>		Sounds;
	TArray<INT>		Weights;
	FUC2Cue() : bQueue(0) {}
};

struct FUC2SoundBank
{
	FString				Name;
	TArray<FUC2Sound>	Sounds;
	TArray<FUC2Cue>		Cues;
	TMap<FString,INT>	CueIndex;	// cue name (case-insensitive) -> Cues index
};

// Parsing. Return 0 and fill Error when the file is unusable.
UBOOL UC2LoadSoundBank( const TCHAR* Path, FUC2SoundBank& Bank, FString& Error );
UBOOL UC2LoadWaveBank( const TCHAR* Path, FUC2WaveBank& Bank, FString& Error );
// The bank name in a wave bank index's header ("" when the file is not one), without reading its waves.
FString UC2WaveBankName( const TCHAR* Path );

// Vorbis from memory. A wave decodes to whole Vorbis blocks when the decoder does not apply the end-of-stream
// granule position: Frames > 0 cuts the result to the source's length from the index (Trimmed = frames removed).
UBOOL UC2DecodeVorbis( const BYTE* Data, INT Size, TArray<SWORD>& Pcm, INT& Channels, INT& Rate, FString& Error,
	INT Frames=0, INT* Trimmed=NULL );

struct FUC2VorbisStream
{
	void*			Impl;
	INT				Channels, Rate;
	INT				Frames, Position;	// Frames > 0: the stream ends there (see UC2DecodeVorbis)
	FUC2VorbisStream() : Impl(NULL), Channels(0), Rate(0), Frames(0), Position(0) {}
	~FUC2VorbisStream() { Close(); }
	UBOOL Open( TArray<BYTE>& InData, FString& Error );	// takes over InData (swapped out)
	INT Read( SWORD* Out, INT MaxFrames );				// frames read, 0 at the end
	UBOOL Rewind();
	void Close();
};

/*-----------------------------------------------------------------------------
	OpenAL device helpers (UC2ALDevice.cpp).
-----------------------------------------------------------------------------*/

UBOOL UC2ALBind( FString& Error );				// load libopenal and resolve the core entry points
void UC2ALUnbind();
UBOOL UC2ALBindEFX();							// after a context is current
ALenum UC2ALFormat( INT Channels );
void UC2ALWatchAppBackground( ALCdevice* Device, UBOOL bOn );	// the device pauses while SDL reports the app in the background

// OpenAL Soft's own log (alsoft_set_log_callback, when the library has it), captured while the device opens:
// it is the only place that says which backend was chosen and why the others were not.
void UC2ALCaptureLog( UBOOL bOn );
// After the device opened (or failed to): the backend chosen ("" if none was), and one line saying which
// backends were tried in which order and what happened to each. Warnings and errors the library logged
// meanwhile go to Problems (one per line), for the log.
FString UC2ALBackendReport( const TCHAR* Order, FString& Chosen, TArray<FString>& Problems );

// An I3DL2 listener (DSI3DL2LISTENER): levels in mB, times in seconds, diffusion and density in percent.
struct FUC2I3DL2
{
	const TCHAR*	Name;
	INT				Room, RoomHF;
	FLOAT			RoomRolloff, DecayTime, DecayHFRatio;
	INT				Reflections;
	FLOAT			ReflectionsDelay;
	INT				Reverb;
	FLOAT			ReverbDelay, Diffusion, Density, HFReference;
};
void UC2ALLoadReverb( ALuint Effect, UBOOL bEAX, const FUC2I3DL2& P );

#endif // _INC_UC1ALAUDIOPRIVATE

/*-----------------------------------------------------------------------------
	The End.
-----------------------------------------------------------------------------*/
