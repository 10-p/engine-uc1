/*=============================================================================
	ALAudioSubsystem.h: Unreal OpenAL Audio interface object.
	Copyright 1999-2001 Epic Games, Inc. All Rights Reserved.

Revision history:
	* Created by Daniel Vogel.
	* Ported to Linux by Ryan C. Gordon.
=============================================================================*/

#ifndef _INC_ALAUDIOSUBSYSTEM
#define _INC_ALAUDIOSUBSYSTEM

/*------------------------------------------------------------------------------------
	Dependencies.
------------------------------------------------------------------------------------*/

#ifdef __EMSCRIPTEN__
// The web links openal-soft statically; include its headers for the function declarations FindProcs binds
// to directly.
#include <AL/al.h>
#include <AL/alc.h>
#else
#include "altypes.h"
#include "alctypes.h"
typedef struct ALCdevice_struct ALCdevice;
typedef struct ALCcontext_struct ALCcontext;
#endif

// EAX on every platform: the OpenAL shipped everywhere (openal-soft) implements EAX 2.0-5.0 itself. Whether
// it is there is decided at run time by the library: the EAX3.0 extension string and EAXSet/EAXGet in
// alGetProcAddress (UALAudioSubsystem::Init). A build of it without EAX reports neither.
//
// Windows gets GUID from <windows.h>; everywhere else it is eax.h's layout with 32-bit fields, declared here
// first because the EAXSet/EAXGet typedefs below need it (eax.h's own copy is behind the same guard).
#if !defined(_WIN32) && !defined(GUID_DEFINED)
#define GUID_DEFINED
typedef struct _GUID
{
	unsigned int	Data1;
	unsigned short	Data2;
	unsigned short	Data3;
	unsigned char	Data4[8];
} GUID;
#endif
typedef ALenum (*EAXSet)(const GUID*, ALuint, ALuint, ALvoid*, ALuint);
typedef ALenum (*EAXGet)(const GUID*, ALuint, ALuint, ALvoid*, ALuint);

/*------------------------------------------------------------------------------------
	Helpers
------------------------------------------------------------------------------------*/

// Constants.

#define MAX_AUDIOCHANNELS 32
#define MAX_AUDIOSTREAMS 8
#define BUFFERS_PER_STREAM 4
#define STREAM_CHUNKSIZE 65536
#define OCCLUSION_FACTOR 0.35f
#define PLAYING_PRIORITY_MULTIPLIER 1.0f
#define DISTANCE_FACTOR ( 0.01875f )
//#define DISTANCE_FACTOR (( 2.f / 254.f ) / ( 0.0254f / 2.f ))

// AL_DLL is the OpenAL Soft built with the engine (beside the binary); the fallback is the system's.
#if __WIN32__
// OpenAL32.dll on both widths: the name cmake/OpenALMingw.cmake stages OpenAL Soft under, beside the exe.
#define AL_DLL TEXT("OpenAL32.dll")
#define AL_DEFAULT_DLL TEXT("DefOpenAL32.dll")
#else
#define AL_DLL TEXT("libopenal.so")
#define AL_DEFAULT_DLL TEXT("libopenal.so.1")
#endif
/*------------------------------------------------------------------------------------
	UGenericAudioSubsystem.
------------------------------------------------------------------------------------*/

struct ALSource
{
	USound*		Sound;
	ALuint		Source;
	AActor*		Actor;
	FVector		Location;
	FLOAT		Priority;
	FLOAT		Radius;
	FLOAT		ZoneRadius;
	FLOAT		UsedRadius;
	FLOAT		WantedRadius;
	DOUBLE		LastChange;
	FLOAT		Volume;
	FLOAT		FadeDuration;
	FLOAT		FadeTime;
	EFadeMode	FadeMode;
	INT			Flags;
	INT			Id;
	UBOOL		Started;
	UBOOL		Paused;
};

struct ALBuffer
{
	ALuint		Buffer;
	INT			Flags;
	FString		Name;
};

struct ALStream
{
	ALuint		Buffer[BUFFERS_PER_STREAM];
	INT			Id;
	INT			Flags;
	INT			Counter;
	INT			Processed;
	INT			Rate;
	UBOOL		Alive;
	UBOOL		Reset;
	ALuint		Format;
	void*		Data;
	FString		Name;
};

struct ALAmbient
{
	AActor*		Actor;
	FLOAT		Priority;
	DWORD		Flags;
	INT			Id;
};

//
// The Generic implementation of UAudioSubsystem.
//
class ALAUDIO_API UALAudioSubsystem : public UAudioSubsystem
{
	DECLARE_CLASS(UALAudioSubsystem,UAudioSubsystem,CLASS_Config,ALAudio)

