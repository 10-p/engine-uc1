/*=============================================================================
	UC1MoviePrivate.h: the movie player of UC1's cooked movies.

	FUC1MoviePlayer plays one movie: the Theora stream of Movies/<Name>.ogv and its Vorbis stream. Each stream has
	its own reader on its own file handle and pulls only its own pages, so memory stays bounded (one 16 KB read
	buffer, the pages of one stream, one decoded picture) whatever the interleaving of the file. No thread: all
	the work happens in Advance(), called by the full-screen loop.
=============================================================================*/

#ifndef _INC_UC1MOVIEPRIVATE
#define _INC_UC1MOVIEPRIVATE

#include "UC1Movie.h"
#include <ogg/ogg.h>
#include <theora/theoradec.h>
#include <vorbis/codec.h>

/*-----------------------------------------------------------------------------
	FUC1OggReader: the packets of one logical stream of an Ogg file, read through GFileManager.
-----------------------------------------------------------------------------*/

enum EUC1OggCodec { OGGC_None, OGGC_Theora, OGGC_Vorbis };

struct FUC1OggReader
{
	FArchive*			Ar;
	INT					FileSize, FilePos;
	ogg_sync_state		Sync;
	ogg_stream_state	Stream;
	UBOOL				bSync, bStream, bEOF;
	INT					Serial;
	EUC1OggCodec		Codec;
	ogg_int64_t			LastGranule;	// of the selected stream, from the file's tail (-1: unknown)

	FUC1OggReader();
	~FUC1OggReader() { Close(); }
	// Opens Path and selects the first logical stream of the codec. 0: no such file or stream.
	UBOOL Open( const TCHAR* Path, EUC1OggCodec InCodec );
	void Close();
	// The next packet of the stream (valid until the next call). 0 at the end of the stream.
	UBOOL NextPacket( ogg_packet& Op );
private:
	UBOOL NextPage( ogg_page& Page );
	void ScanTail();
};

/*-----------------------------------------------------------------------------
	FUC1MoviePlayer.
-----------------------------------------------------------------------------*/

class FUC1MoviePlayer
{
public:
	FUC1MoviePlayer();
	~FUC1MoviePlayer();

	// Opens a cooked movie. Audio: the device to play its sound on, exclusively (NULL: silent, real-time clock).
	UBOOL Open( const TCHAR* File, UAudioSubsystem* Audio );
	// Brings the picture up to the movie's clock and keeps the sound queue filled. Returns 1 when the picture changed.
	UBOOL Advance();
	UBOOL HasEnded() { return bEnded; }
	INT   GetWidth() { return Width; }
	INT   GetHeight() { return Height; }
	INT   GetFrame() { return ShownFrame; }		// the picture shown, -1 before the first
	INT   GetFrameCount() { return FrameCount; }
	FLOAT GetFrameRate() { return Fps; }
	DOUBLE GetTime() { return Time; }			// the movie's clock, seconds
	// The picture: GetWidth()*GetHeight() texels, top row first, bytes B,G,R,A (alpha 255), converted from the
	// decoded Y'CbCr with the BT.601 matrix, limited range.
	const BYTE* GetBGRA() { return BGRA.Num() ? &BGRA(0) : NULL; }
	const TCHAR* GetDescription() { return *Description; }

	// The check commandlet's hooks: a clock other than appSeconds() and a sound sink other than the audio device.
	DOUBLE (*TestClock)();
	FMovieAudioStream* TestAudio;
	INT   GetAudioFrames() { return TotalAudioFrames; }		// of the stream, by its last granule
	INT   GetPassFrames() { return PassFrames; }			// sound frames the movie plays (padded to the pictures)
	INT   GetDecodedAudioFrames() { return AudioDecoded; }
	INT   GetDecodedPictures() { return DecodedFrame + 1; }
	INT   GetAudioRate() { return Rate; }

private:
	UBOOL				bOpen, bEnded;
	FString				Description;
	// video
	FUC1OggReader		VideoReader;
	th_info				Info;
	th_comment			Comment;
	th_setup_info*		Setup;
	th_dec_ctx*			Ctx;
	ogg_packet			FirstData;			// the first data packet, read while parsing the headers
	TArray<BYTE>		FirstDataBytes;
	UBOOL				bHaveFirstData;
	INT					Width, Height, FrameCount;
	FLOAT				Fps;
	INT					DecodedFrame;		// last frame fed to the decoder (-1: none)
	UBOOL				bPictureDirty;		// a decoded frame changed the picture since the last conversion
	INT					ShownFrame;
	TArray<BYTE>		BGRA;
	// sound
	UBOOL				bAudio;
	FUC1OggReader		AudioReader;
	vorbis_info			VI;
	vorbis_comment		VC;
	vorbis_dsp_state	VD;
	vorbis_block		VB;
	UBOOL				bVorbisInit, bVorbisDsp;
	INT					Rate, Channels;
	INT					TotalAudioFrames;	// of the stream (last granule): decoding stops there
	INT					PassFrames;			// the sound frames played: the stream padded with silence to the pictures
	INT					AudioDecoded;		// frames delivered so far (stream and padding)
	UBOOL				bAudioDone;
	FMovieAudioStream*	Stream;
	TArray<SWORD>		Pcm;
	// clock
	DOUBLE				Time;
	DOUBLE				RealStart;

	DOUBLE Now() { return TestClock ? TestClock() : appSeconds(); }
	UBOOL OpenVideo( const TCHAR* File );
	UBOOL OpenAudio( const TCHAR* File );
	void  CloseAudioDecoder();
	UBOOL DecodeTo( INT Frame );
	void  Convert();
	INT   ReadAudio( SWORD* Out, INT MaxFrames );
	void  FeedAudio();
};

#endif // _INC_UC1MOVIEPRIVATE

/*-----------------------------------------------------------------------------
	The End.
-----------------------------------------------------------------------------*/
