/*=============================================================================
	UC1ALAudio.h: Unreal Championship's audio device on OpenAL Soft.

	The Xbox subsystem (XBoxAudio.XBoxAudioSubsystem of the Title Update XBE) is
	UT2003's DirectSound subsystem whose sources play XACT cues: one sound bank
	(Everything.xsb), a cue per USound named after its upper-cased path, music
	as cues of the same bank. This device plays the cooked form of those banks
	(tools/cook-audio.py: Sounds/Everything.uc2cues, Sounds/<Bank>.uc2wb + .ogp,
	Music/<Cue>.ogg) the same way.

	The launcher includes this header only to register the classes: nothing of
	OpenAL or Vorbis is visible here (the state lives behind FUC1AudioState).
=============================================================================*/

#ifndef _INC_UC1ALAUDIO
#define _INC_UC1ALAUDIO

#include "Engine.h"

struct FUC1AudioState;

/*-----------------------------------------------------------------------------
	UUC1ALAudioSubsystem.
-----------------------------------------------------------------------------*/

class UUC1ALAudioSubsystem : public UAudioSubsystem
{
	DECLARE_CLASS(UUC1ALAudioSubsystem,UAudioSubsystem,CLASS_Config,UC1ALAudio)

	// The Xbox subsystem's configuration (TU 0x000488a0); the audio menu reads and writes the three volumes.
	UBOOL			UsePrecache;		// look every loaded sound's cue up when the viewport changes
	UBOOL			ReverseStereo;		// kept for the ini; the Xbox subsystem never reads it
	INT				Channels;			// sources (at most 32)
	FLOAT			MusicVolume;		// the music category's volume, 0..1
	FLOAT			SoundVolume;		// every effect's volume factor, 0..1
	FLOAT			VoiceVolume;		// SLOT_Talk sounds' volume factor, 0..1

	// This port's configuration.
	FStringNoInit	OutputDevice;		// alcOpenDevice name; empty = the default device
	FStringNoInit	Backends;			// OpenAL Soft backends to try, in order (its ALSOFT_DRIVERS, unless the environment sets that)
	FStringNoInit	WaveFile;			// render to this .wav with OpenAL Soft's wave writer (tests)
	INT				MaxVoices;			// OpenAL sources for the cues' waves
	UBOOL			UseEFX;				// the zones' I3DL2 reverb through EFX when the device has it
	UBOOL			UseHRTF;			// headphone virtualisation (OpenAL Soft's HRTF, stereo output), off by default
	UBOOL			CueLog;				// one DevSound line per cue request (DevSound is suppressed by default)

	// Everything else (OpenAL objects, cooked data, sources, music).
	FUC1AudioState*	State;

	// Constructors.
	UUC1ALAudioSubsystem();
	void StaticConstructor();

	// UObject interface.
	void Destroy();
	void PostEditChange();
	void ShutdownAfterError();
	void Serialize( FArchive& Ar );

	// UAudioSubsystem interface.
	UBOOL Init();
	void SetViewport( UViewport* Viewport );
	UBOOL Exec( const TCHAR* Cmd, FOutputDevice& Ar=*GLog );
	void Update( FSceneNode* SceneNode );
	void RegisterSound( USound* Sound );
	void UnregisterSound( USound* Sound );
	UBOOL PlaySound( AActor* Actor, INT Id, USound* Sound, FVector Location, FLOAT Volume, FLOAT Radius, FLOAT Pitch, INT Flags, FLOAT FadeInTime, FLOAT Priority=0.f, INT ViewportIndex=0 );
	UBOOL StopSound( AActor* Actor, USound* Sound );
	INT PlayMusic( FString Song, FLOAT FadeInTime );
	UBOOL StopMusic( INT SongHandle, FLOAT FadeOutTime );
	INT StopAllMusic( FLOAT FadeOutTime );
	void ChangeVoiceChatter( DWORD IpAddr, DWORD ControllerPort, UBOOL Add );
	void EnterVoiceChat();
	void LeaveVoiceChat();
	UBOOL LowQualitySound();
	void NoteDestroy( AActor* Actor );
	UViewport* GetViewport();
	void CleanUp();
	void Render( int flags );
	class FMovieAudioStream* OpenMovieAudio( INT Rate, INT Channels, UBOOL bExclusive );
};

/*-----------------------------------------------------------------------------
	UUC1AudioCheckCommandlet: `ucc-bin UC1ALAudio.UC1AudioCheck` loads the cooked cue
	table and every wave bank, resolves every cue to its wave and decodes every wave
	(no audio device needed); PACKAGES=1 also looks every Sound object of the loaded
	packages up the way the device does.
-----------------------------------------------------------------------------*/

class UUC1AudioCheckCommandlet : public UCommandlet
{
	DECLARE_CLASS(UUC1AudioCheckCommandlet,UCommandlet,CLASS_Transient,UC1ALAudio)
	void StaticConstructor();
	INT Main( const TCHAR* Parms );
};

#define AUTO_INITIALIZE_REGISTRANTS_UC1ALAUDIO \
	UUC1ALAudioSubsystem::StaticClass(); \
	UUC1AudioCheckCommandlet::StaticClass();

#endif // _INC_UC1ALAUDIO

/*-----------------------------------------------------------------------------
	The End.
-----------------------------------------------------------------------------*/
