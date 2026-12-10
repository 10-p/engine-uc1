/*=============================================================================
	UC1MoviePlayer.cpp: FUC1MoviePlayer, the cooked-movie player (Ogg Theora + Vorbis).

	The Xbox's movie thread (TU 0x0002fa20) shows a picture when the sound stream's clock reaches its time and
	unpauses the sound with the first picture; here frame n is on screen while the clock is in [n/fps, (n+1)/fps),
	the clock being the sound played so far (real time when there is no sound). The cooked sound ends one frame
	early (the WMVs' tracks end where the last picture starts), so it is padded with silence to the pictures'
	length: with sound the clock reaches the end of the last picture when the sound has played out.
=============================================================================*/

#include "UC1MoviePrivate.h"

/*-----------------------------------------------------------------------------
	FUC1OggReader.
-----------------------------------------------------------------------------*/

enum { OGG_READ_CHUNK = 16384 };

FUC1OggReader::FUC1OggReader()
:	Ar(NULL), FileSize(0), FilePos(0), bSync(0), bStream(0), bEOF(0), Serial(-1), Codec(OGGC_None), LastGranule(-1)
{}

void FUC1OggReader::Close()
{
	if( bStream )
		ogg_stream_clear( &Stream );
	if( bSync )
		ogg_sync_clear( &Sync );
	bStream = bSync = 0;
	if( Ar )
		delete Ar;
	Ar = NULL;
	Serial = -1;
}

static EUC1OggCodec PacketCodec( const unsigned char* Body, long Bytes )
{
	if( Bytes >= 7 && Body[0] == 0x80 && appMemcmp( Body+1, "theora", 6 ) == 0 )
		return OGGC_Theora;
	if( Bytes >= 7 && Body[0] == 0x01 && appMemcmp( Body+1, "vorbis", 6 ) == 0 )
		return OGGC_Vorbis;
	return OGGC_None;
}

UBOOL FUC1OggReader::NextPage( ogg_page& Page )
{
	while( ogg_sync_pageout( &Sync, &Page ) != 1 )
	{
		INT N = Min<INT>( OGG_READ_CHUNK, FileSize - FilePos );
		if( N <= 0 )
		{
			bEOF = 1;
			return 0;
		}
		char* Buffer = ogg_sync_buffer( &Sync, N );
		Ar->Serialize( Buffer, N );
		ogg_sync_wrote( &Sync, N );
		FilePos += N;
	}
	return 1;
}

UBOOL FUC1OggReader::Open( const TCHAR* Path, EUC1OggCodec InCodec )
{
	guard(FUC1OggReader::Open);
	Close();
	Codec = InCodec;
	Ar = GFileManager->CreateFileReader( Path );
	if( !Ar )
		return 0;
	FileSize = Ar->TotalSize();
	FilePos = 0;
	bEOF = 0;
	ogg_sync_init( &Sync );
	bSync = 1;
	// The beginning-of-stream pages of every logical stream come first: take the first of our codec.
	ogg_page Page;
	while( NextPage( Page ) )
	{
		if( !ogg_page_bos( &Page ) )
			break;
		if( Serial == -1 && PacketCodec( Page.body, Page.body_len ) == Codec )
		{
			Serial = ogg_page_serialno( &Page );
			ogg_stream_init( &Stream, Serial );
			bStream = 1;
			ogg_stream_pagein( &Stream, &Page );
		}
	}
	if( Serial == -1 )
	{
		Close();
		return 0;
	}
	// The first page after the beginning-of-stream pages may already be ours.
	if( !bEOF && ogg_page_serialno( &Page ) == Serial )
		ogg_stream_pagein( &Stream, &Page );
	ScanTail();
	return 1;
	unguard;
}