	// Variables.
	UViewport*	Viewport;
	UViewport*	DummyViewport;
	DOUBLE		LastTime;
	DOUBLE		LastHWUpdate;
	FVector		LastPosition;
	UBOOL		LastRealtime;
	FString		PendingSong;
	UI3DL2Listener*		OldListener;
	FPointRegion		RegionListener;
	TArray<AActor*>		StaticAmbientSounds;

	// Channels.
	TArray<ALSource>	Sources;
	TArray<ALBuffer>	Buffers;
	TArray<ALStream>	Streams;

	// AL specific
	ALCdevice*	SoundDevice;
	ALCcontext* SoundContext;
	void*		DLLHandle;

	// Configuration.
	FLOAT		DopplerFactor,
				MusicVolume,
				AmbientVolume,
				SoundVolume,
				TimeBetweenHWUpdates,
				RollOff;
	INT			MaxChannels;
	UBOOL		ReverseStereo,
				UsePrecache,
				UseEAX,
				Use3DSound,
				UseMMSYSTEM,
				UseDefaultDriver,
				DisablePitch,
				UseLowQualitySound,
				UseHRTF;			// headphone virtualisation; the player's choice, off by default
    DWORD       RenderFlags; // sjs


	// Stats.
	class FALAudioStats
	{
	public:

		INT		STATS_FirstEntry,
				STATS_PlaySoundCycles,
				STATS_UpdateCycles,
				STATS_OcclusionCycles,
				STATS_PlaySoundCalls,
				STATS_OccludedSounds,
				STATS_ActiveStreamingSounds,
				STATS_ActiveRegularSounds,
				STATS_StoppedSounds,
				STATS_LastEntry;
		FALAudioStats();
		void Init();
	} ALAudioStats;

	// Constructor.
	UALAudioSubsystem();
	void StaticConstructor();

	// UObject interface.
	void Destroy();
	void PostEditChange();
	void ShutdownAfterError();
	void Serialize(FArchive& Ar);

	// UAudioSubsystem interface.
	UBOOL Init();
	void SetViewport( UViewport* Viewport );
	UBOOL Exec( const TCHAR* Cmd, FOutputDevice& Ar=*GLog );
	void Update( FSceneNode* SceneNode );
	void RegisterSound( USound* Sound );
	void UnregisterSound( USound* Sound );
	UBOOL PlaySound( AActor* Actor, INT Id, USound* Sound, FVector Location, FLOAT Volume, FLOAT Radius, FLOAT Pitch, INT Flags, FLOAT FadeDuration, FLOAT Priority = 0.f, INT ViewportIndex = 0 );
	UBOOL StopSound( AActor* Actor, USound* Sound );
	
	INT PlayMusic( FString Song, FLOAT FadeInTime );
	UBOOL StopMusic( INT SongHandle, FLOAT FadeOutTime );
	INT StopAllMusic( FLOAT FadeOutTime );

	UBOOL LowQualitySound() { return UseLowQualitySound; }

	void ChangeVoiceChatter( DWORD IpAddr, DWORD ControllerPort, UBOOL Add );
	void EnterVoiceChat();
	void LeaveVoiceChat();

	void NoteDestroy( AActor* Actor );
	UViewport* GetViewport();
    void Render( int flags ); // sjs

	// Internal functions.
	void UpdateAmbientSounds( TArray<ALAmbient>& AmbientSounds, AActor* Actor, ULevel* Level, FVector& ViewLocation );
	void SetVolumes();
	void StopSound( INT Index );
	FLOAT SoundPriority( UViewport* Viewport, FVector Location, FLOAT Volume, FLOAT Radius, INT Flags );
	INT GetNewStream();
	void SetI3DL2Listener( UI3DL2Listener* Listener );
	UBOOL alError( TCHAR* Text, UBOOL Log = true );

	// Dynamic binding: the entry points are class members, so on the web (openal-soft linked statically) FindProcs
	// can bind each to the global function of the same name.
	#define AL_EXT(name) static UBOOL SUPPORTS##name;
	#define AL_PROC(ext,ret,func,parms) static ret (CDECL *func)parms;
	#include "ALFuncs.h"
	#undef AL_EXT
	#undef AL_PROC
	void FindProc( void*& ProcAddress, char* Name, char* SupportName, UBOOL& Supports, UBOOL AllowExt );
	void FindProcs( UBOOL AllowExt );
	UBOOL FindExt( const TCHAR* Name );
};

#define AUTO_INITIALIZE_REGISTRANTS_ALAUDIO	\
	UALAudioSubsystem::StaticClass();

#endif
