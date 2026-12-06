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

#pragma pack (push,8)

// Without a dynamic loader OpenAL is linked in, FindProcs takes the addresses of its functions.
#if !UT_NO_DLOPEN
#define AL_NO_PROTOTYPES
#define ALC_NO_PROTOTYPES
#else
#define AL_ALEXT_PROTOTYPES
#endif
#include "AL/al.h"
#include "AL/alc.h"

#ifdef _WIN32
#define SUPPORTS_EAX 1
#endif

#define DYNAMIC_BIND 1

// ALC_SOFT_system_events, which the system OpenAL headers on older Linux lack.
typedef void (CDECL *ALEventProc)(ALCenum EventType, ALCenum DeviceType, ALCdevice* Device, ALCsizei Length, const ALCchar* Message, void* UserParam);

#if SUPPORTS_EAX
typedef ALenum (*EAXSet)(const GUID*, ALuint, ALuint, ALvoid*, ALuint);
typedef ALenum (*EAXGet)(const GUID*, ALuint, ALuint, ALvoid*, ALuint);
#endif

#pragma pack (pop)

/*------------------------------------------------------------------------------------
	Helpers
------------------------------------------------------------------------------------*/

// Constants.
#define MAX_AUDIOCHANNELS 64
#define NUM_VOICE_BUFFERS 10

class UALAudioSubsystem;
class FALAudioStreamManager;

//
//	FALSoundBuffer.
//
class FALSoundBuffer
{
public:
	FALSoundBuffer( UALAudioSubsystem* AudioSubsystem );
	~FALSoundBuffer() noexcept(false);

	void Reset();

	static FALSoundBuffer* Init( USound* Sound, UALAudioSubsystem* AudioSubsystem );

	UALAudioSubsystem*	AudioSubsystem;
	FALAudioStream*		AudioStream;
	BYTE*				AudioStreamData;
	USound*				Sound;
	TArray<ALuint>		BufferIds;
	INT					BufferQueueIndex,
						BufferUnqueueIndex;
};


//
//	OpenAL implementation of FSoundSource.
//
class ALAUDIO_API FALSoundSource : public FSoundSource
{
public:
	FALSoundSource( UALAudioSubsystem* AudioSubsystem );
	~FALSoundSource() noexcept(false);

	UBOOL Update( FLOAT DeltaTime );

	void Play();
	void Stop();
	void Pause();

	UBOOL IsPaused() { return Paused; }
	UBOOL IsStopped();
	UBOOL IsFinished( FLOAT DeltaTime );

	UBOOL						Paused;
	ALuint						SourceId;
	FALSoundBuffer*				Buffer;
};


//
// OpenAL implementation of UAudioSubsystem.
//
class ALAUDIO_API UALAudioSubsystem : public UAudioSubsystem
{
	DECLARE_CLASS(UALAudioSubsystem,UAudioSubsystem,CLASS_Config,ALAudio)

	// Constructor.
	UALAudioSubsystem();
	void StaticConstructor();

	// UObject interface.
	void Destroy();
	void PostEditChange();
	void Shutdown();
	void ShutdownAfterError();
	void Serialize(FArchive& Ar);

	// UAudioSubsystem interface.

	// Initialization.
	virtual UBOOL Init();
	virtual void SetViewport( UViewport* Viewport );
	virtual void Flush( UBOOL Force );

	// Exec.
	virtual UBOOL Exec( const TCHAR* Cmd, FOutputDevice& Ar=*GLog );
	
	// Update.
	virtual UBOOL Update( FSceneNode* SceneNode );

	// Sound playback.
	virtual void PlaySound( FSoundSource* SoundSource );
	INT SeekStream( INT Handle, FLOAT Time );

	// VoIP handling.
	virtual UBOOL PlayVoicePacket( FVoiceInfo* VoiceInfo );

	// Notifications.
	virtual void NoteDestroy( AActor* Actor );
	virtual void NoteDestroy( USound* Sound );

	// Helper functions.
	virtual void SetTransientSource( FSoundSource* Source );
	virtual void SetEAXEffect();

	// Query functions.
	virtual FSoundSource* GetSource( INT SourceIndex ) { return Sources(SourceIndex); }
	virtual FSoundSource* GetTransientSource() { return TransientSource; }
	virtual INT GetNumSources() { return Sources.Num(); }
	
	// Dynamic binding.
	void FindProc( void*& ProcAddress, char* Name, char* SupportName, UBOOL& Supports, UBOOL AllowExt, UBOOL IsALC );
	void FindProcs( UBOOL AllowExt );
	UBOOL FindExt( const TCHAR* Name, UBOOL IsALC );
#if !__EMSCRIPTEN__
	void FollowDefaultDevice();
#endif

	// OpenAL
#if DYNAMIC_BIND
	#define AL_EXT(name) static UBOOL SUPPORTS##name;
	#define ALC_EXT(name) static UBOOL SUPPORTS##name;
	#define AL_PROC(ext,ret,func,parms) static ret (CDECL *func)parms;
	#define ALC_PROC(ext,ret,func,parms) static ret (CDECL *func)parms;
	#include "ALFuncs.h"
	#undef AL_EXT
	#undef ALC_EXT
	#undef AL_PROC
	#undef ALC_PROC
#endif

#if SUPPORTS_EAX
	static EAXGet alEAXGet;
	static EAXSet alEAXSet;
#endif

	// Error handling.
	static UBOOL alError( TCHAR* Text, UBOOL Log = 1 );

protected:
	// Variables.
	TArray<FALSoundSource*>		Sources;
	TArray<FALSoundBuffer*>		Buffers;
	FALSoundSource*				TransientSource;
	DOUBLE						LastHWUpdate,
								LastVoiceTime;
	UBOOL						DampenVolume,
								WantedCapture;

	// AL specific.
	ALCdevice*					SoundDevice;
	ALCcontext*					SoundContext;
	void*						DLLHandle;
	INT							EAXVersion;

#if WITH_SPEEX
	// Voice encoding/ decoding.
	FALVoiceModule*				VoiceModule;
#endif

	// Streaming sound.
	FALAudioStreamManager*		StreamManager;

	// Configuration.
	FLOAT						DopplerFactor,
								TimeBetweenHWUpdates,
								RollOff,
								SpatializedVoiceRadius,
								LocalZOffset;
	INT							MaxChannels,
								MaxEAXVersion;
	UBOOL						ReverseStereo,
								UsePrecache,
								UseEAX,
								Use3DSound,
								UseMMSYSTEM,
								UseDefaultDriver,
								DisablePitch,
								UseLowQualitySound,
								UseVAD,
								EnhancedDenoiser,
								UseSpatializedVoice;

	friend class FALSoundSource;
	friend class FALSoundBuffer;
	friend class FALVoiceModule;
};

#define AUTO_INITIALIZE_REGISTRANTS_ALAUDIO	\
	UALAudioSubsystem::StaticClass();

#endif