// The granule position of the stream's last page (Theora: the last frame; Vorbis: the sample count), read from the
// end of the file, then back to where reading was.
void FUC1OggReader::ScanTail()
{
	LastGranule = -1;
	INT Pos = Ar->Tell();
	for( INT Window = 65536; Window <= 1048576 && LastGranule < 0; Window *= 4 )
	{
		INT Start = Max( 0, FileSize - Window );
		INT Len = FileSize - Start;
		TArray<BYTE> Tail;
		Tail.Add( Len );
		Ar->Seek( Start );
		Ar->Serialize( &Tail(0), Len );
		for( INT i=0; i+27 <= Len; i++ )
		{
			if( Tail(i) != 'O' || Tail(i+1) != 'g' || Tail(i+2) != 'g' || Tail(i+3) != 'S' || Tail(i+4) != 0 )
				continue;
			INT Segments = Tail(i+26);
			if( i + 27 + Segments > Len )
				continue;
			INT BodyLen = 0;
			for( INT s=0; s<Segments; s++ )
				BodyLen += Tail(i+27+s);
			if( i + 27 + Segments + BodyLen > Len )
				continue;
			ogg_int64_t Granule = 0;
			for( INT b=7; b>=0; b-- )
				Granule = (Granule << 8) | Tail(i+6+b);
			INT PageSerial = Tail(i+14) | (Tail(i+15)<<8) | (Tail(i+16)<<16) | (Tail(i+17)<<24);
			if( PageSerial == Serial && Granule >= 0 )
				LastGranule = Granule;
			i += 26 + Segments + BodyLen;
		}
		if( Start == 0 )
			break;
	}
	Ar->Seek( Pos );
}

UBOOL FUC1OggReader::NextPacket( ogg_packet& Op )
{
	if( !bStream )
		return 0;
	for( ;; )
	{
		INT R = ogg_stream_packetout( &Stream, &Op );
		if( R == 1 )
			return 1;
		if( R < 0 )
			continue;	// a hole in the data: take what follows
		ogg_page Page;
		do
		{
			if( !NextPage( Page ) )
				return 0;
		}
		while( ogg_page_serialno( &Page ) != Serial );
		ogg_stream_pagein( &Stream, &Page );
	}
}

/*-----------------------------------------------------------------------------
	FUC1MoviePlayer: setup.
-----------------------------------------------------------------------------*/

FUC1MoviePlayer::FUC1MoviePlayer()
:	TestClock(NULL), TestAudio(NULL), bOpen(0), bEnded(0), Setup(NULL), Ctx(NULL), bHaveFirstData(0), Width(0),
	Height(0), FrameCount(0), Fps(0.f), DecodedFrame(-1), bPictureDirty(0), ShownFrame(-1), bAudio(0), bVorbisInit(0),
	bVorbisDsp(0), Rate(0), Channels(0), TotalAudioFrames(0), PassFrames(0), AudioDecoded(0), bAudioDone(0),
	Stream(NULL), Time(0.0), RealStart(0.0)
{
	appMemzero( &FirstData, sizeof(FirstData) );
	th_info_init( &Info );
	th_comment_init( &Comment );
}

FUC1MoviePlayer::~FUC1MoviePlayer()
{
	guard(FUC1MoviePlayer::~FUC1MoviePlayer);
	if( Stream && Stream != TestAudio )
		delete Stream;
	Stream = NULL;
	CloseAudioDecoder();
	if( bVorbisInit )
	{
		vorbis_comment_clear( &VC );
		vorbis_info_clear( &VI );
	}
	if( Ctx )
		th_decode_free( Ctx );
	if( Setup )
		th_setup_free( Setup );
	th_comment_clear( &Comment );
	th_info_clear( &Info );
	unguard;
}

UBOOL FUC1MoviePlayer::OpenVideo( const TCHAR* File )
{
	guard(FUC1MoviePlayer::OpenVideo);
	if( !VideoReader.Open( File, OGGC_Theora ) )
	{
		debugf( NAME_Log, TEXT("UC1Movie: %s has no Theora stream"), File );
		return 0;
	}
	ogg_packet Op;
	while( VideoReader.NextPacket( Op ) )
	{
		INT R = th_decode_headerin( &Info, &Comment, &Setup, &Op );
		if( R < 0 )
		{
			debugf( NAME_Log, TEXT("UC1Movie: %s: bad Theora header (%i)"), File, R );
			return 0;
		}
		if( R == 0 )
		{
			// The first data packet: kept for the first DecodeTo.
			FirstData = Op;
			FirstDataBytes.Empty();
			if( Op.bytes > 0 )
			{
				FirstDataBytes.Add( Op.bytes );
				appMemcpy( &FirstDataBytes(0), Op.packet, Op.bytes );
			}
			bHaveFirstData = 1;
			break;
		}
	}
	if( !Setup || !bHaveFirstData )
		return 0;
	Ctx = th_decode_alloc( &Info, Setup );
	if( !Ctx )
		return 0;
	Width		= Info.pic_width;
	Height		= Info.pic_height;
	Fps			= Info.fps_denominator ? (FLOAT)Info.fps_numerator / Info.fps_denominator : 30.f;
	FrameCount	= VideoReader.LastGranule >= 0 ? (INT)th_granule_frame( Ctx, VideoReader.LastGranule ) + 1 : 0;
	if( FrameCount <= 0 )
	{
		debugf( NAME_Log, TEXT("UC1Movie: %s: no frame count (no granule position at the end)"), File );
		return 0;
	}
	BGRA.Empty();
	BGRA.AddZeroed( Width * Height * 4 );
	DecodedFrame = -1;
	return 1;
	unguard;
}

UBOOL FUC1MoviePlayer::OpenAudio( const TCHAR* File )
{
	guard(FUC1MoviePlayer::OpenAudio);
	if( !AudioReader.Open( File, OGGC_Vorbis ) )
		return 0;
	vorbis_info_init( &VI );
	vorbis_comment_init( &VC );
	bVorbisInit = 1;
	ogg_packet Op;
	for( INT i=0; i<3; i++ )
	{
		if( !AudioReader.NextPacket( Op ) || vorbis_synthesis_headerin( &VI, &VC, &Op ) < 0 )
		{
			debugf( NAME_Log, TEXT("UC1Movie: %s: bad Vorbis header %i"), File, i );
			AudioReader.Close();
			return 0;
		}
	}
	vorbis_synthesis_init( &VD, &VI );
	vorbis_block_init( &VD, &VB );
	bVorbisDsp = 1;
	Rate = VI.rate;
	Channels = VI.channels;
	// The end-of-stream granule position is the stream's length: decoding stops there (the last Vorbis block
	// decodes past it).
	TotalAudioFrames = AudioReader.LastGranule >= 0 ? (INT)AudioReader.LastGranule : MAXINT;
	return 1;
	unguard;
}

void FUC1MoviePlayer::CloseAudioDecoder()
{
	if( bVorbisDsp )
	{
		vorbis_block_clear( &VB );
		vorbis_dsp_clear( &VD );
	}
	bVorbisDsp = 0;
}

UBOOL FUC1MoviePlayer::Open( const TCHAR* File, UAudioSubsystem* Audio )
{
	guard(FUC1MoviePlayer::Open);
	if( !OpenVideo( File ) )
		return 0;
	Description = FString::Printf( TEXT("Theora %ix%i, %i frames at %.3f fps"), Width, Height, FrameCount, Fps );
	if( OpenAudio( File ) )
	{
		// The pictures' length in sound frames, or the sound's when it is longer.
		PassFrames = Max<INT>( appRound( FrameCount * (DOUBLE)Rate / Fps ), TotalAudioFrames == MAXINT ? 0 : TotalAudioFrames );
		if( TestAudio )
			Stream = TestAudio;
		else if( Audio )
			Stream = Audio->OpenMovieAudio( Rate, Channels, 1 );
		if( Stream )
		{
			bAudio = 1;
			Description += FString::Printf( TEXT(", Vorbis %i Hz %i ch (%i frames, padded to %i)"), Rate, Channels,
				TotalAudioFrames, PassFrames );
		}
		else
		{
			Description += TEXT(", sound off (no audio device)");
			CloseAudioDecoder();
			AudioReader.Close();
		}
	}
	else
		Description += TEXT(", no sound");
	bOpen = 1;
	bEnded = 0;
	RealStart = Now();
	return 1;
	unguard;
}

/*-----------------------------------------------------------------------------
	FUC1MoviePlayer: decoding.
-----------------------------------------------------------------------------*/

UBOOL FUC1MoviePlayer::DecodeTo( INT Target )
{
	// Every frame goes through the decoder (Theora frames predict from the ones before), only the last is converted.
	// A bounded number per call: a slow machine lets the picture lag for a moment rather than stall.
	INT Budget = 90;
	while( DecodedFrame < Target && Budget-- > 0 )
	{
		ogg_packet Op;
		if( bHaveFirstData )
		{
			Op = FirstData;
			Op.packet = FirstDataBytes.Num() ? &FirstDataBytes(0) : NULL;
			bHaveFirstData = 0;
		}
		else if( !VideoReader.NextPacket( Op ) )
			return 0;	// the stream has fewer frames than its granule said: the last picture stays
		ogg_int64_t Granule = -1;
		INT R = th_decode_packetin( Ctx, &Op, &Granule );
		if( R == 0 )
			bPictureDirty = 1;
		else if( R != TH_DUPFRAME )
		{
			static UBOOL Logged = 0;
			if( !Logged )
				debugf( NAME_Log, TEXT("UC1Movie: Theora packet %i rejected (%i)"), DecodedFrame+1, R );
			Logged = 1;
		}
		DecodedFrame++;
	}
	return DecodedFrame >= Target;
}

// BT.601, limited range (Y 16-235, Cb/Cr 16-240), in 8.8 fixed point: the matrix the WMV movies are coded with;
// chroma replicated over its 2x2 block (4:2:0). Output B,G,R,A.
void FUC1MoviePlayer::Convert()
{
	th_ycbcr_buffer Y;
	bPictureDirty = 0;
	if( !Ctx || th_decode_ycbcr_out( Ctx, Y ) != 0 )
		return;
	INT XDec = Y[0].width > Y[1].width ? 1 : 0;
	INT YDec = Y[0].height > Y[1].height ? 1 : 0;
	INT PicX = Info.pic_x, PicY = Info.pic_y;
	for( INT y=0; y<Height; y++ )
	{
		const BYTE* PY = Y[0].data + (PicY + y) * Y[0].stride + PicX;
		INT CY = (PicY + y) >> YDec;
		const BYTE* PU = Y[1].data + CY * Y[1].stride;
		const BYTE* PV = Y[2].data + CY * Y[2].stride;
		BYTE* O = &BGRA(0) + y * Width * 4;
		for( INT x=0; x<Width; x++ )
		{
			INT CX = (PicX + x) >> XDec;
			INT C = 298 * ((INT)PY[x] - 16);
			INT D = (INT)PU[CX] - 128;
			INT E = (INT)PV[CX] - 128;
			INT R = (C + 409*E + 128) >> 8;
			INT G = (C - 100*D - 208*E + 128) >> 8;
			INT B = (C + 516*D + 128) >> 8;
			O[0] = (BYTE)Clamp( B, 0, 255 );
			O[1] = (BYTE)Clamp( G, 0, 255 );
			O[2] = (BYTE)Clamp( R, 0, 255 );
			O[3] = 255;
			O += 4;
		}
	}
}

// Sound frames for the stream: the decoded Vorbis cut at its end-of-stream granule, then silence to the end.
INT FUC1MoviePlayer::ReadAudio( SWORD* Out, INT MaxFrames )
{
	INT Done = 0;
	while( Done < MaxFrames && AudioDecoded < PassFrames )
	{
		INT Left = Min( MaxFrames - Done, PassFrames - AudioDecoded );
		if( AudioDecoded < TotalAudioFrames && bVorbisDsp )
		{
			float** P = NULL;
			INT N = vorbis_synthesis_pcmout( &VD, &P );
			if( N > 0 )
			{
				INT Take = Min( Min( N, Left ), TotalAudioFrames - AudioDecoded );
				for( INT i=0; i<Take; i++ )
					for( INT c=0; c<Channels; c++ )
					{
						INT V = appFloor( P[c][i] * 32768.f + 0.5f );
						Out[(Done+i)*Channels + c] = (SWORD)Clamp( V, -32768, 32767 );
					}
				vorbis_synthesis_read( &VD, Take );
				Done += Take;
				AudioDecoded += Take;
				continue;
			}
			ogg_packet Op;
			if( !AudioReader.NextPacket( Op ) )
			{
				TotalAudioFrames = AudioDecoded;	// shorter than its granule said: pad from here
				continue;
			}
			if( vorbis_synthesis( &VB, &Op ) == 0 )
				vorbis_synthesis_blockin( &VD, &VB );
			continue;
		}
		// Padding to the end of the pictures.
		appMemzero( Out + Done*Channels, Left * Channels * sizeof(SWORD) );
		Done += Left;
		AudioDecoded += Left;
	}
	return Done;
}

void FUC1MoviePlayer::FeedAudio()
{
	if( !bAudio || !Stream || bAudioDone )
		return;
	INT Free = Stream->FreeFrames();
	while( Free > 0 )
	{
		INT Want = Min( Free, 4096 );
		if( Pcm.Num() < Want * Channels )
		{
			Pcm.Empty( Want * Channels );
			Pcm.Add( Want * Channels );
		}
		INT Got = ReadAudio( &Pcm(0), Want );
		if( Got <= 0 )
		{
			bAudioDone = 1;
			break;
		}
		Stream->Write( &Pcm(0), Got );
		Free -= Got;
	}
}

/*-----------------------------------------------------------------------------
	FUC1MoviePlayer: the clock.
-----------------------------------------------------------------------------*/

UBOOL FUC1MoviePlayer::Advance()
{
	guard(FUC1MoviePlayer::Advance);
	if( !bOpen || bEnded )
		return 0;
	INT OldFrame = ShownFrame;
	FeedAudio();
	INT Frame;
	if( bAudio )
	{
		DOUBLE Played = Stream->PlayedFrames();
		if( Played >= PassFrames )
			bEnded = 1;
		Time = Played / Rate;
		// frame = floor(Played * fps / rate)
		Frame = (INT)appFloor( Played * Fps / Rate + 1e-6 );
	}
	else
	{
		DOUBLE T = Now() - RealStart;
		// Not updated for more than a second (a stalled window): carry on from the picture shown rather than
		// decode the whole gap at once.
		if( ShownFrame >= 0 && T - (ShownFrame + 1) / (DOUBLE)Fps > 1.0 )
		{
			RealStart += T - (ShownFrame + 1) / (DOUBLE)Fps;
			T = (ShownFrame + 1) / (DOUBLE)Fps;
		}
		if( T >= FrameCount / (DOUBLE)Fps )
			bEnded = 1;
		Time = T;
		Frame = (INT)appFloor( T * Fps + 1e-6 );
	}
	Frame = Clamp( Frame, 0, FrameCount - 1 );
	DecodeTo( Frame );
	ShownFrame = DecodedFrame;
	if( bPictureDirty )
		Convert();
	return ShownFrame != OldFrame;
	unguard;
}

/*-----------------------------------------------------------------------------
	The End.
-----------------------------------------------------------------------------*/
